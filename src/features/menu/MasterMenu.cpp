// The PrismaUI master menu (see MasterMenu.h): menu state, view and focus, the menu key,
// page commands and the hand-over to the chat panel.

#include "features/menu/MasterMenu.h"

#include "core/DisplayText.h"
#include "features/menu/MenuMessages.h"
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
#include <cstring>
#include <random>

namespace chim {
    namespace {
        constexpr auto MENU_VIEW_PATH = "CHIM4/menu.html";
        constexpr auto MENU_RENDER_FUNCTION = "chim4MenuRender";
        constexpr auto MENU_COMMAND_FUNCTION = "chim4MenuCommand";
        constexpr int  MAX_QUEUED_MENU_COMMANDS = 4;
    }

    MasterMenu* MasterMenu::memberInstance = nullptr;

    // Called once at plugin load, before any Prisma callback is registered, so every
    // static callback finds the instance.
    MasterMenu::MasterMenu(GameState& argGameState, GameContext& argContext, ChatPanel& argChatPanel, StatusBar& argStatusBar, MiniHud& argMiniHud,
        Log& argLog, void (*argRunDeferred)()) :
        memberGameState(argGameState), memberContext(argContext), memberChatPanel(argChatPanel), memberStatusBar(argStatusBar), memberMiniHud(argMiniHud),
        memberLog(argLog), memberRunDeferred(argRunDeferred) {
        memberInstance = this;
    }

    // Prisma thread: forwards to the one instance.
    void MasterMenu::domReadyCallback(std::uint64_t argView) {
        if (memberInstance) {
            memberInstance->onDomReady(argView);
        }
    }

    // Prisma listener thread: forwards to the one instance.
    void MasterMenu::commandCallback(const char* argArgument) {
        if (memberInstance) {
            memberInstance->onCommand(argArgument);
        }
    }

    // Game thread: forwards to the one instance.
    void MasterMenu::openFromChatCallback(std::uint64_t argContextRevision, std::uint32_t argLoadGeneration) {
        if (memberInstance) {
            memberInstance->openFromChat(argContextRevision, argLoadGeneration);
        }
    }

    // Game thread, in the one task the chat panel queued before it closed. Deferred work runs first,
    // so a stale context is settled before the check. An open menu is kept, and a context or load that
    // changed since the panel was opened refuses the request. The panel has already closed, so a view
    // that still holds focus gets one visible notice; nothing is retried. openMenu() keeps all of its
    // own checks, including the refusal over a chat panel that was opened again meanwhile.
    void MasterMenu::openFromChat(std::uint64_t argContextRevision, std::uint32_t argLoadGeneration) {
        memberRunDeferred();
        if (memberOpen.load()) {
            memberLog.write("menu_open_skipped", "reason=already_open source=chat");
            return;
        }
        if (memberContext.revision() != argContextRevision || memberGameState.loadGeneration() != argLoadGeneration) {
            memberLog.write("menu_open_refused", "reason=stale_context source=chat");
            return;
        }
        if (memberPrisma && memberPrisma->HasAnyActiveFocus()) {
            memberLog.write("menu_open_refused", "reason=other_view_focused source=chat");
            RE::DebugNotification("CHIM menu cannot open while another view has focus.", nullptr, false);
            return;
        }
        openMenu();
    }

    // Game thread. Sends one complete snapshot; the revision only increases. A closed
    // menu is sent as session 0 and not visible, so the page cannot keep a stale menu.
    // Only one fetched answer is ever filled (requesting one feature clears the others),
    // which keeps the snapshot below MAX_RENDER_BYTES; should it still be longer, the
    // answers are dropped as unavailable/too_large instead of sending a snapshot the page
    // would refuse. A ready History page is first retried with Recent deferred (see below).
    void MasterMenu::render() {
        if (!memberPrisma || !memberView || !memberDomReady) {
            return;
        }
        memberRevision = (std::min)(memberRevision + 1, MenuMessages::MAX_TOKEN);
        MenuView view;
        view.revision = memberRevision;
        view.session = memberSession;
        view.visible = memberSession != 0;
        view.version = memberVersion;
        view.chatBinding = memberChatBinding;
        view.menuBinding = memberMenuBinding;
        view.voiceBinding = memberVoiceBinding;
        view.manualActivationBinding = memberManualActivationBinding;
        view.activationEntry = memberSession != 0 && memberActivationEntry;
        if (memberSession != 0) {
            view.message = DisplayText::copy(memberMessage, MenuMessages::MAX_MESSAGE_BYTES, true);
            view.canOpenChat = memberCanOpenChat;
            view.browser = "not_configured";
            if (!memberBrowserOutcome.empty()) {
                view.browser = memberBrowserOutcome;
            } else if (memberBrowser) {
                view.browser = memberBrowser->state(memberSession);
            }
            view.recent = memberRecent.lines;
            view.recentTruncated = memberRecent.truncated;
            // Only the shown ready view of exactly the same scope reports an earlier unknown save.
            const bool scoped = memberNpc.state == NpcDetailsState::READY && memberNpc.details && !memberNpc.customScope.empty();
            memberNpc.customUncertainRevision = scoped ? memberCustomUncertainty.highestUnknown(memberDetailsScope) : 0;
            view.npc = memberNpc;
            view.settings = memberSettings;
            view.history = memberHistory;
            view.diary = memberDiary;
            view.learned = memberLearned;
            // Keep the parent Details/draft intact; the hidden recent panel is restored from its unchanged buffer on Back.
            if (memberLearned.request != 0) {
                view.recent.clear();
                view.recentTruncated = memberRecent.truncated || !memberRecent.lines.empty();
            }
            view.statusBarAvailable = memberStatusBar.isAvailable();
            view.statusBarEnabled = view.statusBarAvailable && memberStatusBar.isEnabled();
            view.miniHudAvailable = memberMiniHud.isAvailable();
            view.miniHudEnabled = view.miniHudAvailable && memberMiniHud.isEnabled();
        }
        auto json = MenuMessages::renderJson(view);
        // A valid History page and the hidden Recent can each fit yet overflow together. Recent
        // cannot change while the menu is open, so the page can reuse an earlier copy from this
        // session when it exists. The marker also lets a page without that copy report it missing.
        if (json.size() > MenuMessages::MAX_RENDER_BYTES && memberHistory.state == NpcDetailsState::READY && memberHistory.page
            && !view.recent.empty()) {
            const auto fullBytes = json.size();
            view.recent.clear();
            view.recentTruncated = false;
            view.recentDeferred = true;
            json = MenuMessages::renderJson(view);
            if (json.size() <= MenuMessages::MAX_RENDER_BYTES) {
                memberLog.write("menu_render_recent_deferred", "bytes=" + std::to_string(fullBytes) + " sent=" + std::to_string(json.size()));
            }
        }
        if (json.size() > MenuMessages::MAX_RENDER_BYTES) {
            memberLog.write("menu_render_oversized", "bytes=" + std::to_string(json.size()));
            dropOversizedAnswers();
            // The dropped History answer no longer needs the room, so Recent is sent normally again.
            if (view.recentDeferred) {
                view.recent = memberRecent.lines;
                view.recentTruncated = memberRecent.truncated;
                view.recentDeferred = false;
            }
            view.npc = memberNpc;
            view.settings = memberSettings;
            view.history = memberHistory;
            view.diary = memberDiary;
            view.learned = memberLearned;
            json = MenuMessages::renderJson(view);
            if (json.size() > MenuMessages::MAX_RENDER_BYTES) {
                return;
            }
        }
        // A ready learned answer stays bound to its retained parent Details view until the actual publication.
        if (memberSession != 0 && memberLearned.state == NpcDetailsState::READY
            && (!memberContext.isCurrent(memberContextRevision) || memberGameState.loadGeneration() != memberLoadGeneration
                || memberLearnedParent != memberNpc.request || !activationTargetCurrent())) {
            close("learned_view_stale");
            return;
        }
        // Last game-thread fence immediately before publishing a ready diary page to Prisma.
        if (memberSession != 0 && memberDiary.state == NpcDetailsState::READY
            && (!memberContext.isCurrent(memberContextRevision) || memberGameState.loadGeneration() != memberLoadGeneration || !activationTargetCurrent())) {
            close("diary_view_stale");
            return;
        }
        if (!memberAppearance.empty()) { memberPrisma->InteropCall(memberView, "chim4AppearanceRender", memberAppearance.c_str()); }
        memberPrisma->InteropCall(memberView, MENU_RENDER_FUNCTION, json.c_str());
    }

    // Game thread. Releases only the focus this plugin took.
    void MasterMenu::releaseFocus() {
        if (!memberPrisma || !memberView) {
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

    // Game thread. Invalidates the session first, so a command already queued for it
    // is rejected as stale, then releases focus and sends the closed snapshot.
    void MasterMenu::close(const char* argReason) {
        if (memberBrowser) {
            memberBrowser->cancel(++memberBrowserGeneration);
        }
        memberBrowserOutcome.clear();
        const bool wasOpen = memberSession != 0;
        memberSession = 0;
        memberMessage.clear();
        memberCanOpenChat = false;
        memberRecent = RecentSnapshot();
        // A later NPC Details answer of this session is dropped by the worker and by its generation.
        if (memberDetailsWorker && memberNpc.request != 0) {
            memberDetailsWorker->cancel(memberNpc.request);
        }
        if (memberActivationWorker && memberNpc.activationRequest != 0) {
            memberActivationWorker->cancel(memberNpc.activationRequest);
        }
        if (memberCustomWorker && memberNpc.customRequest != 0) { memberCustomWorker->cancel(memberNpc.customRequest); }
        memberNpc = NpcPageView();
        if (memberSettingsWorker && memberSettings.request != 0) {
            memberSettingsWorker->cancel(memberSettings.request);
        }
        clearSettingsAnswer();
        memberSettings = SettingsPageView();
        if (memberHistoryWorker && memberHistory.request != 0) {
            memberHistoryWorker->cancel(memberHistory.request);
        }
        clearDiaryAnswer();
        clearLearnedAnswer();
        memberHistory = HistoryPageView();
        memberHistoryBefore.reset();
        memberOpen = false;
        releaseFocus();
        render();
        if (wasOpen) {
            memberLog.write("menu_closed", std::string("reason=") + argReason);
        }
    }

    // Game thread: compares the context the menu was opened in with the current one.
    void MasterMenu::checkContext() {
        if (!memberOpen.load()) {
            return;
        }
        if (memberContext.revision() != memberContextRevision || !memberContext.ready() || memberGameState.loadGeneration() != memberLoadGeneration) {
            close("context_changed");
        } else if (GameState::blockingMenuOpen()) {
            close("menu");
        }
    }

    // Any thread (GameContext listener). At most one check task is queued.
    void MasterMenu::onContextChanged() {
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
            SkseTasks::reportEnqueueFailure("menu_context_check");
        }
    }

    // Game thread: only an opening blocking menu closes an open menu.
    void MasterMenu::onMenu(std::string_view argMenu, bool argOpening) {
        if (argOpening && memberOpen.load() && GameState::isBlockingMenu(argMenu)) {
            close("menu");
        }
    }

    // Game thread: Chat is offered only with a running chat worker and a server
    // connection; otherwise the message says why and the button stays off.
    void MasterMenu::describeChat(const ContextSnapshot& argContext) {
        memberCanOpenChat = false;
        if (!memberChatPanel.hasWorker()) {
            memberMessage = "CHIM chat is unavailable: check the server address in chim.ini.";
        } else if (argContext.clientId.empty()) {
            memberMessage = "CHIM is not connected to the server.";
        } else if (memberChatPanel.isOpen()) {
            memberMessage = "The chat is already open.";
        } else {
            memberMessage = "Chat opens with the person under your crosshair.";
            memberCanOpenChat = true;
        }
    }

    // Game thread: opens the menu in the current context. It needs PrismaUI, a loaded page,
    // a ready game and no blocking menu, open chat panel or other focused view; otherwise it
    // stays closed. A context change that races the opening closes the menu again before
    // it is shown or takes focus.
    void MasterMenu::openMenu(bool argActivation) {
        // Never replace an open selection or discard an explicit preference draft.
        if (memberOpen.load()) {
            return;
        }
        if (!memberPrisma || !memberView) {
            if (!memberMissingLogged) {
                memberMissingLogged = true;
                memberLog.write("menu_unavailable", "reason=prisma_missing");
            }
            RE::DebugNotification("CHIM menu needs PrismaUI.", nullptr, false);
            return;
        }
        if (!memberDomReady) {
            RE::DebugNotification("CHIM menu is still loading.", nullptr, false);
            return;
        }
        if (!memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
            return;
        }
        // The menu never covers the chat panel, so an active turn is not orphaned.
        if (memberChatPanel.isOpen()) {
            memberLog.write("menu_open_refused", "reason=chat_open");
            return;
        }
        if (memberPrisma->HasAnyActiveFocus()) {
            memberLog.write("menu_open_refused", "reason=other_view_focused");
            return;
        }
        const auto context = memberContext.snapshot();
        if (!context.ready || (argActivation && context.clientId.empty())) {
            if (argActivation) {
                RE::DebugNotification("CHIM activation controls need a ready server connection.", nullptr, false);
            }
            return;
        }
        // The chat panel is closed here, so its recent conversation cannot change while
        // the menu is open; a load or new game closes the menu through the context check.
        // It is copied before the session is assigned, so a failed copy leaves the menu closed.
        memberRecent = memberChatPanel.recentConversation();
        // Captured while the crosshair still shows the person; focus hides it.
        if (memberCustomWorker && memberNpc.customRequest != 0) { memberCustomWorker->cancel(memberNpc.customRequest); }
        memberNpc = NpcPageView();
        memberNpc.target = captureTarget();
        memberSettings = SettingsPageView();
        clearDiaryAnswer();
        clearLearnedAnswer();
        memberHistory = HistoryPageView();
        memberHistoryBefore.reset();
        memberSessionCounter = memberSessionCounter >= MenuMessages::MAX_TOKEN ? 1 : memberSessionCounter + 1;
        memberSession = memberSessionCounter;
        memberActivationEntry = argActivation;
        memberContextRevision = context.revision;
        memberLoadGeneration = memberGameState.loadGeneration();
        describeChat(context);
        memberOpen = true;
        // A context change between the snapshot and memberOpen was skipped by
        // onContextChanged(); re-check before the menu is shown or takes focus.
        if (memberContext.revision() != context.revision || !memberContext.ready()) {
            close("context_changed");
            return;
        }
        render();
        memberPrisma->Show(memberView);
        if (!memberPrisma->Focus(memberView, false, false)) {
            memberLog.write("menu_open_refused", "reason=focus_failed");
            close("focus_failed");
            return;
        }
        memberFocused = true;
        if (argActivation) {
            // Status is read-only: no Details fetch, discovery or preference save on the shortcut.
            requestActivation();
            if (memberSession == 0) {
                return;
            }
        }
        memberLog.write("menu_opened", "session=" + std::to_string(memberSession) + " context_revision=" + std::to_string(context.revision) +
                                       " chat=" + (memberCanOpenChat ? "1" : "0") + " recent_lines=" + std::to_string(memberRecent.lines.size()) +
                                       " npc_target=" + NpcDetailsMessages::targetName(memberNpc.target.status));
    }

    // Game thread: a person counts only when loaded and within reach; a dynamic (FF) or
    // unidentifiable reference is reported as such and never fetched.
    NpcTarget MasterMenu::captureTarget() {
        NpcTarget   target;
        auto*       pick = RE::CrosshairPickData::GetSingleton();
        const auto  ref = pick ? pick->target.get() : RE::NiPointer<RE::TESObjectREFR>();
        auto*       actor = ref ? ref->As<RE::Actor>() : nullptr;
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!actor || !player || actor == player) {
            return target;
        }
        target.rid = actor->GetFormID();
        target.name = DisplayText::copy(ActorTargeting::textOrNull(actor->GetDisplayFullName()).value_or(""), 256, true);
        if (actor->IsDeleted() || !actor->Is3DLoaded() || ActorTargeting::targetReach(player, actor) < 0.0f) {
            target.status = NpcTargetStatus::NOT_ALLOWED;
        } else if ((target.rid >> 24) == 0xFF) {
            target.status = NpcTargetStatus::DYNAMIC;
        } else if (ActorTargeting::referenceProvenance(actor, target.provenance) != nullptr) {
            target.status = NpcTargetStatus::UNSUPPORTED;
        } else {
            target.status = NpcTargetStatus::OK;
        }
        return target;
    }

    // Game thread. The menu's context, load and connection are checked again; a refusal
    // is shown as a state, never retried. Every request gets a new generation, so the
    // answer of an earlier click can no longer be shown.
    void MasterMenu::requestDetails() {
        clearDiaryAnswer();
        const auto context = memberContext.snapshot();
        if (context.revision != memberContextRevision || !context.ready || memberGameState.loadGeneration() != memberLoadGeneration) {
            close("context_changed");
            return;
        }
        clearSettingsAnswer();
        clearHistoryAnswer();
        clearDetailsAnswer();
        memberDetailsGeneration = (std::min)(memberDetailsGeneration + 1, MenuMessages::MAX_TOKEN);
        memberNpc.request = memberDetailsGeneration;
        memberNpc.details.reset();
        memberNpc.reason.clear();
        memberDetailsScopeRequest = 0;
        if (memberNpc.target.status != NpcTargetStatus::OK) {
            memberNpc.state = NpcDetailsState::IDLE;
        } else if (!memberDetailsWorker) {
            memberNpc.state = NpcDetailsState::UNAVAILABLE;
            memberNpc.reason = "no_worker";
        } else if (context.clientId.empty()) {
            memberNpc.state = NpcDetailsState::OFFLINE;
            memberNpc.reason = "not_connected";
        } else {
            NpcDetailsRequest request;
            request.instanceId = context.instanceId;
            request.clientId = context.clientId;
            request.contextRevision = context.revision;
            request.loadGeneration = context.loadGeneration;
            request.rid = memberNpc.target.rid;
            request.provenance = memberNpc.target.provenance;
            request.requestGeneration = memberNpc.request;
            const bool submitted = memberDetailsWorker->submit(request);
            memberNpc.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberNpc.reason = submitted ? "" : "not_submitted";
            if (submitted) {
                memberDetailsScope = NpcCustomUncertainty::scopeOf(request, 0);
                memberDetailsScopeRequest = memberNpc.request;
            }
        }
        memberLog.write("npc_details_requested", "session=" + std::to_string(memberSession) + " request_generation=" + std::to_string(memberNpc.request) +
                                                     " state=" + NpcDetailsMessages::stateName(memberNpc.state));
        requestActivation();
        render();
    }

    // Game thread. The worker already checked the echoed context and the reference against
    // the request; here the answer must belong to the newest request of the open session in
    // the context the menu was opened in.
    void MasterMenu::applyDetailsResult() {
        if (memberBrowserOwed.exchange(false) && memberBrowser) {
            const auto result = memberBrowser->takeResult();
            checkContext();
            if (result && memberOpen.load() && result->session == memberSession && result->generation == memberBrowserGeneration &&
                memberContext.isCurrent(memberContextRevision) && memberGameState.loadGeneration() == memberLoadGeneration) {
                memberBrowserOutcome = result->opened ? "opened" : "open_failed";
                memberLog.write("menu_browser_result", "state=" + memberBrowserOutcome);
            }
            // A cancelled old result may only release the global busy indication in the current fresh view.
            render();
        }
        applyLearnedResult();
        applyDiaryResult();
        applyCustomResult();
        applyActivationResult();
        if (!memberDetailsWorker) {
            return;
        }
        auto result = memberDetailsWorker->takeResult();
        if (!result) {
            return;
        }
        // The worker checked this answer against the stored request, so it is server evidence for that
        // request's scope even when the view below drops it. Only a higher profile revision settles.
        std::size_t settled = 0;
        if (result->requestGeneration == memberDetailsScopeRequest && result->state == NpcDetailsState::READY && result->details) {
            memberDetailsScope.characterId = result->details->characterId;
            settled = memberCustomUncertainty.settleBelow(memberDetailsScope, result->details->profileRevision);
            if (settled != 0) {
                memberLog.write("npc_custom_unknown_settled", "evidence=details_revision request_generation=" + std::to_string(result->requestGeneration) +
                                                              " profile_revision=" + std::to_string(result->details->profileRevision) +
                                                              " settled=" + std::to_string(settled));
            }
        }
        if (memberSession == 0 || memberNpc.state != NpcDetailsState::LOADING || result->requestGeneration != memberNpc.request ||
            !memberContext.isCurrent(memberContextRevision) || memberGameState.loadGeneration() != memberLoadGeneration) {
            memberLog.write("npc_details_discarded", "request_generation=" + std::to_string(result->requestGeneration));
            if (settled != 0 && memberSession != 0) {
                render();
            }
            return;
        }
        memberNpc.state = result->state;
        memberNpc.reason = result->reason;
        memberNpc.details = std::move(result->details);
        if (memberNpc.state == NpcDetailsState::READY && memberNpc.details && memberDetailsScopeRequest == memberNpc.request) {
            memberNpc.customScope = NpcCustomUncertainty::scopeKey(memberDetailsScope);
        }
        render();
    }

    // Game thread. The page asks again whenever it opens NPC Details, so dropping the
    // answer loses nothing; idle makes a late result of the cancelled request discarded.
    void MasterMenu::clearDetailsAnswer() {
        clearLearnedAnswer();
        if (memberDetailsWorker && memberNpc.request != 0) {
            memberDetailsWorker->cancel(memberNpc.request);
        }
        if (memberCustomWorker && memberNpc.customRequest != 0) { memberCustomWorker->cancel(memberNpc.customRequest); }
        memberNpc.customState = NpcDetailsState::IDLE;
        memberNpc.customReason.clear();
        memberNpc.customRequest = 0;
        // The unknown-save records stay; only this view's link to them is dropped.
        memberNpc.customScope.clear();
        memberNpc.customUncertainRevision = 0;
        memberNpc.state = NpcDetailsState::IDLE;
        memberNpc.reason.clear();
        memberNpc.details.reset();
        if (memberActivationWorker && memberNpc.activationRequest != 0) {
            memberActivationWorker->cancel(memberNpc.activationRequest);
        }
        memberNpc.activationState = NpcDetailsState::IDLE;
        memberNpc.activationReason.clear();
        memberNpc.activation.reset();
    }

    // Game thread: only native-held identity/revision can accompany the page's explicit text.
    // A command for another view, a duplicate or a blocked state is dropped without a result, so it
    // can never answer a different pending save. A refusal for this exact ready view is answered with
    // a new result token and a not_sent_* or not_submitted reason: nothing reached the server.
    void MasterMenu::requestCustom(const MenuCommand& argCommand) {
        const auto context = memberContext.snapshot();
        if (memberSession == 0 || context.revision != memberContextRevision || !context.ready
            || memberGameState.loadGeneration() != memberLoadGeneration) { close("context_changed"); return; }
        if (memberNpc.customState == NpcDetailsState::LOADING || memberNpc.customState == NpcDetailsState::STALE
            || memberNpc.customState == NpcDetailsState::UNAVAILABLE || memberNpc.customState == NpcDetailsState::OFFLINE
            || argCommand.detailsRequest != memberNpc.request || memberNpc.state != NpcDetailsState::READY || !memberNpc.details) {
            memberLog.write("npc_custom_rejected", "details_request=" + std::to_string(argCommand.detailsRequest) +
                                                   " reason=view_not_ready_or_busy");
            return;
        }
        const auto& details = *memberNpc.details;
        std::string refusal;
        if (!memberCustomWorker) {
            refusal = "not_sent_no_worker";
        } else if (details.profileRevision == 0
            || std::find(details.truncated.begin(), details.truncated.end(), "profile.custom") != details.truncated.end()) {
            refusal = "not_sent_read_only";
        } else if (!activationTargetCurrent()) {
            refusal = "not_sent_target";
        }
        NpcDetailsRequest request;
        request.instanceId = context.instanceId;
        request.clientId = context.clientId;
        request.contextRevision = context.revision;
        request.loadGeneration = context.loadGeneration;
        request.rid = memberNpc.target.rid;
        request.provenance = memberNpc.target.provenance;
        request.customEdit = true;
        request.characterId = details.characterId;
        request.expectedRevision = details.profileRevision;
        request.custom = argCommand.custom;
        memberCustomGeneration = (std::min)(memberCustomGeneration + 1, MenuMessages::MAX_TOKEN);
        request.requestGeneration = memberCustomGeneration;
        memberNpc.customRequest = memberCustomGeneration;
        memberCustomDetailsRequest = memberNpc.request;
        if (refusal.empty() && !memberCustomWorker->submit(request)) { refusal = "not_submitted"; }
        // Accepted by the worker only: it may never have been sent, or may commit after a timeout.
        if (refusal.empty()) {
            memberNpc.customState = NpcDetailsState::LOADING;
            memberNpc.customReason.clear();
            const auto records = memberCustomUncertainty.recordAttempt(NpcCustomUncertainty::scopeOf(request, request.characterId),
                request.expectedRevision, request.requestGeneration);
            memberLog.write("npc_custom_queued", "request_generation=" + std::to_string(request.requestGeneration) +
                                                 " expected_revision=" + std::to_string(request.expectedRevision) +
                                                 " server_outcome=unknown unknown_revisions=" + std::to_string(records));
        } else {
            // Definitely not sent: no unknown-save record; earlier records and their report stay as they are.
            memberNpc.customState = refusal == "not_sent_target" ? NpcDetailsState::STALE : NpcDetailsState::UNAVAILABLE;
            memberNpc.customReason = refusal;
            memberLog.write("npc_custom_not_sent", "request_generation=" + std::to_string(request.requestGeneration) +
                                                   " reason=" + refusal);
        }
        render();
    }

    // Game thread: stale sessions/loads/views drop results; a dispatched save may already have committed.
    // The record is settled first through its own stored request, so a valid late result still counts.
    void MasterMenu::applyCustomResult() {
        if (!memberCustomWorker) { return; }
        auto result = memberCustomWorker->takeResult();
        if (!result) { return; }
        const auto settled = memberCustomUncertainty.applyResult(*result);
        if (settled != 0) {
            memberLog.write("npc_custom_unknown_settled", std::string("evidence=") + (result->state == NpcDetailsState::READY ? "saved_revision" : "revision_conflict") +
                                                          " request_generation=" + std::to_string(result->requestGeneration) +
                                                          " settled=" + std::to_string(settled));
        }
        if (memberSession == 0 || memberNpc.customState != NpcDetailsState::LOADING
            || result->requestGeneration != memberNpc.customRequest || memberCustomDetailsRequest != memberNpc.request
            || !memberContext.isCurrent(memberContextRevision) || memberGameState.loadGeneration() != memberLoadGeneration) {
            if (settled != 0 && memberSession != 0) { render(); }
            return;
        }
        if (!activationTargetCurrent()) {
            memberNpc.customState = NpcDetailsState::STALE;
            memberNpc.customReason = "target_unavailable";
        } else {
            memberNpc.customState = result->state;
            memberNpc.customReason = result->reason;
            if (result->custom && memberNpc.details) {
                memberNpc.details->custom = result->custom->text;
                memberNpc.details->profileRevision = result->custom->revision;
            }
        }
        render();
    }

    // Game thread: verify the exact captured reference, never pick another same-named actor.
    bool MasterMenu::activationTargetCurrent() const {
        if (memberNpc.target.status != NpcTargetStatus::OK) {
            return false;
        }
        auto* form = RE::TESForm::LookupByID(memberNpc.target.rid);
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        const auto* player = RE::PlayerCharacter::GetSingleton();
        ReferenceProvenance provenance;
        return actor && player && actor != player && !actor->IsDisabled() && !actor->IsDeleted() && actor->Is3DLoaded()
            && ActorTargeting::targetReach(player, actor) >= 0.0f && ActorTargeting::referenceProvenance(actor, provenance) == nullptr
            && DisplayText::asciiLower(provenance.plugin) == DisplayText::asciiLower(memberNpc.target.provenance.plugin)
            && provenance.localFormId == memberNpc.target.provenance.localFormId;
    }

    // Game thread: status does not discover; a preference uses only native-held identity and revision.
    void MasterMenu::requestActivation(std::optional<std::string> argPreference) {
        const auto context = memberContext.snapshot();
        if (memberSession == 0 || context.revision != memberContextRevision || !context.ready
            || memberGameState.loadGeneration() != memberLoadGeneration) {
            close("context_changed");
            return;
        }
        if (memberNpc.activationState == NpcDetailsState::LOADING || (argPreference
            && (memberNpc.activationState != NpcDetailsState::READY || !memberNpc.activation))) {
            return;
        }
        if (!activationTargetCurrent()) {
            memberNpc.activationState = NpcDetailsState::STALE;
            memberNpc.activationReason = "target_unavailable";
            render();
            return;
        }
        if (memberActivationWorker && memberNpc.activationRequest != 0) {
            memberActivationWorker->cancel(memberNpc.activationRequest);
        }
        memberActivationGeneration = (std::min)(memberActivationGeneration + 1, MenuMessages::MAX_TOKEN);
        memberNpc.activationRequest = memberActivationGeneration;
        NpcDetailsRequest request;
        request.instanceId = context.instanceId;
        request.clientId = context.clientId;
        request.contextRevision = context.revision;
        request.loadGeneration = context.loadGeneration;
        request.rid = memberNpc.target.rid;
        request.provenance = memberNpc.target.provenance;
        request.requestGeneration = memberNpc.activationRequest;
        request.activation = true;
        request.activationRequestId = context.instanceId + "_a" + std::to_string(memberNpc.activationRequest);
        request.preference = std::move(argPreference);
        request.expectedRevision = memberNpc.activation ? memberNpc.activation->revision : 0;
        const bool submitted = memberActivationWorker && memberActivationWorker->submit(request);
        memberNpc.activationState = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
        memberNpc.activationReason = submitted ? "" : "not_submitted";
        render();
    }

    // Game thread: each worker has independent slots/cancellation; only scheduling is shared.
    void MasterMenu::applyActivationResult() {
        if (!memberActivationWorker) {
            return;
        }
        auto result = memberActivationWorker->takeResult();
        if (!result || memberSession == 0 || memberNpc.activationState != NpcDetailsState::LOADING
            || result->requestGeneration != memberNpc.activationRequest || !memberContext.isCurrent(memberContextRevision)
            || memberGameState.loadGeneration() != memberLoadGeneration) {
            return;
        }
        if (!activationTargetCurrent()) {
            memberNpc.activationState = NpcDetailsState::STALE;
            memberNpc.activationReason = "target_unavailable";
        } else {
            memberNpc.activationState = result->state;
            memberNpc.activationReason = result->reason;
            if (result->activation) {
                memberNpc.activation = std::move(result->activation);
            }
        }
        render();
    }

    // Game thread. As clearDetailsAnswer(), for Settings.
    void MasterMenu::clearSettingsAnswer() {
        if (memberNarrationWorker) { memberNarrationWorker->cancel(memberNarrationGeneration); }
        memberNarrationView = 0;
        memberSettings.narrationSaveState = "idle";
        memberSettings.narrationSaveRequest = 0;
        if (memberSettingsWorker && memberSettings.request != 0) {
            memberSettingsWorker->cancel(memberSettings.request);
        }
        memberSettings.state = NpcDetailsState::IDLE;
        memberSettings.reason.clear();
        memberSettings.settings.reset();
    }

    // Game thread. A filled answer becomes unavailable/too_large; requests are kept.
    void MasterMenu::dropOversizedAnswers() {
        if (memberLearned.page) { memberLearned.state = NpcDetailsState::UNAVAILABLE;memberLearned.reason = "too_large";memberLearned.page.reset(); }
        if (memberDiary.page) {
            memberDiary.state = NpcDetailsState::UNAVAILABLE;
            memberDiary.reason = "too_large";
            memberDiary.page.reset();
        }
        if (memberNpc.details) {
            memberNpc.state = NpcDetailsState::UNAVAILABLE;
            memberNpc.reason = "too_large";
            memberNpc.details.reset();
            memberNpc.customScope.clear();
            memberNpc.customUncertainRevision = 0;
        }
        if (memberSettings.settings) {
            memberSettings.state = NpcDetailsState::UNAVAILABLE;
            memberSettings.reason = "too_large";
            memberSettings.settings.reset();
        }
        if (memberHistory.page) {
            memberHistory.state = NpcDetailsState::UNAVAILABLE;
            memberHistory.reason = "too_large";
            memberHistory.page.reset();
        }
    }

    // Game thread. As requestDetails(), but a session without an identifiable target asks
    // for global settings (target null) instead of refusing; the target captured at
    // opening is never re-read.
    void MasterMenu::requestSettings() {
        // A save in flight cannot be refreshed or resubmitted. Back/Close can still cancel publication.
        if (memberSettings.narrationSaveState == "pending") { return; }
        clearDiaryAnswer();
        const auto context = memberContext.snapshot();
        if (context.revision != memberContextRevision || !context.ready || memberGameState.loadGeneration() != memberLoadGeneration) {
            close("context_changed");
            return;
        }
        clearDetailsAnswer();
        clearSettingsAnswer();
        clearHistoryAnswer();
        memberSettingsGeneration = (std::min)(memberSettingsGeneration + 1, MenuMessages::MAX_TOKEN);
        memberSettings.request = memberSettingsGeneration;
        memberSettings.npcScope = memberNpc.target.status == NpcTargetStatus::OK;
        if (!memberSettingsWorker) {
            memberSettings.state = NpcDetailsState::UNAVAILABLE;
            memberSettings.reason = "no_worker";
        } else if (context.clientId.empty()) {
            memberSettings.state = NpcDetailsState::OFFLINE;
            memberSettings.reason = "not_connected";
        } else {
            SettingsRequest request;
            request.instanceId = context.instanceId;
            request.clientId = context.clientId;
            request.contextRevision = context.revision;
            request.loadGeneration = context.loadGeneration;
            request.hasTarget = memberSettings.npcScope;
            request.rid = memberNpc.target.rid;
            request.provenance = memberNpc.target.provenance;
            request.requestGeneration = memberSettings.request;
            const bool submitted = memberSettingsWorker->submit(request);
            memberSettings.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberSettings.reason = submitted ? "" : "not_submitted";
        }
        memberLog.write("settings_requested", "session=" + std::to_string(memberSession) + " request_generation=" + std::to_string(memberSettings.request) +
                                                  " scope=" + (memberSettings.npcScope ? "npc" : "global") +
                                                  " state=" + NpcDetailsMessages::stateName(memberSettings.state));
        render();
    }

    // Game thread. The worker already checked the echoed context and the target status
    // against the request; here the answer must belong to the newest request of the open
    // session in the context the menu was opened in.
    void MasterMenu::applySettingsResult() {
        if (!memberSettingsWorker) {
            return;
        }
        auto result = memberSettingsWorker->takeResult();
        if (!result) {
            return;
        }
        if (memberSession == 0 || memberSettings.state != NpcDetailsState::LOADING || result->requestGeneration != memberSettings.request ||
            !memberContext.isCurrent(memberContextRevision) || memberGameState.loadGeneration() != memberLoadGeneration) {
            memberLog.write("settings_discarded", "request_generation=" + std::to_string(result->requestGeneration));
            return;
        }
        memberSettings.state = result->state;
        memberSettings.reason = result->reason;
        memberSettings.settings = std::move(result->settings);
        if (memberSettings.settings && !memberNarrationWorker) {
            memberSettings.settings->narrationRevision.reset();
            memberSettings.settings->narrationSavedMode.reset();
        }
        render();
    }

    // Game thread: serialize one explicit edit using only current native-held fences and revision.
    void MasterMenu::requestNarration(const MenuCommand& argCommand) {
        const auto context = memberContext.snapshot();
        if (memberSession == 0 || !context.ready || context.revision != memberContextRevision ||
            memberGameState.loadGeneration() != memberLoadGeneration || !memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
            close("context_changed");
            return;
        }
        if (!memberNarrationWorker || memberSettings.state != NpcDetailsState::READY || !memberSettings.settings ||
            argCommand.settingsRequest != memberSettings.request || memberSettings.narrationSaveState == "pending" ||
            memberSettings.narrationSaveState == "refresh_required") { return; }
        const auto& settings = *memberSettings.settings;
        if (!settings.narrationRevision || !settings.narrationSavedMode || *settings.narrationSavedMode == argCommand.narrationMode ||
            memberNarrationGeneration >= MenuMessages::MAX_TOKEN) { return; }
        SettingsRequest request;
        request.instanceId = context.instanceId;
        request.clientId = context.clientId;
        request.contextRevision = context.revision;
        request.loadGeneration = context.loadGeneration;
        request.requestGeneration = memberNarrationGeneration + 1;
        request.expectedGlobalRevision = *settings.narrationRevision;
        request.narrationWriteMode = argCommand.narrationMode;
        memberNarrationGeneration = request.requestGeneration;
        memberNarrationView = memberSettings.request;
        memberSettings.narrationSaveRequest = memberNarrationGeneration;
        memberSettings.narrationSaveState = memberNarrationWorker->submit(request) ? "pending" : "refresh_required";
        render();
    }

    // Game thread: a dispatched write can commit after leaving; never apply its old result to a new view.
    void MasterMenu::applyNarrationResult() {
        if (!memberNarrationWorker) { return; }
        auto result = memberNarrationWorker->takeResult();
        if (!result || memberSession == 0 || memberSettings.narrationSaveState != "pending" ||
            result->requestGeneration != memberNarrationGeneration || memberNarrationView != memberSettings.request ||
            !memberSettings.settings || !memberContext.isCurrent(memberContextRevision) ||
            memberGameState.loadGeneration() != memberLoadGeneration) { return; }
        memberSettings.narrationSaveState = "refresh_required";
        if (result->state == NpcDetailsState::READY && result->savedMode) {
            memberSettings.settings->narrationRevision = result->globalRevision;
            memberSettings.settings->narrationSavedMode = result->savedMode;
            if (memberSettings.settings->narrationMode) { memberSettings.settings->narrationMode = result->savedMode; }
            memberSettings.narrationSaveState = "saved";
        }
        render();
    }

    // Game thread: explicit read navigation for the exact target captured when this session opened.
    void MasterMenu::requestLearned(const MenuCommand& argCommand) {
        const auto context = memberContext.snapshot();
        if (memberSession == 0 || context.revision != memberContextRevision || !context.ready ||
            memberGameState.loadGeneration() != memberLoadGeneration) {
            close("context_changed");
            return;
        }
        std::optional<std::string> before;
        std::optional<std::uint64_t> revision;
        std::optional<std::uint64_t> epoch;
        std::uint32_t pageIndex = 1;
        if (argCommand.action == MenuAction::LEARNED_OLDER) {
            if (memberLearned.state != NpcDetailsState::READY || !memberLearned.page || !memberLearned.page->hasMore ||
                !memberLearned.page->older || !memberLearned.page->revision || !memberLearned.page->epoch) {
                render();
                return;
            }
            before = memberLearned.page->older;
            revision = memberLearned.page->revision;
            epoch = memberLearned.page->epoch;
            pageIndex = memberLearned.pageIndex + 1;
        }
        if (argCommand.detailsRequest != memberNpc.request || memberNpc.state != NpcDetailsState::READY || !memberNpc.details) {
            return;
        }
        if (argCommand.action == MenuAction::LEARNED_BACK) {
            clearLearnedAnswer();
            render();
            return;
        }
        clearSettingsAnswer();
        clearHistoryAnswer();
        clearDiaryAnswer();
        clearLearnedAnswer();
        memberLearnedGeneration = (std::min)(memberLearnedGeneration + 1, MenuMessages::MAX_TOKEN);
        memberLearned.request = memberLearnedGeneration;
        memberLearned.pageIndex = pageIndex;
        memberLearnedParent = memberNpc.request;
        if (memberNpc.target.status != NpcTargetStatus::OK || !activationTargetCurrent()) {
            memberLearned.state = NpcDetailsState::STALE;
            memberLearned.reason = "target_unavailable";
        } else if (!memberLearnedWorker) {
            memberLearned.state = NpcDetailsState::UNAVAILABLE;
            memberLearned.reason = "unsupported";
        } else if (context.clientId.empty()) {
            memberLearned.state = NpcDetailsState::OFFLINE;
            memberLearned.reason = "unreachable";
        } else {
            LearnedRequest request;
            request.instanceId = context.instanceId;
            request.clientId = context.clientId;
            request.contextRevision = context.revision;
            request.loadGeneration = context.loadGeneration;
            request.rid = memberNpc.target.rid;
            request.provenance = memberNpc.target.provenance;
            request.before = before;
            request.expectedRevision = revision;
            request.expectedEpoch = epoch;
            request.characterId = memberNpc.details->characterId;
            request.requestGeneration = memberLearned.request;
            const bool submitted = memberLearnedWorker->submit(request);
            memberLearned.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberLearned.reason = submitted ? "" : "unavailable";
        }
        render();
    }

    // Game thread: a result may not cross views, loads, menu sessions or physical target identity.
    void MasterMenu::applyLearnedResult() {
        if (!memberLearnedWorker) {
            return;
        }
        auto result = memberLearnedWorker->takeResult();
        if (!result || memberSession == 0 || memberLearned.state != NpcDetailsState::LOADING ||
            result->requestGeneration != memberLearned.request || memberLearnedParent != memberNpc.request || !memberContext.isCurrent(memberContextRevision) ||
            memberGameState.loadGeneration() != memberLoadGeneration) {
            return;
        }
        if (!activationTargetCurrent()) {
            memberLearned.state = NpcDetailsState::STALE;
            memberLearned.reason = "target_unavailable";
        } else {
            memberLearned.state = result->state;
            memberLearned.reason = result->reason;
            memberLearned.page = std::move(result->page);
        }
        render();
    }

    // Cancels only result publication; reads never enqueue or mutate learned work.
    void MasterMenu::clearLearnedAnswer() {
        if (memberLearnedWorker && memberLearned.request != 0) {
            memberLearnedWorker->cancel(memberLearned.request);
        }
        memberLearned = LearnedPageView();
    }

    // Game thread: explicit read navigation for the exact target captured when this session opened.
    void MasterMenu::requestDiary(MenuAction argAction) {
        const auto context = memberContext.snapshot();
        if (memberSession == 0 || context.revision != memberContextRevision || !context.ready ||
            memberGameState.loadGeneration() != memberLoadGeneration) {
            close("context_changed");
            return;
        }
        std::optional<std::string> before;
        std::optional<std::uint64_t> revision;
        std::uint32_t pageIndex = 1;
        if (argAction == MenuAction::DIARY_OLDER) {
            if (memberDiary.state != NpcDetailsState::READY || !memberDiary.page || !memberDiary.page->hasMore ||
                !memberDiary.page->older || !memberDiary.page->revision) {
                render();
                return;
            }
            before = memberDiary.page->older;
            revision = memberDiary.page->revision;
            pageIndex = memberDiary.pageIndex + 1;
        }
        clearDetailsAnswer();
        clearSettingsAnswer();
        clearHistoryAnswer();
        clearDiaryAnswer();
        memberDiaryGeneration = (std::min)(memberDiaryGeneration + 1, MenuMessages::MAX_TOKEN);
        memberDiary.request = memberDiaryGeneration;
        memberDiary.pageIndex = pageIndex;
        if (memberNpc.target.status != NpcTargetStatus::OK || !activationTargetCurrent()) {
            memberDiary.state = NpcDetailsState::STALE;
            memberDiary.reason = "target_unavailable";
        } else if (!memberDiaryWorker) {
            memberDiary.state = NpcDetailsState::UNAVAILABLE;
            memberDiary.reason = "unsupported";
        } else if (context.clientId.empty()) {
            memberDiary.state = NpcDetailsState::OFFLINE;
            memberDiary.reason = "unreachable";
        } else {
            DiaryRequest request;
            request.instanceId = context.instanceId;
            request.clientId = context.clientId;
            request.contextRevision = context.revision;
            request.loadGeneration = context.loadGeneration;
            request.rid = memberNpc.target.rid;
            request.provenance = memberNpc.target.provenance;
            request.before = before;
            request.expectedRevision = revision;
            request.requestGeneration = memberDiary.request;
            const bool submitted = memberDiaryWorker->submit(request);
            memberDiary.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberDiary.reason = submitted ? "" : "unavailable";
        }
        render();
    }

    // Game thread: a result may not cross views, loads, menu sessions or physical target identity.
    void MasterMenu::applyDiaryResult() {
        if (!memberDiaryWorker) {
            return;
        }
        auto result = memberDiaryWorker->takeResult();
        if (!result || memberSession == 0 || memberDiary.state != NpcDetailsState::LOADING ||
            result->requestGeneration != memberDiary.request || !memberContext.isCurrent(memberContextRevision) ||
            memberGameState.loadGeneration() != memberLoadGeneration) {
            return;
        }
        if (!activationTargetCurrent()) {
            memberDiary.state = NpcDetailsState::STALE;
            memberDiary.reason = "target_unavailable";
        } else {
            memberDiary.state = result->state;
            memberDiary.reason = result->reason;
            memberDiary.page = std::move(result->page);
        }
        render();
    }

    // Cancels only result publication; reads never enqueue or mutate diary work.
    void MasterMenu::clearDiaryAnswer() {
        if (memberDiaryWorker && memberDiary.request != 0) {
            memberDiaryWorker->cancel(memberDiary.request);
        }
        memberDiary = DiaryPageView();
    }

    // Any thread. At most one task is queued; if it cannot be, the recovery step applies it.
    void MasterMenu::onSettingsResult() {
        if (memberSettingsQueued.exchange(true)) {
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberSettingsQueued = false;
            memberSettingsOwed = true;
            SkseTasks::reportEnqueueFailure("menu_settings");
            return;
        }
        try {
            tasks->AddTask([this]() {
                memberSettingsQueued = false;
                applySettingsResult();
                applyNarrationResult();
            });
        } catch (...) {
            memberSettingsQueued = false;
            memberSettingsOwed = true;
            SkseTasks::reportEnqueueFailure("menu_settings");
        }
    }

    // Game thread. As requestDetails(), for the same pinned target; the target captured at
    // opening is never re-read. Older is refused unless the page on screen is a ready answer
    // with an older cursor, so the page cannot invent or replay a cursor; a refused Older
    // keeps the page as it is and only re-renders it. Retry repeats the last cursor, except
    // that a refused cursor recovers with the newest page and a refused request or identity
    // is not repeated, because the same request would be refused again.
    void MasterMenu::requestHistory(MenuAction argAction) {
        clearDiaryAnswer();
        const auto context = memberContext.snapshot();
        if (context.revision != memberContextRevision || !context.ready || memberGameState.loadGeneration() != memberLoadGeneration) {
            close("context_changed");
            return;
        }
        std::optional<std::uint64_t> before;
        std::uint32_t                pageIndex = 1;
        if (argAction == MenuAction::HISTORY_OLDER) {
            const auto& page = memberHistory.page;
            if (memberHistory.state != NpcDetailsState::READY || !page || !page->hasMore || !page->nextBefore) {
                memberLog.write("history_older_refused", "session=" + std::to_string(memberSession));
                render();
                return;
            }
            before = page->nextBefore;
            pageIndex = memberHistory.pageIndex < 0xFFFFFFFFu ? memberHistory.pageIndex + 1 : memberHistory.pageIndex;
        } else if (argAction == MenuAction::HISTORY_RETRY && memberHistory.state != NpcDetailsState::IDLE) {
            const auto& reason = memberHistory.reason;
            if (reason == "bad_request" || reason == "identity_rejected") {
                memberLog.write("history_retry_refused", "session=" + std::to_string(memberSession) + " reason=" + reason);
                render();
                return;
            }
            if (reason != "invalid_cursor") {
                before = memberHistoryBefore;
                pageIndex = memberHistory.pageIndex;
            }
        }
        clearDetailsAnswer();
        clearSettingsAnswer();
        clearHistoryAnswer();
        memberHistoryGeneration = (std::min)(memberHistoryGeneration + 1, MenuMessages::MAX_TOKEN);
        memberHistory.request = memberHistoryGeneration;
        memberHistory.pageIndex = pageIndex;
        memberHistoryBefore = before;
        if (memberNpc.target.status != NpcTargetStatus::OK) {
            memberHistory.state = NpcDetailsState::IDLE;
        } else if (!memberHistoryWorker) {
            memberHistory.state = NpcDetailsState::UNAVAILABLE;
            memberHistory.reason = "no_worker";
        } else if (context.clientId.empty()) {
            memberHistory.state = NpcDetailsState::OFFLINE;
            memberHistory.reason = "not_connected";
        } else {
            HistoryRequest request;
            request.instanceId = context.instanceId;
            request.clientId = context.clientId;
            request.contextRevision = context.revision;
            request.loadGeneration = context.loadGeneration;
            request.rid = memberNpc.target.rid;
            request.provenance = memberNpc.target.provenance;
            request.before = before;
            request.requestGeneration = memberHistory.request;
            const bool submitted = memberHistoryWorker->submit(request);
            memberHistory.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberHistory.reason = submitted ? "" : "not_submitted";
        }
        memberLog.write("history_requested", "session=" + std::to_string(memberSession) + " request_generation=" + std::to_string(memberHistory.request) +
                                                 " page=" + std::to_string(memberHistory.pageIndex) + " state=" + NpcDetailsMessages::stateName(memberHistory.state));
        render();
    }

    // Game thread. The worker already checked the echoed context, cursor and page; here the
    // answer must belong to the newest request of the open session in the menu's context.
    void MasterMenu::applyHistoryResult() {
        if (!memberHistoryWorker) {
            return;
        }
        auto result = memberHistoryWorker->takeResult();
        if (!result) {
            return;
        }
        if (memberSession == 0 || memberHistory.state != NpcDetailsState::LOADING || result->requestGeneration != memberHistory.request ||
            !memberContext.isCurrent(memberContextRevision) || memberGameState.loadGeneration() != memberLoadGeneration) {
            memberLog.write("history_discarded", "request_generation=" + std::to_string(result->requestGeneration));
            return;
        }
        memberHistory.state = result->state;
        memberHistory.reason = result->reason;
        memberHistory.page = std::move(result->page);
        render();
    }

    // Game thread. As clearDetailsAnswer(); the page asks for the newest page again when
    // it opens, so the cursor is dropped with the answer.
    void MasterMenu::clearHistoryAnswer() {
        if (memberHistoryWorker && memberHistory.request != 0) {
            memberHistoryWorker->cancel(memberHistory.request);
        }
        memberHistory.state = NpcDetailsState::IDLE;
        memberHistory.reason.clear();
        memberHistory.page.reset();
        memberHistory.pageIndex = 1;
        memberHistoryBefore.reset();
    }

    // Any thread. At most one task is queued; if it cannot be, the recovery step applies it.
    void MasterMenu::onHistoryResult() {
        if (memberHistoryQueued.exchange(true)) {
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberHistoryQueued = false;
            memberHistoryOwed = true;
            SkseTasks::reportEnqueueFailure("menu_history");
            return;
        }
        try {
            tasks->AddTask([this]() {
                memberHistoryQueued = false;
                applyHistoryResult();
            });
        } catch (...) {
            memberHistoryQueued = false;
            memberHistoryOwed = true;
            SkseTasks::reportEnqueueFailure("menu_history");
        }
    }

    // Any thread. At most one task is queued; if it cannot be, the recovery step applies it.
    void MasterMenu::onDetailsResult() {
        if (memberDetailsQueued.exchange(true)) {
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberDetailsQueued = false;
            memberDetailsOwed = true;
            SkseTasks::reportEnqueueFailure("menu_npc_details");
            return;
        }
        try {
            tasks->AddTask([this]() {
                memberDetailsQueued = false;
                applyDetailsResult();
            });
        } catch (...) {
            memberDetailsQueued = false;
            memberDetailsOwed = true;
            SkseTasks::reportEnqueueFailure("menu_npc_details");
        }
    }

    // Game thread, from the menu key. Deferred work runs first, so a page whose
    // DOM-ready task was lost is no longer reported as loading.
    void MasterMenu::toggle() {
        // Read first: a deferred context check may close the menu, and the key
        // press must then not reopen it.
        const bool open = memberOpen.load();
        memberRunDeferred();
        if (open) {
            close("hotkey");
        } else {
            openMenu();
        }
    }

    // Game thread: the context, load and menus captured at opening are checked again. A
    // refusal keeps the menu open with the reason and the Chat button off. Otherwise the
    // menu releases its focus and closes first, and a later game-thread task asks the chat
    // panel to open for the actor under the crosshair, fenced to the same context.
    void MasterMenu::openChat(bool argNarrators) {
        const auto context = memberContext.snapshot();
        if (context.revision != memberContextRevision || !context.ready || memberGameState.loadGeneration() != memberLoadGeneration) {
            close("context_changed");
            return;
        }
        if (!memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
            close("menu");
            return;
        }
        if (!argNarrators) { describeChat(context); }
        if ((!argNarrators && !memberCanOpenChat) || (argNarrators && !memberChatPanel.hasWorker())) {
            memberLog.write("menu_open_chat_refused", "session=" + std::to_string(memberSession));
            render();
            return;
        }
        const auto expectedContext = memberContextRevision;
        close("open_chat");

        const auto* tasks = SKSE::GetTaskInterface();
        bool        queued = false;
        if (tasks) {
            try {
                tasks->AddTask([this, expectedContext, argNarrators]() {
                    if (argNarrators) { memberChatPanel.requestNarrators(expectedContext); }
                    else { memberChatPanel.requestOpen(expectedContext); }
                });
                queued = true;
            } catch (...) {
                SkseTasks::reportEnqueueFailure("menu_open_chat");
            }
        }
        if (!queued) {
            // Not replayed later: a delayed chat opening would surprise the player.
            memberLog.write("menu_open_chat_dropped", "reason=task_not_queued");
            RE::DebugNotification("CHIM could not open the chat. Press the chat key to try again.", nullptr, false);
        }
    }

    // Game thread: one copied page command. Deferred work runs first, so an owed
    // context check closes a stale menu before its command is applied.
    void MasterMenu::applyCommand(const std::string& argJson) {
        memberRunDeferred();
        const auto command = MenuMessages::parseCommand(argJson);
        if (command.action == MenuAction::INVALID) {
            memberLog.write("menu_command_rejected", "reason=malformed");
            return;
        }
        if (memberSession == 0 || command.session != memberSession) {
            memberLog.write("menu_command_rejected", "reason=stale_session");
            return;
        }
        if (command.action == MenuAction::NARRATION_SAVE) {
            requestNarration(command);
        } else if (command.action == MenuAction::SETTINGS_BACK) {
            if (command.settingsRequest == memberSettings.request) { clearSettingsAnswer();render(); }
        } else if (command.action == MenuAction::NPC_CUSTOM_SAVE) {
            requestCustom(command);
        } else if (command.action == MenuAction::OPEN_BROWSER) {
            const auto context = memberContext.snapshot();
            if (!memberOpen.load() || !context.ready || context.revision != memberContextRevision ||
                memberGameState.loadGeneration() != memberLoadGeneration || !memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
                close("context_changed");
                return;
            }
            if (memberBrowser) {
                const auto generation = memberBrowserGeneration + 1;
                if (memberBrowser->submit(command.session, memberSession, generation, true)) {
                    memberBrowserGeneration = generation;
                }
                memberLog.write("menu_browser_requested", "state=" + memberBrowser->state(memberSession));
            }
            render();
        } else if (command.action == MenuAction::OPEN_CHAT) {
            openChat();
        } else if (command.action == MenuAction::OPEN_NARRATORS) {
            openChat(true);
        } else if (command.action == MenuAction::NPC_DETAILS) {
            requestDetails();
        } else if (command.action == MenuAction::NPC_ACTIVATION_REFRESH) {
            requestActivation();
        } else if (command.action == MenuAction::NPC_ACTIVATION_SET) {
            requestActivation(command.preference);
        } else if (command.action == MenuAction::SETTINGS) {
            requestSettings();
        } else if (command.action == MenuAction::LEARNED_NEWEST || command.action == MenuAction::LEARNED_OLDER
            || command.action == MenuAction::LEARNED_REFRESH || command.action == MenuAction::LEARNED_BACK) {
            requestLearned(command);
        } else if (command.action == MenuAction::DIARY_BACK) {
            clearDiaryAnswer();render();
        } else if (command.action == MenuAction::DIARY_NEWEST || command.action == MenuAction::DIARY_OLDER || command.action == MenuAction::DIARY_REFRESH) {
            requestDiary(command.action);
        } else if (command.action == MenuAction::HISTORY_NEWEST || command.action == MenuAction::HISTORY_OLDER || command.action == MenuAction::HISTORY_RETRY) {
            requestHistory(command.action);
        } else if (command.action == MenuAction::STATUS_BAR) {
            // The switch only changes this game process; an unavailable bar stays off.
            memberStatusBar.setEnabled(!memberStatusBar.isEnabled());
            render();
        } else if (command.action == MenuAction::MINIHUD) {
            // Process only, like the status bar; switching on captures the nearby people once.
            memberMiniHud.setEnabled(!memberMiniHud.isEnabled());
            render();
        } else if (command.action == MenuAction::MINIHUD_REFRESH) {
            // The only other capture: an explicit request while the MiniHUD is on.
            memberMiniHud.refresh();
            render();
        } else {
            close("ui_close");
        }
    }

    // Prisma listener thread: copies at most MAX_COMMAND_BYTES and queues at most
    // MAX_QUEUED_MENU_COMMANDS game-thread tasks.
    void MasterMenu::onCommand(const char* argArgument) {
        if (!argArgument) {
            return;
        }
        const auto length = strnlen(argArgument, MenuMessages::MAX_CUSTOM_COMMAND_BYTES + 1);
        if (length > MenuMessages::MAX_CUSTOM_COMMAND_BYTES) {
            memberLog.write("menu_command_rejected", "reason=oversized");
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return;
        }
        if (memberCommandsQueued.fetch_add(1) >= MAX_QUEUED_MENU_COMMANDS) {
            --memberCommandsQueued;
            memberLog.write("menu_command_rejected", "reason=queue_full");
            return;
        }
        try {
            tasks->AddTask([this, command = std::string(argArgument, length)]() {
                --memberCommandsQueued;
                applyCommand(command);
            });
        } catch (...) {
            // The command is dropped, not replayed; the owed render resynchronises the page.
            --memberCommandsQueued;
            memberRenderOwed = true;
            SkseTasks::reportEnqueueFailure("menu_command");
        }
    }

    // Game thread: the page of this view finished loading. Only the current view
    // is marked ready, once.
    void MasterMenu::domReady(std::uint64_t argView) {
        if (argView != memberView || memberDomReady) {
            return;
        }
        memberDomReady = true;
        memberLog.write("menu_view_ready");
        render();
    }

    // Prisma thread: queues domReady(). If that fails, the view is kept for the
    // recovery step, so the menu does not stay "still loading".
    void MasterMenu::onDomReady(std::uint64_t argView) {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberDomReadyDeferred = argView;
            SkseTasks::reportEnqueueFailure("menu_dom_ready");
            return;
        }
        try {
            tasks->AddTask([this, argView]() { domReady(argView); });
        } catch (...) {
            memberDomReadyDeferred = argView;
            SkseTasks::reportEnqueueFailure("menu_dom_ready");
        }
    }

    // Game thread: only a keyboard key-down of the configured key toggles the menu.
    RE::BSEventNotifyControl MasterMenu::KeySink::ProcessEvent(RE::InputEvent* const* argEvent, RE::BSTEventSource<RE::InputEvent*>*) {
        for (auto* event = argEvent ? *argEvent : nullptr; event; event = event->next) {
            if (event->GetEventType() != RE::INPUT_EVENT_TYPE::kButton || event->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
                continue;
            }
            const auto* button = event->AsButtonEvent();
            if (memberOwner.memberManualActivationBinding.effective != 0 && button && button->IsDown()
                && button->GetIDCode() == memberOwner.memberManualActivationBinding.effective) {
                const bool open = memberOwner.memberOpen.load();
                memberOwner.memberRunDeferred();
                if (!open) {
                    memberOwner.openMenu(true);
                }
                break;
            }
            if (memberOwner.memberToggleKey != 0 && button && button->IsDown() && button->GetIDCode() == memberOwner.memberToggleKey) {
                memberOwner.toggle();
                break;
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    // Game thread, at DataLoaded. The view is created even with no key, because the chat panel's
    // Menu button opens it. The key sink is registered only for a bound menu or activation key,
    // even without PrismaUI, so that key can explain why the menu is unavailable. The chat panel
    // gets its Menu button only after the view was created.
    void MasterMenu::init(std::uint32_t argToggleKey) {
        memberToggleKey = argToggleKey;
        if (argToggleKey != 0 || memberManualActivationBinding.effective != 0) {
            if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
                input->AddEventSink<RE::InputEvent*>(&memberKeySink);
            }
        } else {
            memberLog.write("menu_key_unbound", "open_from=chat");
        }
        memberSessionCounter = std::random_device{}() & 0x3FFFFFFFu;
        const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
        memberVersion = DisplayText::copy(plugin ? plugin->GetVersion().string(".") : std::string(), MenuMessages::MAX_VERSION_BYTES);
        memberPrisma = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
        if (!memberPrisma) {
            memberLog.write("menu_disabled", "reason=prisma_missing");
            return;
        }
        memberView = memberPrisma->CreateView(MENU_VIEW_PATH, domReadyCallback);
        if (!memberView || !memberPrisma->IsValid(memberView)) {
            memberView = 0;
            memberLog.write("menu_disabled", "reason=view_create_failed");
            return;
        }
        memberPrisma->Hide(memberView);
        memberPrisma->RegisterJSListener(memberView, MENU_COMMAND_FUNCTION, commandCallback);
        memberChatPanel.setMenuOpener(&MasterMenu::openFromChatCallback);
        memberLog.write("menu_view_created", "toggle_key=" + std::to_string(argToggleKey));
    }

    // Game thread: the DOM-ready keeps its own check and marks only the current view.
    void MasterMenu::applyDeferredDomReady() {
        if (const auto view = memberDomReadyDeferred.exchange(0); view != 0) {
            domReady(view);
        }
    }

    // Game thread: the check uses the current context and menu state.
    void MasterMenu::applyDeferredCheck() {
        if (memberCheckOwed.exchange(false)) {
            checkContext();
        }
    }

    // Game thread: the render sends the current snapshot; an owed NPC Details, Settings or History
    // result is checked like a queued one.
    void MasterMenu::applyDeferredRender() {
        if (memberRenderOwed.exchange(false)) {
            render();
        }
        if (memberDetailsOwed.exchange(false)) {
            applyDetailsResult();
        }
        if (memberSettingsOwed.exchange(false)) {
            applySettingsResult();
            applyNarrationResult();
        }
        if (memberHistoryOwed.exchange(false)) {
            applyHistoryResult();
        }
    }
}
