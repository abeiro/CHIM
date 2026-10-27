// The PrismaUI chat panel (see ChatPanel.h): panel state, view and focus, the chat key,
// page commands, worker results and the presentation of owned chat replies.

#include "features/chat/ChatPanel.h"

#include "core/DisplayText.h"
#include "features/status/StatusBar.h"
#include "skyrim/ActorTargeting.h"
#include "skyrim/SkseTasks.h"

// PrismaUI_API.h is the unmodified PrismaUI modder SDK header; it resolves
// PrismaUI.dll with GetModuleHandle(L"..."), so the wide-character variant is
// selected for that header only (this target is not built with UNICODE).
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <Windows.h>
#undef GetModuleHandle
#define GetModuleHandle GetModuleHandleW
#include "PrismaUI_API.h"
#undef GetModuleHandle

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <exception>
#include <random>
#include <utility>

namespace chim {
    namespace {
        constexpr auto        CHAT_VIEW_PATH = "CHIM4/chat.html";
        constexpr auto        CHAT_RENDER_FUNCTION = "chim4ChatRender";
        constexpr auto        CHAT_COMMAND_FUNCTION = "chim4ChatCommand";
        constexpr int         MAX_QUEUED_CHAT_COMMANDS = 4;
        constexpr std::size_t MAX_CHAT_SPEAKER_BYTES = 128;
        constexpr std::size_t MAX_CHAT_LINE_BYTES = 2048;
    }

    ChatPanel* ChatPanel::memberInstance = nullptr;

    // Called once at plugin load, before any Prisma or context callback is registered, so
    // every static callback finds the instance.
    ChatPanel::ChatPanel(GameState& argGameState, GameContext& argContext, GameVoice& argVoice, Log& argLog, void (*argRunDeferred)()) :
        memberGameState(argGameState), memberContext(argContext), memberVoice(argVoice), memberLog(argLog), memberRunDeferred(argRunDeferred) {
        memberInstance = this;
    }

    // Prisma thread: forwards to the one instance.
    void ChatPanel::domReadyCallback(std::uint64_t argView) {
        if (memberInstance) {
            memberInstance->onDomReady(argView);
        }
    }

    // Prisma listener thread: forwards to the one instance.
    void ChatPanel::commandCallback(const char* argArgument) {
        if (memberInstance) {
            memberInstance->onCommand(argArgument);
        }
    }

    // Keeps at most MAX_CHAT_LINES and records that older lines were dropped; the caller holds memberMutex.
    void ChatPanel::addLine(ChatState& argState, bool argNpc, const std::string& argSpeaker, const std::string& argText, bool argFromVoice) {
        argState.lines.push_back({ argState.nextLine++, argNpc, DisplayText::copy(argSpeaker, MAX_CHAT_SPEAKER_BYTES, true),
            DisplayText::copy(argText, MAX_CHAT_LINE_BYTES, true) });
        argState.lines.back().fromVoice = argFromVoice;
        while (argState.lines.size() > MAX_CHAT_LINES) {
            argState.lines.pop_front();
            argState.linesDropped = true;
        }
    }

    // Game thread. Sends one complete snapshot; the revision only increases.
    // It copies the panel state under memberMutex and calls the page and the status bar
    // only after the lock is released. Every panel state change ends in a render, so the
    // status bar is told here, even when the panel's own page is not loaded.
    // The status bar is optional: its copy is made separately, so a failure there only
    // clears the status activity, and it is told after the chat page. A failure of the
    // chat page's own snapshot still leaves render() as before, after the status bar was told.
    void ChatPanel::render() {
        const bool         pageReady = memberPrisma && memberView && memberDomReady && memberPrisma->IsValid(memberView);
        ChatView           view;
        const auto input = memberVoiceInput ? memberVoiceInput->view() : VoiceInputView{};
        view.voiceInput = input;
        view.openMic = openMicView();
        memberRenderedOpenMic = view.openMic;
        memberRenderedVoice = input;
        // Read before the lock below, which idleForMenu() also takes; native checks it again on the command.
        const bool menuAvailable = memberMenuOpener != nullptr && idleForMenu();
        ChatActivity       activity;
        std::exception_ptr activityError;
        std::exception_ptr chatError;
        {
            std::lock_guard lock(memberMutex);
            auto&           s = memberChat;
            if (s.session != 0) {
                try {
                    activity.open = true;
                    activity.status = s.status;
                    activity.accepted = s.activeRevision != 0;
                    activity.voicePending = !s.voiceTurn.empty() && s.voiceTurn == s.activeTurn;
                    activity.speaking = activity.voicePending && s.voiceSpeaking;
                    activity.target = s.name;  // bounded when the panel was opened
                    activity.contextRevision = s.contextRevision;
                    activity.loadGeneration = s.fence.loadGeneration;
                } catch (...) {
                    // Shown as no chat rather than a half-copied one; logged after the lock.
                    activity = ChatActivity();
                    activityError = std::current_exception();
                }
            }
            if (pageReady) {
                try {
                    s.revision = (std::min)(s.revision + 1, MAX_CHAT_TOKEN);
                    view.session = s.session;
                    view.revision = s.revision;
                    view.visible = s.session != 0;
                    if (s.session != 0) {
                        view.hasTarget = !s.narratorSelector || s.narrator.has_value();
                        view.narratorSelector = s.narratorSelector;view.narrator = s.narrator;view.narrators = s.narrators;
                        view.targetRid = s.rid;
                        view.targetName = s.name;
                        view.status = s.status;
                        view.message = s.message;
                        view.lines = s.lines;
                        if (s.narratorSelector) {
                            view.voiceInput = VoiceInputView{};view.voiceInput.reason = "narrator_text_only";
                            view.openMic = OpenMicView{};view.openMic.reason = "narrator_text_only";
                        }
                        view.canSend = view.hasTarget && s.activeTurn.empty() && s.cancellingTurn.empty() && s.workerTurn.empty() && s.voiceTurn.empty() && !input.busy;
                        view.canCancel = input.busy || (!s.activeTurn.empty() && s.status == "sending");
                        view.canOpenMenu = menuAvailable;
                    }
                } catch (...) {
                    chatError = std::current_exception();
                }
            }
        }
        // The chat page first: it is the primary view.
        if (pageReady && !chatError) {
            try {
                const auto json = renderChatJson(view);
                if (!memberAppearance.empty()) { memberPrisma->InteropCall(memberView, "chim4AppearanceRender", memberAppearance.c_str()); }
                memberPrisma->InteropCall(memberView, CHAT_RENDER_FUNCTION, json.c_str());
            } catch (...) {
                chatError = std::current_exception();
            }
        }
        if (activityError) {
            memberLog.writeFailure("status_activity_failed", {}, {}, activityError);
        }
        if (memberStatusBar) {
            memberStatusBar->onChatActivity(std::move(activity));
        }
        if (chatError) {
            std::rethrow_exception(chatError);
        }
    }

    // Any thread. At most one render task is queued at a time.
    void ChatPanel::requestRender() {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks || memberRenderQueued.exchange(true)) {
            return;
        }
        try {
            tasks->AddTask([this]() {
                memberRenderQueued = false;
                render();
            });
        } catch (...) {
            // A later request may queue again; until then the snapshot is owed.
            memberRenderQueued = false;
            memberRenderOwed = true;
            SkseTasks::reportEnqueueFailure("chat_render");
        }
    }

    // Game thread. Releases only the focus this plugin took.
    void ChatPanel::releaseFocus() {
        if (!memberPrisma || !memberView || !memberPrisma->IsValid(memberView)) {
            memberFocused = false;
            return;
        }
        if (memberFocused) {
            memberFocused = false;
            memberPrisma->Unfocus(memberView);
        }
        if (!memberPrisma->IsHidden(memberView)) {
            memberPrisma->Hide(memberView);
        }
    }

    // Game thread: read from the context and load state, which change only on the game thread.
    RecentFence ChatPanel::currentFence() const {
        return { memberContext.instanceId(), memberGameState.loadGeneration() };
    }

    // Game thread: the retained copy is fenced to the current game, never to the cell.
    RecentSnapshot ChatPanel::recentConversation() {
        return memberRecent.snapshot(currentFence());
    }

    // Game thread. Suppresses the owned turn at once, invalidates the session,
    // releases focus and schedules the server cancellation. The worker keeps
    // the cancelled submission until its cancellation was attempted. The lines a
    // shown session displayed replace the recent conversation, only while that
    // session's game and load are still current; a late reply cannot add to them
    // because the session is already 0 when the lock is released. They are retained
    // after the cancellation, voice stop and focus release, so a failed allocation
    // while retaining cannot leave focus held or the turn running.
    void ChatPanel::close(const char* argReason) {
        cancelVoiceInput();
        std::string          turn;
        std::string          voice;
        std::uint64_t        turnRevision = 0;
        bool                 wasOpen = false;
        bool wasNarrator = false;
        const bool           shown = memberFocused;
        std::deque<ChatLine> lines;
        bool                 linesDropped = false;
        RecentFence          fence;
        {
            std::lock_guard lock(memberMutex);
            auto&           s = memberChat;
            wasOpen = s.session != 0;
            wasNarrator = s.narratorSelector;
            s.narratorSelector = false;s.narrator.reset();s.narrators.clear();
            turn = std::move(s.activeTurn);
            turnRevision = s.activeRevision;
            voice = std::move(s.voiceTurn);
            s.voiceTurn.clear();
            s.voiceSpeaking = false;
            s.session = 0;
            s.activeTurn.clear();
            s.activeText.clear();
            s.activeRevision = 0;
            s.cancellingTurn.clear();
            lines = std::move(s.lines);
            s.lines.clear();
            linesDropped = s.linesDropped;
            s.linesDropped = false;
            fence = std::move(s.fence);
            s.fence = RecentFence();
            s.status = "idle";
            s.message.clear();
            s.rid = 0;
            s.name.clear();
        }
        memberOpen = false;
        if (!turn.empty()) {
            if (memberWorker) {
                memberWorker->cancel(turn);
            }
            if (turnRevision != 0) {
                // Only the player's hotkey and close button count as a cancellation. A blocking
                // menu (Main Menu included) may precede a context change, and a failed view is a loss.
                const std::string_view reason(argReason);
                const bool byPlayer = reason == "hotkey" || reason == "ui_close";
                memberContext.cancelTurn(turnRevision, byPlayer);
            }
        }
        if (!voice.empty()) {
            memberVoice.stopTurn(voice, "cancelled");
        }
        releaseFocus();
        render();
        if (wasOpen && shown && !wasNarrator) {
            memberRecent.retain(fence, currentFence(), std::move(lines), linesDropped);
        }
        if (wasOpen) {
            memberLog.write("chat_closed", std::string("reason=") + argReason + " recent_lines=" + std::to_string(memberRecent.size()) +
                                           (turn.empty() ? "" : " suppressed_turn_id=" + turn));
        }
    }

    // Game thread: compares the context the panel was opened in with the current one.
    void ChatPanel::checkContext() {
        if (!memberOpen.load()) {
            return;
        }
        std::uint64_t opened = 0;
        {
            std::lock_guard lock(memberMutex);
            opened = memberChat.contextRevision;
        }
        if (memberContext.revision() != opened || !memberContext.ready()) {
            close("context_changed");
        } else if (GameState::blockingMenuOpen()) {
            close("menu");
        }
    }

    // Any thread (GameContext listener). At most one check task is queued.
    void ChatPanel::onContextChanged() {
        // GameContext has already invalidated its revision. Stop capture/HTTP even if game tasks cannot run yet.
        if (memberVoiceInput) {
            memberVoiceInput->watchAutomatic(false);
            memberVoiceInput->cancel();
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!memberOpen.load() || !tasks || memberCheckQueued.exchange(true)) {
            return;
        }
        try {
            tasks->AddTask([this]() {
                memberCheckQueued = false;
                checkContext();
            });
        } catch (...) {
            // A later change may queue again; until then the check is owed.
            memberCheckQueued = false;
            memberCheckOwed = true;
            SkseTasks::reportEnqueueFailure("chat_context_check");
        }
    }

    // Game thread: only an opening blocking menu closes an open panel. The Main Menu
    // also drops the recent conversation, after the panel was closed.
    void ChatPanel::onMenu(std::string_view argMenu, bool argOpening) {
        if (argOpening && memberOpen.load() && GameState::isBlockingMenu(argMenu)) {
            close("menu");
        }
        if (argOpening && argMenu == RE::MainMenu::MENU_NAME) {
            memberRecent.clear();
        }
    }

    // Game thread: the exact actor is used; there is no fallback.
    const char* ChatPanel::targetFailure(RE::Actor* argActor, ReferenceProvenance& argProvenance) {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!argActor || !player || argActor == player) {
            return "Look at a nearby person and press the chat key to talk.";
        }
        if (argActor->IsDead() || argActor->IsDisabled() || argActor->IsDeleted() || !argActor->Is3DLoaded() || ActorTargeting::targetReach(player, argActor) < 0.0f) {
            return "That person cannot talk right now.";
        }
        if (ActorTargeting::referenceProvenance(argActor, argProvenance) != nullptr) {
            return "CHIM cannot identify that person reliably.";
        }
        return nullptr;
    }

    // Game thread: called by the existing Master Menu after it releases focus.
    void ChatPanel::requestNarrators(std::uint64_t revision) {
        memberRunDeferred();
        if (!memberOpen && memberContext.isCurrent(revision)) {
            openPanel(true);
        }
    }

    // Catalog callbacks only copy bounded data under the panel lock; rendering stays on the game thread.
    // The original session, instance and load prevent a delayed catalog from repopulating a different panel.
    void ChatPanel::refreshNarrators() {
        const auto context = memberContext.snapshot();
        std::uint64_t session = 0;
        {
            std::lock_guard lock(memberMutex);
            if (!memberChat.narratorSelector || !memberChat.session || !context.ready || context.revision != memberChat.contextRevision) {
                return;
            }
            session = memberChat.session;
            memberChat.message = "Loading narrators...";
        }
        render();
        if (!memberWorker->requestNarrators(
                context, session,
                [this](ContextSnapshot original, std::uint64_t token, std::vector<std::pair<NarratorTarget, std::string>> options, std::string error) {
                    {
                        std::lock_guard lock(memberMutex);
                        if (!memberChat.narratorSelector || memberChat.session != token || memberChat.contextRevision != original.revision ||
                            memberChat.fence.instanceId != original.instanceId || memberChat.fence.loadGeneration != original.loadGeneration) {
                            return;
                        }
                        memberChat.narrators = std::move(options);
                        memberChat.message = error.empty() ? (memberChat.narrators.empty() ? "No active narrators. Create one in the character editor."
                                                                                           : "Select a narrator. Text only; saved speech must be off.")
                                                           : "Native narrator text chat is unavailable on this server. NPC chat is unchanged.";
                    }
                    requestRender();
                })) {
            refuse("Finish the current request, then refresh narrators.");
        }
    }

    // Selection changes future input only; pending work is cancelled and its old session can never present as the new one.
    // Keep the worker slot until the original settlement arrives, even after the display ownership is cleared.
    void ChatPanel::selectNarrator(const std::string& id) {
        std::optional<std::pair<NarratorTarget, std::string>> selected;
        {
            std::lock_guard lock(memberMutex);
            if (!memberChat.narratorSelector) {
                return;
            }
            for (const auto& option : memberChat.narrators) {
                if (option.first.id == id) {
                    selected = option;
                    break;
                }
            }
        }
        if (!selected) {
            refuse("Refresh narrators before selecting this identity.");
            return;
        }
        cancel();
        disarmOpenMic("narrator_text_only");
        cancelVoiceInput();
        {
            std::lock_guard lock(memberMutex);
            memberSessionCounter = memberSessionCounter >= MAX_CHAT_TOKEN ? 1 : memberSessionCounter + 1;
            auto& state = memberChat;
            state.session = memberSessionCounter;
            state.narrator = selected->first;
            state.name = DisplayText::copy(selected->second, MAX_CHAT_SPEAKER_BYTES, true);
            state.lines.clear();
            state.linesDropped = false;
            state.nextLine = 1;
            state.activeTurn.clear();
            state.activeText.clear();
            state.activeRevision = 0;
            state.cancellingTurn.clear();
            state.status = "idle";
            state.message = state.workerTurn.empty() ? "Text only. Saved speech must be off." : "Finishing the previous request...";
        }
        render();
    }

    // Game thread: a nonphysical turn is owned by UUID/revision, never by the unused physical field.
    bool ChatPanel::ownsNarratorTurn(const std::string& turn, const NarratorTarget& target) {
        std::lock_guard lock(memberMutex);
        return memberChat.session != 0 && memberChat.activeTurn == turn && memberChat.narrator && *memberChat.narrator == target;
    }

    // Game thread: opens the panel for the actor under the crosshair. It needs PrismaUI, a
    // loaded page, a running chat worker, a ready and connected context and a valid target;
    // otherwise a short notice says why. A context change that races the opening closes the
    // panel again before it is shown or takes focus.
    void ChatPanel::openPanel(bool argNarratorSelector) {
        if (!memberPrisma || !memberView) {
            if (!memberMissingLogged) {
                memberMissingLogged = true;
                memberLog.write("chat_unavailable", "reason=prisma_missing");
            }
            RE::DebugNotification("CHIM chat needs PrismaUI.", nullptr, false);
            return;
        }
        if (!memberDomReady) {
            RE::DebugNotification("CHIM chat is still loading.", nullptr, false);
            return;
        }
        if (!memberWorker) {
            RE::DebugNotification("CHIM chat is unavailable: check the server address in chim.ini.", nullptr, false);
            return;
        }
        if (!memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
            return;
        }
        if (memberPrisma->HasAnyActiveFocus()) {
            memberLog.write("chat_open_refused", "reason=other_view_focused");
            return;
        }
        const auto context = memberContext.snapshot();
        if (!context.ready || context.clientId.empty()) {
            RE::DebugNotification("CHIM is not connected to the server.", nullptr, false);
            return;
        }
        auto*               pick = argNarratorSelector ? nullptr : RE::CrosshairPickData::GetSingleton();
        const auto          ref = pick ? pick->target.get() : RE::NiPointer<RE::TESObjectREFR>();
        auto*               actor = ref ? ref->As<RE::Actor>() : nullptr;
        ReferenceProvenance provenance;
        if (!argNarratorSelector) {
            if (const char* failure = targetFailure(actor, provenance)) {
                RE::DebugNotification(failure, nullptr, false);
                return;
            }
        }
        auto*      player = argNarratorSelector ? nullptr : RE::PlayerCharacter::GetSingleton();
        const auto name = argNarratorSelector ? std::optional<std::string>("Select a narrator") : ActorTargeting::textOrNull(actor->GetDisplayFullName());
        const auto playerName = argNarratorSelector ? std::optional<std::string>("You") : ActorTargeting::textOrNull(player->GetDisplayFullName());
        memberSessionCounter = memberSessionCounter >= MAX_CHAT_TOKEN ? 1 : memberSessionCounter + 1;
        {
            std::lock_guard lock(memberMutex);
            auto&           s = memberChat;
            s.session = memberSessionCounter;
            s.contextRevision = context.revision;
            s.fence = currentFence();
            s.rid = argNarratorSelector ? 0 : actor->GetFormID();
            s.narratorSelector = argNarratorSelector;
            s.narrator.reset();
            s.narrators.clear();
            s.provenance = provenance;
            s.name = DisplayText::copy(name.value_or("Unknown"), MAX_CHAT_SPEAKER_BYTES, true);
            s.playerName = playerName.value_or("You");
            s.lines.clear();
            s.linesDropped = false;
            s.activeTurn.clear();
            s.activeText.clear();
            s.activeRevision = 0;
            s.cancellingTurn.clear();
            s.voiceTurn.clear();
            s.voiceSpeaking = false;
            s.status = "idle";
            s.message = s.workerTurn.empty() ? std::string() : "Finishing the previous request...";
        }
        memberOpen = true;
        // A context change between the snapshot and memberOpen was skipped by
        // onContextChanged(); later ones see the panel open and queue a
        // check. Re-check before the panel is shown or takes focus.
        if (!memberContext.isCurrent(context.revision)) {
            close("context_changed");
            return;
        }
        render();
        memberPrisma->Show(memberView);
        if (!memberPrisma->Focus(memberView, false, false)) {
            memberLog.write("chat_open_refused", "reason=focus_failed");
            close("focus_failed");
            return;
        }
        memberFocused = true;
#if defined(CHIM_INPUT_DIAGNOSTICS)
        // One read-only sample per open, queued after Focus. Queue acceptance is
        // not focus acknowledgement; the callback observes the later native state.
        memberLog.write("chat_input_diagnostic_queued", "focus_request_accepted=1");
        memberPrisma->Invoke(memberView,
            "(function(){var e=document.getElementById('chat-input');return ''+"
            "Number(!!e)+Number(!!e&&document.activeElement===e)+Number(!!e&&!e.disabled)+"
            "Number(typeof window.chim4ChatCommand==='function')+"
            "Number(window.__prismaImeFocusTrackingInstalled===true);})()",
            [](const char* argResult) {
                // Prisma thread: accept only five boolean digits, never arbitrary
                // page text. The SKSE task owns its copy and all native queries.
                if (!memberInstance || !argResult || strnlen_s(argResult, 6) != 5) {
                    return;
                }
                std::array<char, 6> bits{};
                for (std::size_t index = 0; index < 5; ++index) {
                    if (argResult[index] != '0' && argResult[index] != '1') {
                        return;
                    }
                    bits[index] = argResult[index];
                }
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    try {
                        tasks->AddTask([bits]() {
                            auto& owner = *memberInstance;
                            try {
                                owner.memberLog.write("chat_input_diagnostic_observed",
                                    "panel_open=" + std::to_string(owner.memberOpen.load()) +
                                    " native_focus=" + std::to_string(owner.memberPrisma->HasFocus(owner.memberView)) +
                                    " hidden=" + std::to_string(owner.memberPrisma->IsHidden(owner.memberView)) +
                                    " dom_bits=" + bits.data());
                            } catch (...) {
                                owner.memberLog.writeFailure("chat_input_diagnostic_failed", "stage=", "observe", std::current_exception());
                            }
                        });
                    } catch (...) {
                        SkseTasks::reportEnqueueFailure("chat_input_diagnostic");
                    }
                }
            });
#endif
        if (argNarratorSelector) { refreshNarrators();return; }
        char rid[9]{};
        std::snprintf(rid, sizeof(rid), "%08X", actor->GetFormID());
        memberLog.write("chat_opened", std::string("target_rid=") + rid + " context_revision=" + std::to_string(context.revision));
    }

    // Game thread, from the chat key. Deferred work runs first, so a page
    // whose DOM-ready task was lost is no longer reported as loading.
    void ChatPanel::toggle() {
        // Read first: a deferred context check may close the panel, and the
        // key press must then not reopen it.
        const bool open = memberOpen.load();
        memberRunDeferred();
        if (open) {
            close("hotkey");
        } else {
            openPanel();
        }
    }

    // Game thread, from the master menu after it released its own focus. Deferred work runs
    // first, so a stale panel or context is settled before the check. An open panel is kept
    // as it is, and a context that changed since the menu was opened refuses the request.
    // The menu has already closed, so a view that still holds focus gets one visible
    // notice here instead of the silent refusal the chat key uses; focus is not taken.
    void ChatPanel::requestOpen(std::uint64_t argContextRevision) {
        memberRunDeferred();
        if (memberOpen.load()) {
            memberLog.write("chat_open_skipped", "reason=already_open");
            return;
        }
        if (memberContext.revision() != argContextRevision) {
            memberLog.write("chat_open_refused", "reason=stale_context");
            return;
        }
        if (memberPrisma && memberPrisma->HasAnyActiveFocus()) {
            memberLog.write("chat_open_refused", "reason=other_view_focused source=menu");
            RE::DebugNotification("CHIM chat cannot open while another view has focus.", nullptr, false);
            return;
        }
        openPanel();
    }

    // Game thread: the error is shown until the next command or result.
    void ChatPanel::refuse(const char* argMessage) {
        {
            std::lock_guard lock(memberMutex);
            memberChat.status = "error";
            memberChat.message = argMessage;
        }
        render();
    }

    // Game thread: sends the player's text for the panel's target. The context, game state
    // and target identity are checked again first, and the panel owns the turn before the
    // worker gets it, so an immediate acceptance finds it. Any refusal keeps the panel open
    // with an error message, and the page keeps the draft. A late transcription during a turn
    // is the exception: it is dropped with a native notice and the panel is not written.
    bool ChatPanel::send(const std::string& argText, bool argFromVoice) {
        if (argFromVoice) {
            bool busy = false;
            {
                std::lock_guard lock(memberMutex);
                busy = !memberChat.activeTurn.empty() || !memberChat.cancellingTurn.empty() || !memberChat.workerTurn.empty();
            }
            // Checked before focus: refuse() would turn the turn's "sending"/"cancelling" into "error" and disable Cancel.
            if (busy) {
                if (memberGameState.gameLoaded() && !GameState::blockingMenuOpen()) {
                    RE::DebugNotification("Voice transcription was not sent. Finish or cancel the current request first.", nullptr, false);
                }
                return false;
            }
        }
        if (argFromVoice && !voiceFocus()) {
            refuse("Voice input lost focus. Press again for a new recording.");
            return false;
        }
        if (!argFromVoice && memberVoiceInput && memberVoiceInput->view().busy) {
            refuse("Finishing voice input. Send again when cleanup finishes.");
            return false;
        }
        std::uint32_t       rid = 0;
        std::optional<NarratorTarget> narrator;
        bool selector = false;
        ReferenceProvenance expected;
        std::uint64_t       opened = 0;
        {
            std::lock_guard lock(memberMutex);
            if (!memberChat.activeTurn.empty() || !memberChat.cancellingTurn.empty() || !memberChat.workerTurn.empty()) {
                // Busy: the UI disables Send, so this is a stale or repeated command.
                return false;
            }
            rid = memberChat.rid;
            narrator = memberChat.narrator;selector = memberChat.narratorSelector;
            expected = memberChat.provenance;
            opened = memberChat.contextRevision;
        }
        const auto context = memberContext.snapshot();
        if (context.revision != opened || !context.ready) {
            close("context_changed");
            return false;
        }
        if (context.clientId.empty()) {
            refuse("CHIM is not connected to the server.");
            return false;
        }
        if (!memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
            refuse("The game is not ready.");
            return false;
        }
        if (selector && (!narrator || argFromVoice)) {
            refuse("Select a narrator. Native narrators currently accept typed text only.");return false;
        }
        auto*               form = selector ? nullptr : RE::TESForm::LookupByID(rid);
        auto*               actor = form ? form->As<RE::Actor>() : nullptr;
        ReferenceProvenance current;
        if (!selector && (targetFailure(actor, current) != nullptr || DisplayText::asciiLower(current.plugin) != DisplayText::asciiLower(expected.plugin) || current.localFormId != expected.localFormId)) {
            refuse("This person is no longer available. Close the chat and open it again.");
            return false;
        }
        ChatSubmission submission;
        submission.turnId = std::string(CHAT_TURN_PREFIX) + randomHexId();
        submission.context = context;
        submission.targetRid = rid;
        submission.narrator = narrator;
        submission.text = argText;
        {
            // Owned before submission, so an immediate acceptance finds it.
            std::lock_guard lock(memberMutex);
            memberChat.activeTurn = submission.turnId;
            memberChat.activeText = argText;
            memberChat.activeFromVoice = argFromVoice;
            memberChat.activeRevision = 0;
            memberChat.workerTurn = submission.turnId;
            memberChat.status = "sending";
            memberChat.message = "Sending...";
        }
        const auto turnId = submission.turnId;
        if (!memberWorker->submit(std::move(submission))) {
            {
                std::lock_guard lock(memberMutex);
                memberChat.activeTurn.clear();
                memberChat.activeText.clear();
                memberChat.workerTurn.clear();
            }
            refuse("Please wait for the current request to finish.");
            return false;
        }
        memberLog.write("chat_submitted", "turn_id=" + turnId + " context_revision=" + std::to_string(context.revision));
        render();
        return true;
    }

    // Game thread: cancels the panel's live turn at once. The worker is told to cancel it on
    // the server, the turn is cancelled locally and its voice is stopped if it is playing.
    // The panel shows "Cancelling..." until the worker settles, or "Request cancelled." when
    // only the playback was left.
    void ChatPanel::cancel() {
        disarmOpenMic("cancelled");
        render();
        if (memberVoiceInput && memberVoiceInput->view().busy) {
            cancelVoiceInput();
            render();
            return;
        }
        std::string   turn;
        std::uint64_t turnRevision = 0;
        bool          voiced = false;
        {
            std::lock_guard lock(memberMutex);
            auto&           s = memberChat;
            if (s.activeTurn.empty() || s.status != "sending") {
                return;
            }
            turn = std::move(s.activeTurn);
            turnRevision = s.activeRevision;
            voiced = s.voiceTurn == turn;
            s.activeTurn.clear();
            s.activeText.clear();
            s.activeRevision = 0;
            s.voiceTurn.clear();
            s.voiceSpeaking = false;
            if (s.workerTurn == turn) {
                s.cancellingTurn = turn;
                s.status = "cancelling";
                s.message = "Cancelling...";
            } else {
                // The worker already settled (a voiced reply whose status poll
                // ended first): only the local playback remained.
                s.status = "cancelled";
                s.message = "Request cancelled.";
            }
        }
        memberWorker->cancel(turn);
        if (turnRevision != 0) {
            memberContext.cancelTurn(turnRevision, true);
        }
        if (voiced) {
            memberVoice.stopTurn(turn, "cancelled");
        }
        memberLog.write("chat_cancelled", "turn_id=" + turn);
        render();
    }

    // Game thread: a held or pending push-to-talk, a busy recorder or any owned turn keeps the panel.
    bool ChatPanel::idleForMenu() {
        if (memberVoiceHeld || memberPendingManual || (memberVoiceInput && memberVoiceInput->view().busy)) {
            return false;
        }
        return voiceIdle();
    }

    // Game thread, from the page's Menu button; applyCommand() already matched the session. The panel
    // must still be idle and in the context, load and game state it was opened in. The menu task is
    // queued before the panel closes, so a task that cannot be queued leaves the panel open with a
    // message (the page then re-enables the button). The task runs after close() released focus, and
    // the menu checks the context and focus again there. Nothing is retried later.
    void ChatPanel::openMasterMenu() {
        if (!memberMenuOpener) {
            refuse("The CHIM menu is unavailable.");
            return;
        }
        if (!idleForMenu()) {
            refuse("Finish or cancel the current reply or voice input before opening the menu.");
            return;
        }
        std::uint64_t opened = 0;
        std::uint32_t load = 0;
        {
            std::lock_guard lock(memberMutex);
            opened = memberChat.contextRevision;
            load = memberChat.fence.loadGeneration;
        }
        if (memberContext.revision() != opened || !memberContext.ready() || memberGameState.loadGeneration() != load) {
            close("context_changed");
            return;
        }
        if (!memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
            refuse("The game is not ready.");
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        bool        queued = false;
        if (tasks) {
            try {
                tasks->AddTask([opener = memberMenuOpener, opened, load]() { opener(opened, load); });
                queued = true;
            } catch (...) {
                SkseTasks::reportEnqueueFailure("chat_open_menu");
            }
        }
        if (!queued) {
            memberLog.write("chat_open_menu_refused", "reason=task_not_queued");
            refuse("CHIM could not open the menu. Try again.");
            return;
        }
        close("open_menu");
    }

    // Game thread: one copied UI command. Deferred work runs first, so a
    // voice end that could not be queued settles before Send or Cancel.
    void ChatPanel::applyCommand(const std::string& argJson) {
        const auto    command = parseChatCommand(argJson);
        std::uint64_t session = 0;
        {
            std::lock_guard lock(memberMutex);
            session = memberChat.session;
        }
        if (command.action == ChatAction::INVALID) {
            memberLog.write("chat_command_rejected", "reason=malformed");
            return;
        }
        if (session == 0 || command.session != session) {
            memberLog.write("chat_command_rejected", "reason=stale_session");
            return;
        }
        // Stop intent precedes deferred AUTO result consumption; an older intent cannot reach another owner.
        if (command.action == ChatAction::OPEN_MIC_MUTE || command.action == ChatAction::OPEN_MIC_DISARM) {
            openMicCommand(command.action, command.stateGeneration);
            memberRunDeferred();
            render();
            return;
        }
        if (command.action == ChatAction::SEND) { disarmOpenMic("manual_text"); }
        memberRunDeferred();
        {
            std::lock_guard lock(memberMutex);
            if (memberChat.session != command.session) { return; }
        }
        if (command.action == ChatAction::OPEN_MIC_ARM) {
            openMicCommand(command.action, command.stateGeneration);
            render();
            return;
        }
        switch (command.action) {
        case ChatAction::SELECT_NARRATOR:
            selectNarrator(command.narratorId);break;
        case ChatAction::REFRESH_NARRATORS:
            refreshNarrators();break;
        case ChatAction::SEND:
            send(command.text);
            break;
        case ChatAction::CANCEL:
            cancel();
            break;
        case ChatAction::OPEN_MENU:
            openMasterMenu();
            break;
        default:
            close("ui_close");
            break;
        }
    }

    // Prisma listener thread: copies at most MAX_CHAT_COMMAND_BYTES and queues
    // at most MAX_QUEUED_CHAT_COMMANDS game-thread tasks.
    void ChatPanel::onCommand(const char* argArgument) {
        if (!argArgument) {
            return;
        }
        const auto length = strnlen(argArgument, MAX_CHAT_COMMAND_BYTES + 1);
        if (length > MAX_CHAT_COMMAND_BYTES) {
            memberLog.write("chat_command_rejected", "reason=oversized");
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return;
        }
        if (memberCommandsQueued.fetch_add(1) >= MAX_QUEUED_CHAT_COMMANDS) {
            --memberCommandsQueued;
            memberLog.write("chat_command_rejected", "reason=queue_full");
            return;
        }
        try {
            tasks->AddTask([this, command = std::string(argArgument, length)]() {
                --memberCommandsQueued;
                applyCommand(command);
            });
        } catch (...) {
            // The command is dropped, not replayed: the page keeps the draft until
            // its submit guard expires, and the owed render resynchronises it.
            --memberCommandsQueued;
            memberRenderOwed = true;
            SkseTasks::reportEnqueueFailure("chat_command");
        }
    }

    // Game thread: the page of this view finished loading. Only the current view
    // is marked ready, once.
    void ChatPanel::domReady(std::uint64_t argView) {
        if (argView != memberView) {
            return;
        }
        if (memberDomReady) {
            // A reloaded page cannot inherit a previous page's microphone arm.
            disarmOpenMic("interrupted");
            render();
            return;
        }
        memberDomReady = true;
        memberLog.write("chat_view_ready");
        render();
    }

    // Prisma thread: queues domReady(). If that fails, the view is kept
    // for the recovery step, so the panel does not stay "still loading".
    void ChatPanel::onDomReady(std::uint64_t argView) {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberDomReadyDeferred = argView;
            SkseTasks::reportEnqueueFailure("chat_dom_ready");
            return;
        }
        try {
            tasks->AddTask([this, argView]() { domReady(argView); });
        } catch (...) {
            memberDomReadyDeferred = argView;
            SkseTasks::reportEnqueueFailure("chat_dom_ready");
        }
    }

    // Chat worker thread: an accepted result records the server revision and the player's
    // line; a settled result releases the worker turn and sets the panel status and message.
    // A voiced turn that is still being spoken is left to its playback.
    void ChatPanel::onWorkerResult(const ChatResult& argResult) {
        std::uint64_t suppressedRevision = 0;
        {
            std::lock_guard lock(memberMutex);
            auto&           s = memberChat;
            const bool      owned = !s.activeTurn.empty() && s.activeTurn == argResult.turnId;
            if (argResult.stage == ChatResult::Stage::ACCEPTED) {
                if (!owned) {
                    // Cancelled or closed before acceptance: also fence it locally.
                    suppressedRevision = argResult.turnRevision;
                } else if (s.activeRevision == 0) {
                    s.activeRevision = argResult.turnRevision;
                    addLine(s, false, s.playerName, s.activeText, s.activeFromVoice);
                    s.message = "Waiting for a reply...";
                }
            } else {
                if (s.workerTurn == argResult.turnId) {
                    s.workerTurn.clear();
                }
                const auto& outcome = argResult.outcome;
                const auto  detail = argResult.detail.empty() ? std::string() : " (" + argResult.detail + ")";
                if (owned && s.voiceTurn == argResult.turnId) {
                    // The reply is still being spoken here: only the local playback
                    // ends this turn, so a server status cannot re-enable Send.
                } else if (owned) {
                    s.activeTurn.clear();
                    s.activeText.clear();
                    s.activeRevision = 0;
                    s.status = "error";
                    if (outcome == "presented" || outcome == "spoken") {
                        s.status = "idle";
                        s.message.clear();
                    } else if (outcome == "not_spoken") {
                        s.message = "The reply could not be spoken" + detail + ".";
                    } else if (outcome == "cancelled") {
                        s.status = "cancelled";
                        s.message = "Request cancelled.";
                    } else if (outcome == "refused_rate") {
                        s.message = "Too many messages. Wait a moment and send again.";
                    } else if (outcome == "refused_stale") {
                        s.message = "The game changed before the message was accepted. Send again.";
                    } else if (argResult.detail == "NARRATOR_VOICE_UNAVAILABLE") {
                        s.message = "Narrator voice is unavailable. Explicitly disable this character's speech setting in the editor for text-only chat. Saved settings were not changed.";
                    } else if (argResult.detail == "NARRATOR_SETTINGS_UNAVAILABLE") {
                        s.message = "This narrator's saved model/settings are unavailable. Check the character editor.";
                    } else if (argResult.detail == "narrator_changed" || argResult.detail == "narrator_unavailable") {
                        s.message = "The narrator changed or was archived. Refresh the narrator selection.";
                    } else if (argResult.detail == "NARRATION_PROGRESSIVE_UNSUPPORTED") {
                        s.message = "This server cannot combine narration with progressive speech. Update the server before sending again.";
                    } else if (outcome == "refused") {
                        s.message = "The server refused the message" + detail + ".";
                    } else if (outcome == "unreachable") {
                        s.message = "Could not reach the CHIM server.";
                    } else if (outcome == "timeout") {
                        s.message = "No reply arrived in time.";
                    } else if (argResult.detail == "NARRATION_ACTION_UNSUPPORTED") {
                        s.message = "Text-only narration cannot yet be combined with this action offer. No reply was generated.";
                    } else if (argResult.detail == "STRUCTURED_OUTPUT_UNSUPPORTED") {
                        s.message = "This provider endpoint does not support text-only narration. No reply was generated.";
                    } else if (outcome == "failed" && argResult.detail == "response_too_large") {
                        s.message = "The server reply was too large to process.";
                    } else if (outcome == "failed") {
                        s.message = "No reply was generated" + detail + ".";
                    } else if (outcome == "not_presented") {
                        s.message = "The reply could not be shown" + detail + ".";
                    } else {
                        s.message = "The request ended" + detail + ".";
                    }
                } else if (!s.cancellingTurn.empty() && s.cancellingTurn == argResult.turnId) {
                    s.cancellingTurn.clear();
                    s.status = "cancelled";
                    s.message = "Request cancelled.";
                } else if (s.session != 0 && s.activeTurn.empty() && s.cancellingTurn.empty() && s.status == "idle") {
                    // A previous session's request settled: the panel can send now.
                    s.message.clear();
                }
            }
        }
        if (suppressedRevision != 0) {
            memberContext.cancelTurn(suppressedRevision);
        }
        if (memberOpen.load()) {
            requestRender();
        }
    }

    // Game thread (GameDialogueSource): read under memberMutex.
    bool ChatPanel::ownsTurn(const std::string& argTurnId, std::uint32_t argRid) {
        std::lock_guard lock(memberMutex);
        return !memberChat.narratorSelector && memberChat.session != 0 && memberChat.activeTurn == argTurnId && memberChat.rid == argRid;
    }

    // Game thread (GameVoice): read under memberMutex.
    bool ChatPanel::ownsVoice(const std::string& argTurnId, std::uint32_t argRid) {
        std::lock_guard lock(memberMutex);
        return !memberChat.narratorSelector && memberChat.session != 0 && memberChat.voiceTurn == argTurnId && memberChat.activeTurn == argTurnId && memberChat.rid == argRid;
    }

    // Game thread: only a sending panel that owns this spoken turn shows "Speaking...".
    void ChatPanel::voiceStarted(const std::string& argTurnId) {
        {
            std::lock_guard lock(memberMutex);
            auto&           s = memberChat;
            if (s.session == 0 || s.voiceTurn != argTurnId || s.status != "sending") {
                return;
            }
            s.message = "Speaking...";
            s.voiceSpeaking = true;
        }
        render();
    }

    // Game thread: the voice of argTurnId settled. Applies only to the panel
    // session that still owns it; a closed or reopened panel is never touched.
    // An unconfirmed stop gets its own error so it is never shown as finished.
    // A stale ending returns at the first check without allocating, so it never throws or retries.
    // For the owner, the terminal text is built outside the lock before any state changes, so a
    // failure there keeps the exact voice ownership and GameVoice's single retry applies the whole
    // ending. The commit rechecks the same session and turn. After it a retry finds no voice turn
    // and returns, so a failed render is left owed instead; the recovery step that runs the retry
    // sends the current snapshot after it, and ownership is never restored.
    void ChatPanel::voiceEnded(const std::string& argTurnId, VoiceEnding argEnding, const std::string& argReason) {
        std::uint64_t session = 0;
        {
            std::lock_guard lock(memberMutex);
            const auto&     s = memberChat;
            if (s.session == 0 || s.voiceTurn.empty() || s.voiceTurn != argTurnId) {
                return;
            }
            session = s.session;
        }
        std::string endStatus = argEnding == VoiceEnding::SPOKEN ? "idle" : "error";
        std::string endMessage;
        std::string finishingMessage;
        if (argEnding == VoiceEnding::SPOKEN) {
            finishingMessage = "Finishing the previous request...";
        } else if (argEnding == VoiceEnding::STOP_UNCERTAIN) {
            endMessage = "CHIM could not confirm the reply sound stopped" +
                (argReason.empty() ? std::string() : " (" + DisplayText::copy(argReason, 40) + ")") + ".";
        } else {
            endMessage = "The reply could not be spoken (" + DisplayText::copy(argReason, 40) + ").";
        }
        {
            std::lock_guard lock(memberMutex);
            auto&           s = memberChat;
            // The panel may have closed, reopened or moved on while the text was built.
            if (s.session != session || s.voiceTurn.empty() || s.voiceTurn != argTurnId) {
                return;
            }
            // Only clears and moves from here on, which cannot throw, so the ending is committed whole.
            s.voiceTurn.clear();
            s.voiceSpeaking = false;
            if (s.activeTurn == argTurnId) {
                s.activeTurn.clear();
                s.activeText.clear();
                s.activeRevision = 0;
                s.status = std::move(endStatus);
                s.message = argEnding == VoiceEnding::SPOKEN && !s.workerTurn.empty() ? std::move(finishingMessage) : std::move(endMessage);
            }
        }
        try {
            render();
        } catch (...) {
            // The committed ending stays owed to the page and the status bar; GameVoice logs the failure.
            memberRenderOwed = true;
            throw;
        }
    }

    // Game thread, from presentDialogue() after its fence, deadline and
    // target checks. Shows the reply only in the panel session that owns this
    // exact turn and target, and only after claimPresentation() succeeds.
    // Anything else is refused and never falls back to the HUD.
    PresentOutcome ChatPanel::present(const TurnFences& argFences, std::uint32_t argRid, const std::string& argSpeaker, const std::string& argText,
        bool argVoiced, bool argContinuation, const std::vector<DisplaySegment>& argSegments) {
        return presentOwned(argFences, argRid, argSpeaker, argText, argVoiced, argContinuation, argSegments);
    }

    // Game thread: this branch can only submit text in its exact UUID/revision panel.
    PresentOutcome ChatPanel::presentNarrator(const TurnFences& fences, const NarratorTarget& target, const std::string& speaker, const std::string& text) {
        return presentOwned(fences, target, speaker, text, false, false, {});
    }

    // One shared claim/transcript path; the target alternatives can never be mistaken for each other.
    PresentOutcome ChatPanel::presentOwned(const TurnFences& argFences, const std::variant<std::uint32_t, NarratorTarget>& target,
        const std::string& argSpeaker, const std::string& argText, bool argVoiced, bool argContinuation, const std::vector<DisplaySegment>& argSegments) {
        PresentOutcome outcome;
        // Check ownership on both sides of the SDK calls without holding our mutex across them.
        const auto nativeContext = memberContext.snapshot();
        const auto ownsPresentation = [&](const ChatState& state) {
            const bool match = std::holds_alternative<NarratorTarget>(target)
                ? state.narrator && *state.narrator == std::get<NarratorTarget>(target)
                : !state.narratorSelector && state.rid == std::get<std::uint32_t>(target);
            return match && state.session != 0 && state.activeTurn == argFences.turnId && state.contextRevision == argFences.contextRevision
                && nativeContext.instanceId == argFences.instanceId && state.fence.instanceId == nativeContext.instanceId
                && state.fence.loadGeneration == nativeContext.loadGeneration;
        };
        {
            std::lock_guard lock(memberMutex);
            if (!ownsPresentation(memberChat)) {
                outcome.reason = "CANCELLED";
                return outcome;
            }
        }
        // A void InteropCall cannot acknowledge pixels; at least require a ready, visible view before claiming.
        if (!memberPrisma || !memberView || !memberDomReady || !memberPrisma->IsValid(memberView) || memberPrisma->IsHidden(memberView)) {
            // Presentation can race the acceptance callback, before activeRevision has reached the panel.
            memberContext.cancelTurn(argFences.turnRevision);
            close("view_unavailable");
            outcome.reason = "CANCELLED";
            return outcome;
        }
        {
            std::lock_guard lock(memberMutex);
            auto&           s = memberChat;
            if (!ownsPresentation(s)) {
                outcome.reason = "CANCELLED";
                return outcome;
            }
            // Full cumulative prefixes always include dialogue; an aside-only delta never relaxes the full-reply reader.
            auto roleLine = s.lines.end();
            if (!argSegments.empty()) {
                if (!readNarrationDisplay(narrationDisplayJson(argSegments), argText)) {
                    outcome.reason = "INTERNAL_ERROR";
                    return outcome;
                }
                if (argContinuation) {
                    roleLine = std::find_if(s.lines.begin(), s.lines.end(), [&](const ChatLine& line) { return line.id == s.roleLineId; });
                    if (!argVoiced || s.activeRevision != argFences.turnRevision || s.voiceTurn != argFences.turnId
                        || roleLine == s.lines.end() || !roleLine->npc || s.roleSpeaker != argSpeaker
                        || argSegments.size() < roleLine->segments.size()
                        || !std::equal(roleLine->segments.begin(), roleLine->segments.end(), argSegments.begin(), [](const DisplaySegment& a, const DisplaySegment& b) {
                            return a.kind == b.kind && a.text == b.text;
                        })) {
                        outcome.reason = "CANCELLED";
                        return outcome;
                    }
                }
            } else if (argContinuation && s.roleLineId != 0) {
                outcome.reason = "CANCELLED";
                return outcome;
            }
            const bool updateRoleLine = roleLine != s.lines.end();
            const auto claim = argVoiced ? memberContext.claimVoicedPresentation(argFences.contextRevision, argFences.turnRevision, argContinuation)
                                         : memberContext.claimPresentation(argFences.contextRevision, argFences.turnRevision);
            switch (claim) {
            case GameContext::Claim::CLAIMED:
                break;
            case GameContext::Claim::CONTEXT_CHANGED:
                outcome.reason = "CONTEXT_CHANGED";
                return outcome;
            case GameContext::Claim::SUPERSEDED:
                outcome.reason = "TURN_SUPERSEDED";
                return outcome;
            default:
                outcome.reason = "CANCELLED";
                return outcome;
            }
            if (!updateRoleLine && s.activeRevision == 0) {
                // The reply arrived before the acceptance result.
                addLine(s, false, s.playerName, s.activeText, s.activeFromVoice);
            }
            if (updateRoleLine) {
                // Keep the stable row ID; the page's existing keyed renderer updates inert tagged spans once.
                roleLine->text = DisplayText::copy(argText, MAX_CHAT_LINE_BYTES, true);
                roleLine->segments = argSegments;
            } else {
                addLine(s, true, argSpeaker, argText);
                s.lines.back().segments = argSegments;
                s.roleLineId = argSegments.empty() ? 0 : s.lines.back().id;
                s.roleSpeaker = argSegments.empty() ? std::string() : argSpeaker;
            }
            if (argVoiced) {
                // The panel keeps owning the turn (Cancel stays available, Send
                // stays off) until the local playback settles.
                s.activeRevision = argFences.turnRevision;
                s.voiceTurn = argFences.turnId;
                s.voiceSpeaking = false;
                s.status = "sending";
                s.message = "Preparing voice...";
            } else {
                s.activeTurn.clear();
                s.activeText.clear();
                s.activeRevision = 0;
                s.status = "idle";
                s.message.clear();
            }
        }
        outcome.presented = true;
        render();
        return outcome;
    }

    // Worker thread: one outstanding callback only; failed delivery cancels the worker fail-closed.
    // A missed task marks recovery; it never permits engine work on the calling worker.
    bool ChatPanel::onVoicePulse() {
        if (memberVoiceCheckQueued.exchange(true)) {
            return true;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberVoiceCheckQueued = false;
            memberVoiceCheckOwed = true;
            return false;
        }
        try {
            tasks->AddTask([this]() {
                memberVoiceCheckQueued = false;
                checkVoiceInput();
            });
            return true;
        } catch (...) {
            memberVoiceCheckQueued = false;
            memberVoiceCheckOwed = true;
            SkseTasks::reportEnqueueFailure("voice_input_check");
            return false;
        }
    }

    // Recovery never performs driver/network cleanup or automatically starts another capture.
    void ChatPanel::applyDeferredVoice() {
        if (memberVoiceCheckOwed.exchange(false)) {
            checkVoiceInput();
        }
    }

    // Only the foreground game process and this exact owned Prisma view can keep a capture alive.
    bool ChatPanel::voiceFocus() const {
        DWORD process = 0;
        const auto window = GetForegroundWindow();
        if (!window || !GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId()) {
            return false;
        }
        return memberPrisma && memberView && memberDomReady && memberPrisma->HasFocus(memberView);
    }

    // Game thread: panel idleness is distinct from global native output quiescence.
    bool ChatPanel::voiceIdle() {
        std::lock_guard lock(memberMutex);
        return memberChat.session != 0 && memberChat.activeTurn.empty() && memberChat.workerTurn.empty()
            && memberChat.cancellingTurn.empty() && memberChat.voiceTurn.empty();
    }

    // Game thread: copy only the stored panel target; no crosshair lookup or provider choice occurs here.
    std::optional<ChatPanel::VoiceTarget> ChatPanel::panelVoiceTarget(VoiceInputMode mode) {
        if (!voiceIdle() || memberCaptureGeneration >= MAX_CHAT_TOKEN) { return std::nullopt; }
        VoiceTarget target;
        {
            std::lock_guard lock(memberMutex);
            if (memberChat.narratorSelector) { return std::nullopt; }
            target.request.session = memberChat.session;
            target.request.targetRid = memberChat.rid;
            target.provenance = memberChat.provenance;
            target.request.context = memberContext.snapshot();
            if (target.request.context.revision != memberChat.contextRevision) { return std::nullopt; }
        }
        target.request.id = "stt_" + randomHexId();
        target.request.mode = mode;
        target.request.generation = memberCaptureGeneration + 1;
        if (!voiceTargetCurrent(target, false)) { return std::nullopt; }
        return target;
    }

    // Game thread: physical actor and original context/session must still match; captures also match generation.
    // The original arm can survive several segments, but never a different panel, actor or load.
    bool ChatPanel::voiceTargetCurrent(const VoiceTarget& target, bool capture) {
        if (!memberOpen.load() || !memberGameState.gameLoaded() || GameState::blockingMenuOpen() || !voiceFocus()) { return false; }
        auto* form = RE::TESForm::LookupByID(target.request.targetRid);
        ReferenceProvenance provenance;
        if (targetFailure(form ? form->As<RE::Actor>() : nullptr, provenance) != nullptr
            || DisplayText::asciiLower(provenance.plugin) != DisplayText::asciiLower(target.provenance.plugin)
            || provenance.localFormId != target.provenance.localFormId) { return false; }
        auto observed = target.request;
        observed.context = memberContext.snapshot();
        {
            std::lock_guard lock(memberMutex);
            observed.session = memberChat.session;
            observed.targetRid = memberChat.rid;
            if (capture) { observed.generation = memberCaptureGeneration; }
        }
        return VoiceInput::sameOwner(target.request, observed);
    }

    // Game thread: admission never waits for an older recorder, network exchange or game-thread task.
    bool ChatPanel::beginVoiceTarget(VoiceTarget target) {
        if (!memberVoiceInput || memberVoiceInput->view().busy || !voiceIdle() || !voiceTargetCurrent(target, true)) { return false; }
        memberVoiceTarget = std::move(target);
        if (!memberVoiceInput->begin(memberVoiceTarget->request)) { memberVoiceTarget.reset();return false; }
        if (!voiceTargetCurrent(*memberVoiceTarget, true)) { cancelVoiceInput();return false; }
        return true;
    }

    // Only AUTO is invalidated; a later PTT owner and its pending held intent are left intact.
    void ChatPanel::cancelAutomaticInput() {
        if (!memberVoiceTarget || memberVoiceTarget->request.mode != VoiceInputMode::AUTO) { return; }
        if (memberCaptureGeneration < MAX_CHAT_TOKEN) { ++memberCaptureGeneration; }
        if (memberVoiceInput) { memberVoiceInput->discardAutomatic(memberVoiceTarget->request); }
        memberVoiceTarget.reset();
        memberOpenMic.cooldown(std::chrono::steady_clock::now());
    }

    // Disarming does not cancel an already accepted chat turn or its playback.
    void ChatPanel::disarmOpenMic(const char* reason) {
        memberOpenMic.disarm();
        memberOpenMicReason = reason;
        memberAutoTarget.reset();
        cancelAutomaticInput();
        if (memberVoiceInput) { memberVoiceInput->watchAutomatic(false); }
    }

    // Generation invalidation precedes asynchronous cleanup; context/close cancellation affects both modes.
    // A held key keeps its latch and is marked stale, so a resent key-down cannot start a new capture.
    void ChatPanel::cancelVoiceInput() {
        if (memberVoiceHeld) { memberVoiceStale = true; }
        disarmOpenMic("interrupted");
        memberPendingManual.reset();
        if (memberVoiceTarget && memberCaptureGeneration < MAX_CHAT_TOKEN) { ++memberCaptureGeneration; }
        memberVoiceTarget.reset();
        if (memberVoiceInput) { memberVoiceInput->cancel(); }
    }

    // A state token is consumed by every accepted or refused Arm; an old UI intent cannot become a later arm.
    // Muting/disarming applies only to automatic capture and never to an accepted chat turn.
    void ChatPanel::openMicCommand(ChatAction action, std::uint64_t expected) {
        { std::lock_guard lock(memberMutex);if (memberChat.narratorSelector) { return; } }
        if (expected != memberOpenMic.generation()) { return; }
        if (action == ChatAction::OPEN_MIC_DISARM) { disarmOpenMic("cancelled");return; }
        if (action == ChatAction::OPEN_MIC_MUTE) {
            if (memberOpenMic.toggleMute(expected)) {
                if (memberOpenMic.muted()) { cancelAutomaticInput(); }
                memberOpenMicReason.clear();
            }
            return;
        }
        if (action != ChatAction::OPEN_MIC_ARM) { return; }
        const auto target = panelVoiceTarget(VoiceInputMode::AUTO);
        if (!memberVoiceInput || !memberWorker || memberVoiceInput->view().busy || memberVoiceHeld || memberPendingManual
            || !memberVoice.captureOutputReliable() || !target || !memberOpenMic.configured()
            || memberVoiceInput->automaticQuotaExhausted(memberOpenMic.generation() + 1)) {
            disarmOpenMic("not_ready");
            return;
        }
        if (!memberOpenMic.begin(expected, std::chrono::steady_clock::now())) { disarmOpenMic("not_ready");return; }
        memberAutoTarget = *target;
        memberAutoTarget->request.automatic = memberOpenMic.policy();
        memberOpenMicReason.clear();
        memberVoiceInput->watchAutomatic(true);
        if (!voiceTargetCurrent(*memberAutoTarget, false)) { disarmOpenMic("interrupted"); }
    }

    // Resume is bounded to this explicit arm and a proven500ms output-quiet interval.
    // Every failure/invalidation disarms; successful speech can pause the same still-valid session.
    void ChatPanel::stepOpenMic() {
        if (!memberOpenMic.armed()) { return; }
        if (!memberVoiceInput || !memberVoiceInput->automaticWatchCurrent() || !memberAutoTarget
            || !voiceTargetCurrent(*memberAutoTarget, false)) { disarmOpenMic("interrupted");return; }
        const auto now = std::chrono::steady_clock::now();
        if (memberOpenMic.expired(now)) { disarmOpenMic("arm_expired");return; }
        if (!memberVoice.captureOutputReliable()) { disarmOpenMic("output_cleanup");return; }
        if (memberVoiceTarget && memberVoiceTarget->request.mode == VoiceInputMode::AUTO
            && !memberVoiceInput->outputCurrent(memberVoiceTarget->request)) {
            cancelAutomaticInput();
            memberOpenMic.pause();
        }
        const auto input = memberVoiceInput->view();
        if (!input.busy && !memberVoiceTarget && memberVoiceInput->automaticQuotaExhausted(memberOpenMic.armId())) {
            disarmOpenMic("upload_limit");return;
        }
        if (memberOpenMic.muted() || memberVoiceHeld || memberPendingManual || memberVoiceTarget || input.busy || !voiceIdle()) {
            memberOpenMic.pause();return;
        }
        const auto quiet = memberVoice.captureQuietRevision();
        if (!quiet) { memberOpenMic.pause();return; }
        if (!memberOpenMic.canListen(now, *quiet)) { return; }
        if (memberCaptureGeneration >= MAX_CHAT_TOKEN) { disarmOpenMic("upload_limit");return; }
        auto target = *memberAutoTarget;
        target.request.id = "stt_" + randomHexId();
        target.request.generation = ++memberCaptureGeneration;
        target.request.outputRevision = *quiet;
        target.request.automatic = memberOpenMic.policy();
        if (!beginVoiceTarget(std::move(target))) { disarmOpenMic("not_ready"); }
    }

    // The same bounded status reflects actual input ownership even while AUTO mute is draining its device.
    OpenMicView ChatPanel::openMicView() {
        OpenMicView view;
        { std::lock_guard lock(memberMutex);if (memberChat.narratorSelector) { view.reason = "narrator_text_only";return view; } }
        view.permitted = memberOpenMic.permitted();view.configured = memberOpenMic.configured();
        view.armed = memberOpenMic.armed();view.muted = memberOpenMic.muted();view.generation = memberOpenMic.generation();
        view.threshold = memberOpenMic.sensitivity();view.endDelayMs = memberOpenMic.endDelayMs();view.muteKey = memberOpenMicMuteKey;
        const auto input = memberVoiceInput ? memberVoiceInput->view() : VoiceInputView{};
        view.captureAutomatic = input.busy && input.automatic;
        view.reason = memberOpenMicReason;
        view.canArm = view.configured && !view.armed && memberVoiceInput && memberWorker && !input.busy && !memberVoiceHeld
            && !memberPendingManual && memberVoice.captureOutputReliable() && voiceIdle() && voiceFocus()
            && memberContext.ready() && memberOpenMic.generation() < MAX_CHAT_TOKEN
            && !memberVoiceInput->automaticQuotaExhausted(memberOpenMic.generation() + 1) && input.reason != "device_cleanup_failed";
        if (!view.permitted) { view.state = "off";view.reason = "disabled"; }
        else if (!view.configured) { view.state = "unavailable";view.reason = "setup"; }
        else if (!memberVoiceInput || !memberWorker) { view.state = "unavailable";view.reason = "not_ready"; }
        else if (!memberVoice.captureOutputReliable()) { view.state = "unavailable";view.reason = "output_cleanup"; }
        else if (input.reason == "device_cleanup_failed") { view.state = "unavailable";view.reason = "device_cleanup_failed"; }
        else if (memberPendingManual) { view.state = "handoff"; }
        else if (view.captureAutomatic) {
            view.state = input.state == "cancelling" ? "cleanup" : input.state;
            if (view.muted) { view.state = "muted"; }
            else if (view.state == "idle") { view.state = "transcribing"; }
        } else if (!view.armed) { view.state = "off"; }
        else if (view.muted) { view.state = "muted"; }
        else if (!voiceIdle() || memberVoiceHeld || input.busy || !memberVoice.captureQuietRevision()) { view.state = "paused"; }
        else { view.state = "armed"; }
        return view;
    }

    // A press during automatic capture discards it first, then holds one original manual intent for at most2s.
    // No automatic PCM is reused, and a key-up before cleanup can never cause a delayed recording.
    // A key-down on a stale hold pauses AUTO and explains once that a release is needed; it never starts PTT.
    void ChatPanel::voiceKey(bool down) {
        if (!down) {
            if (memberVoiceHeld && memberVoiceInput && memberVoiceTarget && memberVoiceTarget->request.mode == VoiceInputMode::PTT) {
                memberVoiceInput->releaseOwner(memberVoiceTarget->request);
            }
            memberVoiceHeld = false;
            memberVoiceStale = false;
            memberVoiceStaleNotified = false;
            memberPendingManual.reset();
            return;
        }
        if (memberVoiceHeld && memberVoiceStale) {
            cancelAutomaticInput();
            memberOpenMic.pause();
            if (memberVoiceStaleNotified) { return; }
            constexpr auto STALE_HOLD_GUIDANCE = "Voice input is unavailable. Release and press again.";
            // The panel is written only when idle; refuse() would turn an active turn's "sending" into "error".
            if (memberOpen.load() && voiceIdle()) {
                memberVoiceStaleNotified = true;
                refuse(STALE_HOLD_GUIDANCE);
            } else if (memberGameState.gameLoaded() && !GameState::blockingMenuOpen()) {
                // A hidden or busy panel is not written; the native notice is the only visible feedback.
                memberVoiceStaleNotified = true;
                RE::DebugNotification(STALE_HOLD_GUIDANCE, nullptr, false);
            }
            return;
        }
        if (memberVoiceHeld) { return; }
        memberVoiceHeld = true;
        const bool wasOpen = memberOpen.load();
        cancelAutomaticInput();
        memberOpenMic.pause();
        memberRunDeferred();
        if (wasOpen && !memberOpen.load()) { return; }
        if (!memberVoiceInput || !memberWorker || !memberGameState.gameLoaded() || GameState::blockingMenuOpen()) { return; }
        if (!memberOpen.load()) { openPanel(); }
        if (memberVoiceInput->view().busy && !memberVoiceInput->view().automatic) { return; }
        const auto target = panelVoiceTarget(VoiceInputMode::PTT);
        if (!target) { return; }
        ++memberCaptureGeneration;
        if (memberVoiceInput->view().busy) {
            // Only AUTO can have been preempted here; an existing manual slot is never queued behind.
            if (memberVoiceInput->view().automatic) {
                memberPendingManual = *target;
                memberManualDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            }
        } else if (!beginVoiceTarget(*target)) { refuse("Voice input is unavailable. Release and press again."); }
        render();
    }

    // Consume exactly once and revalidate the original physical target before the existing chat submission.
    // AUTO mute/expiry/output changes cannot publish text or affect a later PTT owner.
    void ChatPanel::checkVoiceInput() {
        if (!memberVoiceInput) { return; }
        bool current = memberVoiceTarget && voiceTargetCurrent(*memberVoiceTarget, true);
        if (memberVoiceTarget && !current) { cancelVoiceInput(); }
        auto result = memberVoiceInput->takeResult();
        if (result) {
            const bool owned = current && memberVoiceTarget && VoiceInput::sameOwner(memberVoiceTarget->request, result->request);
            const bool automatic = result->request.mode == VoiceInputMode::AUTO;
            if (owned) { memberVoiceTarget.reset(); }
            if (automatic) { memberOpenMic.cooldown(std::chrono::steady_clock::now()); }
            const bool eligible = !automatic || (memberOpenMic.armed() && !memberOpenMic.muted()
                && !memberOpenMic.expired(std::chrono::steady_clock::now()) && memberVoiceInput->outputCurrent(result->request)
                && memberAutoTarget && voiceTargetCurrent(*memberAutoTarget, false));
            if (owned && eligible && result->reason.empty() && validChatText(result->text)) {
                if (!send(result->text, true) && automatic) { disarmOpenMic("transcription_failed"); }
            } else if (automatic && memberOpenMic.armed() && !memberOpenMic.muted()) {
                if (owned && !memberVoiceInput->outputCurrent(result->request)) { memberOpenMic.pause(); }
                else { disarmOpenMic(result->reason.empty() ? "transcription_failed" : result->reason.c_str()); }
            }
        }
        if (memberPendingManual) {
            if (!memberVoiceHeld || !voiceTargetCurrent(*memberPendingManual, true)) { memberPendingManual.reset(); }
            else if (std::chrono::steady_clock::now() >= memberManualDeadline) {
                memberPendingManual.reset();
                disarmOpenMic("manual_handoff_timeout");
                refuse("Push-to-talk did not start during cleanup. Release and press again.");
            } else if (!memberVoiceInput->view().busy) {
                auto target = *memberPendingManual;
                memberPendingManual.reset();
                if (!beginVoiceTarget(std::move(target))) { refuse("Voice input is unavailable. Release and press again."); }
            }
        }
        stepOpenMic();
        const auto input = memberVoiceInput->view();
        const auto automatic = openMicView();
        if (input.busy != memberRenderedVoice.busy || input.state != memberRenderedVoice.state || input.reason != memberRenderedVoice.reason
            || input.automatic != memberRenderedVoice.automatic || !automatic.sameState(memberRenderedOpenMic)) { render(); }
    }

    // Game thread: only a keyboard key-down of the configured key toggles the panel.
    RE::BSEventNotifyControl ChatPanel::KeySink::ProcessEvent(RE::InputEvent* const* argEvent, RE::BSTEventSource<RE::InputEvent*>*) {
        for (auto* event = argEvent ? *argEvent : nullptr; event; event = event->next) {
            if (event->GetEventType() != RE::INPUT_EVENT_TYPE::kButton || event->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
                continue;
            }
            const auto* button = event->AsButtonEvent();
            if (button && button->IsDown() && memberOwner.memberOpenMicMuteKey != 0
                && button->GetIDCode() == memberOwner.memberOpenMicMuteKey) {
                memberOwner.openMicCommand(ChatAction::OPEN_MIC_MUTE, memberOwner.memberOpenMic.generation());
                memberOwner.memberRunDeferred();
                memberOwner.render();
                continue;
            }
            // Release belongs to the latched capture even after a focus/menu/context change.
            if (button && memberOwner.memberVoiceKey != 0 && button->GetIDCode() == memberOwner.memberVoiceKey) {
                if (button->IsUp()) {
                    memberOwner.voiceKey(false);
                } else if (button->IsDown()) {
                    memberOwner.voiceKey(true);
                }
                continue;
            }
            if (memberOwner.memberToggleKey != 0 && button && button->IsDown() && button->GetIDCode() == memberOwner.memberToggleKey) {
                memberOwner.toggle();
                break;
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    // Game thread, at DataLoaded. The key sink is registered even without PrismaUI, so the
    // chat key can explain why the panel is unavailable.
    void ChatPanel::init(std::uint32_t argToggleKey) {
        memberToggleKey = argToggleKey;
        if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
            input->AddEventSink<RE::InputEvent*>(&memberKeySink);
        }
        memberSessionCounter = std::random_device{}() & 0x3FFFFFFFu;
        memberPrisma = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
        if (!memberPrisma) {
            memberLog.write("chat_disabled", "reason=prisma_missing");
            return;
        }
        memberView = memberPrisma->CreateView(CHAT_VIEW_PATH, domReadyCallback);
        if (!memberView || !memberPrisma->IsValid(memberView)) {
            memberView = 0;
            memberLog.write("chat_disabled", "reason=view_create_failed");
            return;
        }
        memberPrisma->Hide(memberView);
        memberPrisma->RegisterJSListener(memberView, CHAT_COMMAND_FUNCTION, commandCallback);
        memberLog.write("chat_view_created", "toggle_key=" + std::to_string(argToggleKey) + " worker=" + (memberWorker ? "1" : "0"));
    }

    // Game thread: the DOM-ready keeps its own check and marks only the current view.
    void ChatPanel::applyDeferredDomReady() {
        if (const auto view = memberDomReadyDeferred.exchange(0); view != 0) {
            domReady(view);
        }
    }

    // Game thread: the check uses the current context and panel state.
    void ChatPanel::applyDeferredCheck() {
        if (memberCheckOwed.exchange(false)) {
            checkContext();
        }
    }

    // Game thread: the render sends the current snapshot. A failing one is owed again for the
    // next recovery step, which runs only on a later event, and never stops the other views'
    // deferred work that follows it.
    void ChatPanel::applyDeferredRender() {
        if (memberRenderOwed.exchange(false)) {
            try {
                render();
            } catch (...) {
                memberRenderOwed = true;
                memberLog.writeFailure("chat_render_deferred_error", {}, {}, std::current_exception());
            }
        }
    }
}
