// The PrismaUI master menu (see MasterMenu.h): the menu session, view and focus, the menu
// key, the native context and target checks, the routing of page commands to the feature
// workers and the hand-over to the chat panel. Page answers and their conversions are in MenuMessages.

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
    // MenuMessages::fitSnapshot keeps it within MAX_RENDER_BYTES and may drop the answers
    // in memberPages as too_large. A ready Learned or Diary page is fenced again here,
    // just before it is published.
    void MasterMenu::render() {
        if (!memberPrisma || !memberView || !memberDomReady) {
            return;
        }
        MenuMessages::nextToken(memberRevision);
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
            const bool scoped = memberPages.npc.state == NpcDetailsState::READY && memberPages.npc.details && !memberPages.npc.customScope.empty();
            memberPages.npc.customUncertainRevision = scoped ? memberCustomUncertainty.highestUnknown(memberDetailsScope) : 0;
            view.pages = memberPages;
            // Keep the parent Details/draft intact; the hidden recent panel is restored from its unchanged buffer on Back.
            if (memberPages.learned.request != 0) {
                view.recent.clear();
                view.recentTruncated = memberRecent.truncated || !memberRecent.lines.empty();
            }
            view.statusBarAvailable = memberStatusBar.isAvailable();
            view.statusBarEnabled = view.statusBarAvailable && memberStatusBar.isEnabled();
            view.miniHudAvailable = memberMiniHud.isAvailable();
            view.miniHudEnabled = view.miniHudAvailable && memberMiniHud.isEnabled();
        }
        const auto fitted = MenuMessages::fitSnapshot(view, memberPages, memberRecent);
        if (fitted.recentDeferred) {
            memberLog.write("menu_render_recent_deferred", "bytes=" + std::to_string(fitted.fullBytes) + " sent=" + std::to_string(fitted.json.size()));
        }
        if (fitted.oversizedBytes != 0) {
            memberLog.write("menu_render_oversized", "bytes=" + std::to_string(fitted.oversizedBytes));
        }
        if (fitted.json.empty()) {
            return;
        }
        // A ready learned answer stays bound to its retained parent Details view until the actual publication.
        if (memberSession != 0 && memberPages.learned.state == NpcDetailsState::READY
            && (!sessionCurrent() || memberPages.learnedParent != memberPages.npc.request || !activationTargetCurrent())) {
            close("learned_view_stale");
            return;
        }
        // Last game-thread fence immediately before publishing a ready diary page to Prisma.
        if (memberSession != 0 && memberPages.diary.state == NpcDetailsState::READY && (!sessionCurrent() || !activationTargetCurrent())) {
            close("diary_view_stale");
            return;
        }
        if (!memberAppearance.empty()) { memberPrisma->InteropCall(memberView, "chim4AppearanceRender", memberAppearance.c_str()); }
        memberPrisma->InteropCall(memberView, MENU_RENDER_FUNCTION, fitted.json.c_str());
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
        if (memberDetailsWorker && memberPages.npc.request != 0) {
            memberDetailsWorker->cancel(memberPages.npc.request);
        }
        if (memberActivationWorker && memberPages.npc.activationRequest != 0) {
            memberActivationWorker->cancel(memberPages.npc.activationRequest);
        }
        if (memberCustomWorker && memberPages.npc.customRequest != 0) { memberCustomWorker->cancel(memberPages.npc.customRequest); }
        memberPages.npc = NpcPageView();
        if (memberSettingsWorker && memberPages.settings.request != 0) {
            memberSettingsWorker->cancel(memberPages.settings.request);
        }
        clearSettingsAnswer();
        memberPages.settings = SettingsPageView();
        if (memberHistoryWorker && memberPages.history.request != 0) {
            memberHistoryWorker->cancel(memberPages.history.request);
        }
        clearDiaryAnswer();
        clearLearnedAnswer();
        memberPages.history = HistoryPageView();
        memberPages.historyBefore.reset();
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

    // Game thread: argContext is a fresh snapshot taken by the caller, so a request is built
    // from the same context it was checked against.
    bool MasterMenu::contextMatches(const ContextSnapshot& argContext) const {
        return memberSession != 0 && argContext.ready && argContext.revision == memberContextRevision
            && memberGameState.loadGeneration() == memberLoadGeneration;
    }

    // Game thread: a late worker result can belong to a closed session, an older context or
    // an earlier load; each is dropped here before its own request generation is compared.
    bool MasterMenu::sessionCurrent() const {
        return memberSession != 0 && memberContext.isCurrent(memberContextRevision) && memberGameState.loadGeneration() == memberLoadGeneration;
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
        if (memberCustomWorker && memberPages.npc.customRequest != 0) { memberCustomWorker->cancel(memberPages.npc.customRequest); }
        memberPages.npc = NpcPageView();
        memberPages.npc.target = captureTarget();
        memberPages.settings = SettingsPageView();
        clearDiaryAnswer();
        clearLearnedAnswer();
        memberPages.history = HistoryPageView();
        memberPages.historyBefore.reset();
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
                                       " npc_target=" + NpcDetailsMessages::targetName(memberPages.npc.target.status));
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
        if (!contextMatches(context)) {
            close("context_changed");
            return;
        }
        clearSettingsAnswer();
        clearHistoryAnswer();
        clearDetailsAnswer();
        memberPages.npc.request = MenuMessages::nextToken(memberDetailsGeneration);
        memberPages.npc.details.reset();
        memberPages.npc.reason.clear();
        memberDetailsScopeRequest = 0;
        if (memberPages.npc.target.status != NpcTargetStatus::OK) {
            memberPages.npc.state = NpcDetailsState::IDLE;
        } else if (!memberDetailsWorker) {
            memberPages.npc.state = NpcDetailsState::UNAVAILABLE;
            memberPages.npc.reason = "no_worker";
        } else if (context.clientId.empty()) {
            memberPages.npc.state = NpcDetailsState::OFFLINE;
            memberPages.npc.reason = "not_connected";
        } else {
            const auto request = MenuMessages::targetRequest<NpcDetailsRequest>(context, memberPages.npc.target, memberPages.npc.request);
            const bool submitted = memberDetailsWorker->submit(request);
            memberPages.npc.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberPages.npc.reason = submitted ? "" : "not_submitted";
            if (submitted) {
                memberDetailsScope = NpcCustomUncertainty::scopeOf(request, 0);
                memberDetailsScopeRequest = memberPages.npc.request;
            }
        }
        memberLog.write("npc_details_requested", "session=" + std::to_string(memberSession) + " request_generation=" + std::to_string(memberPages.npc.request) +
                                                     " state=" + NpcDetailsMessages::stateName(memberPages.npc.state));
        requestActivation();
        render();
    }

    // Game thread. The worker already checked the echoed context and the reference against
    // the request; here the answer must belong to the newest request of the open session in
    // the context the menu was opened in.
    // The browser, Learned, Diary, Custom and activation results share this one task; each is
    // checked by its own apply step first.
    void MasterMenu::applyDetailsResult() {
        applyBrowserResult();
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
        if (!sessionCurrent() || memberPages.npc.state != NpcDetailsState::LOADING || result->requestGeneration != memberPages.npc.request) {
            memberLog.write("npc_details_discarded", "request_generation=" + std::to_string(result->requestGeneration));
            if (settled != 0 && memberSession != 0) {
                render();
            }
            return;
        }
        memberPages.npc.state = result->state;
        memberPages.npc.reason = result->reason;
        memberPages.npc.details = std::move(result->details);
        if (memberPages.npc.state == NpcDetailsState::READY && memberPages.npc.details && memberDetailsScopeRequest == memberPages.npc.request) {
            memberPages.npc.customScope = NpcCustomUncertainty::scopeKey(memberDetailsScope);
        }
        render();
    }

    // Game thread. The page asks again whenever it opens NPC Details, so dropping the
    // answer loses nothing; idle makes a late result of the cancelled request discarded.
    void MasterMenu::clearDetailsAnswer() {
        clearLearnedAnswer();
        if (memberDetailsWorker && memberPages.npc.request != 0) {
            memberDetailsWorker->cancel(memberPages.npc.request);
        }
        if (memberCustomWorker && memberPages.npc.customRequest != 0) { memberCustomWorker->cancel(memberPages.npc.customRequest); }
        memberPages.npc.customState = NpcDetailsState::IDLE;
        memberPages.npc.customReason.clear();
        memberPages.npc.customRequest = 0;
        // The unknown-save records stay; only this view's link to them is dropped.
        memberPages.npc.customScope.clear();
        memberPages.npc.customUncertainRevision = 0;
        memberPages.npc.state = NpcDetailsState::IDLE;
        memberPages.npc.reason.clear();
        memberPages.npc.details.reset();
        if (memberActivationWorker && memberPages.npc.activationRequest != 0) {
            memberActivationWorker->cancel(memberPages.npc.activationRequest);
        }
        memberPages.npc.activationState = NpcDetailsState::IDLE;
        memberPages.npc.activationReason.clear();
        memberPages.npc.activation.reset();
    }

    // Game thread: only native-held identity/revision can accompany the page's explicit text.
    // A command for another view, a duplicate or a blocked state is dropped without a result, so it
    // can never answer a different pending save. A refusal for this exact ready view is answered with
    // a new result token and a not_sent_* or not_submitted reason: nothing reached the server.
    void MasterMenu::requestCustom(const MenuCommand& argCommand) {
        const auto context = memberContext.snapshot();
        if (!contextMatches(context)) { close("context_changed"); return; }
        if (memberPages.npc.customState == NpcDetailsState::LOADING || memberPages.npc.customState == NpcDetailsState::STALE
            || memberPages.npc.customState == NpcDetailsState::UNAVAILABLE || memberPages.npc.customState == NpcDetailsState::OFFLINE
            || argCommand.detailsRequest != memberPages.npc.request || memberPages.npc.state != NpcDetailsState::READY || !memberPages.npc.details) {
            memberLog.write("npc_custom_rejected", "details_request=" + std::to_string(argCommand.detailsRequest) +
                                                   " reason=view_not_ready_or_busy");
            return;
        }
        const auto& details = *memberPages.npc.details;
        std::string refusal;
        if (!memberCustomWorker) {
            refusal = "not_sent_no_worker";
        } else if (details.profileRevision == 0
            || std::find(details.truncated.begin(), details.truncated.end(), "profile.custom") != details.truncated.end()) {
            refusal = "not_sent_read_only";
        } else if (!activationTargetCurrent()) {
            refusal = "not_sent_target";
        }
        auto request = MenuMessages::targetRequest<NpcDetailsRequest>(context, memberPages.npc.target, MenuMessages::nextToken(memberCustomGeneration));
        request.customEdit = true;
        request.characterId = details.characterId;
        request.expectedRevision = details.profileRevision;
        request.custom = argCommand.custom;
        memberPages.npc.customRequest = memberCustomGeneration;
        memberCustomDetailsRequest = memberPages.npc.request;
        if (refusal.empty() && !memberCustomWorker->submit(request)) { refusal = "not_submitted"; }
        // Accepted by the worker only: it may never have been sent, or may commit after a timeout.
        if (refusal.empty()) {
            memberPages.npc.customState = NpcDetailsState::LOADING;
            memberPages.npc.customReason.clear();
            const auto records = memberCustomUncertainty.recordAttempt(NpcCustomUncertainty::scopeOf(request, request.characterId),
                request.expectedRevision, request.requestGeneration);
            memberLog.write("npc_custom_queued", "request_generation=" + std::to_string(request.requestGeneration) +
                                                 " expected_revision=" + std::to_string(request.expectedRevision) +
                                                 " server_outcome=unknown unknown_revisions=" + std::to_string(records));
        } else {
            // Definitely not sent: no unknown-save record; earlier records and their report stay as they are.
            memberPages.npc.customState = refusal == "not_sent_target" ? NpcDetailsState::STALE : NpcDetailsState::UNAVAILABLE;
            memberPages.npc.customReason = refusal;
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
        if (!sessionCurrent() || memberPages.npc.customState != NpcDetailsState::LOADING
            || result->requestGeneration != memberPages.npc.customRequest || memberCustomDetailsRequest != memberPages.npc.request) {
            if (settled != 0 && memberSession != 0) { render(); }
            return;
        }
        if (!activationTargetCurrent()) {
            memberPages.npc.customState = NpcDetailsState::STALE;
            memberPages.npc.customReason = "target_unavailable";
        } else {
            memberPages.npc.customState = result->state;
            memberPages.npc.customReason = result->reason;
            if (result->custom && memberPages.npc.details) {
                memberPages.npc.details->custom = result->custom->text;
                memberPages.npc.details->profileRevision = result->custom->revision;
            }
        }
        render();
    }

    // Game thread: verify the exact captured reference, never pick another same-named actor.
    bool MasterMenu::activationTargetCurrent() const {
        if (memberPages.npc.target.status != NpcTargetStatus::OK) {
            return false;
        }
        auto* form = RE::TESForm::LookupByID(memberPages.npc.target.rid);
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        const auto* player = RE::PlayerCharacter::GetSingleton();
        ReferenceProvenance provenance;
        return actor && player && actor != player && !actor->IsDisabled() && !actor->IsDeleted() && actor->Is3DLoaded()
            && ActorTargeting::targetReach(player, actor) >= 0.0f && ActorTargeting::referenceProvenance(actor, provenance) == nullptr
            && DisplayText::asciiLower(provenance.plugin) == DisplayText::asciiLower(memberPages.npc.target.provenance.plugin)
            && provenance.localFormId == memberPages.npc.target.provenance.localFormId;
    }

    // Game thread: status does not discover; a preference uses only native-held identity and revision.
    void MasterMenu::requestActivation(std::optional<std::string> argPreference) {
        const auto context = memberContext.snapshot();
        if (!contextMatches(context)) {
            close("context_changed");
            return;
        }
        if (memberPages.npc.activationState == NpcDetailsState::LOADING || (argPreference
            && (memberPages.npc.activationState != NpcDetailsState::READY || !memberPages.npc.activation))) {
            return;
        }
        if (!activationTargetCurrent()) {
            memberPages.npc.activationState = NpcDetailsState::STALE;
            memberPages.npc.activationReason = "target_unavailable";
            render();
            return;
        }
        if (memberActivationWorker && memberPages.npc.activationRequest != 0) {
            memberActivationWorker->cancel(memberPages.npc.activationRequest);
        }
        memberPages.npc.activationRequest = MenuMessages::nextToken(memberActivationGeneration);
        auto request = MenuMessages::targetRequest<NpcDetailsRequest>(context, memberPages.npc.target, memberPages.npc.activationRequest);
        request.activation = true;
        request.activationRequestId = context.instanceId + "_a" + std::to_string(memberPages.npc.activationRequest);
        request.preference = std::move(argPreference);
        request.expectedRevision = memberPages.npc.activation ? memberPages.npc.activation->revision : 0;
        const bool submitted = memberActivationWorker && memberActivationWorker->submit(request);
        memberPages.npc.activationState = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
        memberPages.npc.activationReason = submitted ? "" : "not_submitted";
        render();
    }

    // Game thread: each worker has independent slots/cancellation; only scheduling is shared.
    void MasterMenu::applyActivationResult() {
        if (!memberActivationWorker) {
            return;
        }
        auto result = memberActivationWorker->takeResult();
        if (!result || !sessionCurrent() || memberPages.npc.activationState != NpcDetailsState::LOADING
            || result->requestGeneration != memberPages.npc.activationRequest) {
            return;
        }
        if (!activationTargetCurrent()) {
            memberPages.npc.activationState = NpcDetailsState::STALE;
            memberPages.npc.activationReason = "target_unavailable";
        } else {
            memberPages.npc.activationState = result->state;
            memberPages.npc.activationReason = result->reason;
            if (result->activation) {
                memberPages.npc.activation = std::move(result->activation);
            }
        }
        render();
    }

    // Game thread. As clearDetailsAnswer(), for Settings.
    void MasterMenu::clearSettingsAnswer() {
        if (memberNarrationWorker) { memberNarrationWorker->cancel(memberNarrationGeneration); }
        memberNarrationView = 0;
        memberPages.settings.narrationSaveState = "idle";
        memberPages.settings.narrationSaveRequest = 0;
        if (memberSettingsWorker && memberPages.settings.request != 0) {
            memberSettingsWorker->cancel(memberPages.settings.request);
        }
        memberPages.settings.state = NpcDetailsState::IDLE;
        memberPages.settings.reason.clear();
        memberPages.settings.settings.reset();
    }

    // Game thread. As requestDetails(), but a session without an identifiable target asks
    // for global settings (target null) instead of refusing; the target captured at
    // opening is never re-read.
    void MasterMenu::requestSettings() {
        // A save in flight cannot be refreshed or resubmitted. Back/Close can still cancel publication.
        if (memberPages.settings.narrationSaveState == "pending") { return; }
        clearDiaryAnswer();
        const auto context = memberContext.snapshot();
        if (!contextMatches(context)) {
            close("context_changed");
            return;
        }
        clearDetailsAnswer();
        clearSettingsAnswer();
        clearHistoryAnswer();
        memberPages.settings.request = MenuMessages::nextToken(memberSettingsGeneration);
        memberPages.settings.npcScope = memberPages.npc.target.status == NpcTargetStatus::OK;
        if (!memberSettingsWorker) {
            memberPages.settings.state = NpcDetailsState::UNAVAILABLE;
            memberPages.settings.reason = "no_worker";
        } else if (context.clientId.empty()) {
            memberPages.settings.state = NpcDetailsState::OFFLINE;
            memberPages.settings.reason = "not_connected";
        } else {
            // Without an identifiable target the same members are sent with hasTarget false.
            auto request = MenuMessages::targetRequest<SettingsRequest>(context, memberPages.npc.target, memberPages.settings.request);
            request.hasTarget = memberPages.settings.npcScope;
            const bool submitted = memberSettingsWorker->submit(request);
            memberPages.settings.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberPages.settings.reason = submitted ? "" : "not_submitted";
        }
        memberLog.write("settings_requested", "session=" + std::to_string(memberSession) + " request_generation=" + std::to_string(memberPages.settings.request) +
                                                  " scope=" + (memberPages.settings.npcScope ? "npc" : "global") +
                                                  " state=" + NpcDetailsMessages::stateName(memberPages.settings.state));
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
        if (!sessionCurrent() || memberPages.settings.state != NpcDetailsState::LOADING || result->requestGeneration != memberPages.settings.request) {
            memberLog.write("settings_discarded", "request_generation=" + std::to_string(result->requestGeneration));
            return;
        }
        memberPages.settings.state = result->state;
        memberPages.settings.reason = result->reason;
        memberPages.settings.settings = std::move(result->settings);
        if (memberPages.settings.settings && !memberNarrationWorker) {
            memberPages.settings.settings->narrationRevision.reset();
            memberPages.settings.settings->narrationSavedMode.reset();
        }
        render();
    }

    // Game thread: serialize one explicit edit using only current native-held fences and revision.
    void MasterMenu::requestNarration(const MenuCommand& argCommand) {
        const auto context = memberContext.snapshot();
        if (!contextMatches(context) || !memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
            close("context_changed");
            return;
        }
        if (!memberNarrationWorker || memberPages.settings.state != NpcDetailsState::READY || !memberPages.settings.settings ||
            argCommand.settingsRequest != memberPages.settings.request || memberPages.settings.narrationSaveState == "pending" ||
            memberPages.settings.narrationSaveState == "refresh_required") { return; }
        const auto& settings = *memberPages.settings.settings;
        if (!settings.narrationRevision || !settings.narrationSavedMode || *settings.narrationSavedMode == argCommand.narrationMode ||
            memberNarrationGeneration >= MenuMessages::MAX_TOKEN) { return; }
        // A global write with no target: only the SettingsRequest session fences apply, not targetRequest().
        SettingsRequest request;
        request.instanceId = context.instanceId;
        request.clientId = context.clientId;
        request.contextRevision = context.revision;
        request.loadGeneration = context.loadGeneration;
        request.requestGeneration = memberNarrationGeneration + 1;
        request.expectedGlobalRevision = *settings.narrationRevision;
        request.narrationWriteMode = argCommand.narrationMode;
        memberNarrationGeneration = request.requestGeneration;
        memberNarrationView = memberPages.settings.request;
        memberPages.settings.narrationSaveRequest = memberNarrationGeneration;
        memberPages.settings.narrationSaveState = memberNarrationWorker->submit(request) ? "pending" : "refresh_required";
        render();
    }

    // Game thread: a dispatched write can commit after leaving; never apply its old result to a new view.
    void MasterMenu::applyNarrationResult() {
        if (!memberNarrationWorker) { return; }
        auto result = memberNarrationWorker->takeResult();
        if (!result || !sessionCurrent() || memberPages.settings.narrationSaveState != "pending" ||
            result->requestGeneration != memberNarrationGeneration || memberNarrationView != memberPages.settings.request ||
            !memberPages.settings.settings) { return; }
        memberPages.settings.narrationSaveState = "refresh_required";
        if (result->state == NpcDetailsState::READY && result->savedMode) {
            memberPages.settings.settings->narrationRevision = result->globalRevision;
            memberPages.settings.settings->narrationSavedMode = result->savedMode;
            if (memberPages.settings.settings->narrationMode) { memberPages.settings.settings->narrationMode = result->savedMode; }
            memberPages.settings.narrationSaveState = "saved";
        }
        render();
    }

    // Game thread: explicit read navigation for the exact target captured when this session opened.
    void MasterMenu::requestLearned(const MenuCommand& argCommand) {
        const auto context = memberContext.snapshot();
        if (!contextMatches(context)) {
            close("context_changed");
            return;
        }
        const auto cursor = MenuMessages::pageCursor(memberPages, argCommand.action);
        if (cursor.refused) {
            render();
            return;
        }
        if (argCommand.detailsRequest != memberPages.npc.request || memberPages.npc.state != NpcDetailsState::READY || !memberPages.npc.details) {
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
        memberPages.learned.request = MenuMessages::nextToken(memberLearnedGeneration);
        memberPages.learned.pageIndex = cursor.pageIndex;
        memberPages.learnedParent = memberPages.npc.request;
        if (memberPages.npc.target.status != NpcTargetStatus::OK || !activationTargetCurrent()) {
            memberPages.learned.state = NpcDetailsState::STALE;
            memberPages.learned.reason = "target_unavailable";
        } else if (!memberLearnedWorker) {
            memberPages.learned.state = NpcDetailsState::UNAVAILABLE;
            memberPages.learned.reason = "unsupported";
        } else if (context.clientId.empty()) {
            memberPages.learned.state = NpcDetailsState::OFFLINE;
            memberPages.learned.reason = "unreachable";
        } else {
            auto request = MenuMessages::targetRequest<LearnedRequest>(context, memberPages.npc.target, memberPages.learned.request);
            request.before = cursor.before;
            request.expectedRevision = cursor.revision;
            request.expectedEpoch = cursor.epoch;
            request.characterId = memberPages.npc.details->characterId;
            const bool submitted = memberLearnedWorker->submit(request);
            memberPages.learned.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberPages.learned.reason = submitted ? "" : "unavailable";
        }
        render();
    }

    // Game thread: a result may not cross views, loads, menu sessions or physical target identity.
    void MasterMenu::applyLearnedResult() {
        if (!memberLearnedWorker) {
            return;
        }
        auto result = memberLearnedWorker->takeResult();
        if (!result || !sessionCurrent() || memberPages.learned.state != NpcDetailsState::LOADING ||
            result->requestGeneration != memberPages.learned.request || memberPages.learnedParent != memberPages.npc.request) {
            return;
        }
        if (!activationTargetCurrent()) {
            memberPages.learned.state = NpcDetailsState::STALE;
            memberPages.learned.reason = "target_unavailable";
        } else {
            memberPages.learned.state = result->state;
            memberPages.learned.reason = result->reason;
            memberPages.learned.page = std::move(result->page);
        }
        render();
    }

    // Cancels only result publication; reads never enqueue or mutate learned work.
    void MasterMenu::clearLearnedAnswer() {
        if (memberLearnedWorker && memberPages.learned.request != 0) {
            memberLearnedWorker->cancel(memberPages.learned.request);
        }
        memberPages.learned = LearnedPageView();
    }

    // Game thread: explicit read navigation for the exact target captured when this session opened.
    void MasterMenu::requestDiary(MenuAction argAction) {
        const auto context = memberContext.snapshot();
        if (!contextMatches(context)) {
            close("context_changed");
            return;
        }
        const auto cursor = MenuMessages::pageCursor(memberPages, argAction);
        if (cursor.refused) {
            render();
            return;
        }
        clearDetailsAnswer();
        clearSettingsAnswer();
        clearHistoryAnswer();
        clearDiaryAnswer();
        memberPages.diary.request = MenuMessages::nextToken(memberDiaryGeneration);
        memberPages.diary.pageIndex = cursor.pageIndex;
        if (memberPages.npc.target.status != NpcTargetStatus::OK || !activationTargetCurrent()) {
            memberPages.diary.state = NpcDetailsState::STALE;
            memberPages.diary.reason = "target_unavailable";
        } else if (!memberDiaryWorker) {
            memberPages.diary.state = NpcDetailsState::UNAVAILABLE;
            memberPages.diary.reason = "unsupported";
        } else if (context.clientId.empty()) {
            memberPages.diary.state = NpcDetailsState::OFFLINE;
            memberPages.diary.reason = "unreachable";
        } else {
            auto request = MenuMessages::targetRequest<DiaryRequest>(context, memberPages.npc.target, memberPages.diary.request);
            request.before = cursor.before;
            request.expectedRevision = cursor.revision;
            const bool submitted = memberDiaryWorker->submit(request);
            memberPages.diary.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberPages.diary.reason = submitted ? "" : "unavailable";
        }
        render();
    }

    // Game thread: a result may not cross views, loads, menu sessions or physical target identity.
    void MasterMenu::applyDiaryResult() {
        if (!memberDiaryWorker) {
            return;
        }
        auto result = memberDiaryWorker->takeResult();
        if (!result || !sessionCurrent() || memberPages.diary.state != NpcDetailsState::LOADING ||
            result->requestGeneration != memberPages.diary.request) {
            return;
        }
        if (!activationTargetCurrent()) {
            memberPages.diary.state = NpcDetailsState::STALE;
            memberPages.diary.reason = "target_unavailable";
        } else {
            memberPages.diary.state = result->state;
            memberPages.diary.reason = result->reason;
            memberPages.diary.page = std::move(result->page);
        }
        render();
    }

    // Cancels only result publication; reads never enqueue or mutate diary work.
    void MasterMenu::clearDiaryAnswer() {
        if (memberDiaryWorker && memberPages.diary.request != 0) {
            memberDiaryWorker->cancel(memberPages.diary.request);
        }
        memberPages.diary = DiaryPageView();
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
    // opening is never re-read. MenuMessages::pageCursor picks the page from the one on
    // screen; a refused Older or Retry keeps that page as it is and only re-renders it.
    void MasterMenu::requestHistory(MenuAction argAction) {
        clearDiaryAnswer();
        const auto context = memberContext.snapshot();
        if (!contextMatches(context)) {
            close("context_changed");
            return;
        }
        const auto cursor = MenuMessages::pageCursor(memberPages, argAction);
        if (cursor.refused) {
            if (argAction == MenuAction::HISTORY_OLDER) {
                memberLog.write("history_older_refused", "session=" + std::to_string(memberSession));
            } else {
                memberLog.write("history_retry_refused", "session=" + std::to_string(memberSession) + " reason=" + memberPages.history.reason);
            }
            render();
            return;
        }
        clearDetailsAnswer();
        clearSettingsAnswer();
        clearHistoryAnswer();
        memberPages.history.request = MenuMessages::nextToken(memberHistoryGeneration);
        memberPages.history.pageIndex = cursor.pageIndex;
        memberPages.historyBefore = cursor.historyBefore;
        if (memberPages.npc.target.status != NpcTargetStatus::OK) {
            memberPages.history.state = NpcDetailsState::IDLE;
        } else if (!memberHistoryWorker) {
            memberPages.history.state = NpcDetailsState::UNAVAILABLE;
            memberPages.history.reason = "no_worker";
        } else if (context.clientId.empty()) {
            memberPages.history.state = NpcDetailsState::OFFLINE;
            memberPages.history.reason = "not_connected";
        } else {
            auto request = MenuMessages::targetRequest<HistoryRequest>(context, memberPages.npc.target, memberPages.history.request);
            request.before = cursor.historyBefore;
            const bool submitted = memberHistoryWorker->submit(request);
            memberPages.history.state = submitted ? NpcDetailsState::LOADING : NpcDetailsState::UNAVAILABLE;
            memberPages.history.reason = submitted ? "" : "not_submitted";
        }
        memberLog.write("history_requested", "session=" + std::to_string(memberSession) + " request_generation=" + std::to_string(memberPages.history.request) +
                                                 " page=" + std::to_string(memberPages.history.pageIndex) + " state=" + NpcDetailsMessages::stateName(memberPages.history.state));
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
        if (!sessionCurrent() || memberPages.history.state != NpcDetailsState::LOADING || result->requestGeneration != memberPages.history.request) {
            memberLog.write("history_discarded", "request_generation=" + std::to_string(result->requestGeneration));
            return;
        }
        memberPages.history.state = result->state;
        memberPages.history.reason = result->reason;
        memberPages.history.page = std::move(result->page);
        render();
    }

    // Game thread. As clearDetailsAnswer(); the page asks for the newest page again when
    // it opens, so the cursor is dropped with the answer.
    void MasterMenu::clearHistoryAnswer() {
        if (memberHistoryWorker && memberPages.history.request != 0) {
            memberHistoryWorker->cancel(memberPages.history.request);
        }
        memberPages.history.state = NpcDetailsState::IDLE;
        memberPages.history.reason.clear();
        memberPages.history.page.reset();
        memberPages.history.pageIndex = 1;
        memberPages.historyBefore.reset();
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
        if (!contextMatches(context)) {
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
        // Each intent names only what the player asked for; every identity, cursor and revision
        // comes from native state in the method it reaches.
        switch (command.action) {
            case MenuAction::OPEN_CHAT:
                openChat();
                break;
            case MenuAction::OPEN_NARRATORS:
                openChat(true);
                break;
            case MenuAction::OPEN_BROWSER:
                requestBrowser(command);
                break;
            case MenuAction::NPC_DETAILS:
                requestDetails();
                break;
            case MenuAction::NPC_CUSTOM_SAVE:
                requestCustom(command);
                break;
            case MenuAction::NPC_ACTIVATION_REFRESH:
                requestActivation();
                break;
            case MenuAction::NPC_ACTIVATION_SET:
                requestActivation(command.preference);
                break;
            case MenuAction::SETTINGS:
                requestSettings();
                break;
            case MenuAction::SETTINGS_BACK:
                // Only Back from the Settings view on screen cancels its answer.
                if (command.settingsRequest == memberPages.settings.request) {
                    clearSettingsAnswer();
                    render();
                }
                break;
            case MenuAction::NARRATION_SAVE:
                requestNarration(command);
                break;
            case MenuAction::LEARNED_NEWEST:
            case MenuAction::LEARNED_OLDER:
            case MenuAction::LEARNED_REFRESH:
            case MenuAction::LEARNED_BACK:
                requestLearned(command);
                break;
            case MenuAction::DIARY_BACK:
                clearDiaryAnswer();
                render();
                break;
            case MenuAction::DIARY_NEWEST:
            case MenuAction::DIARY_OLDER:
            case MenuAction::DIARY_REFRESH:
                requestDiary(command.action);
                break;
            case MenuAction::HISTORY_NEWEST:
            case MenuAction::HISTORY_OLDER:
            case MenuAction::HISTORY_RETRY:
                requestHistory(command.action);
                break;
            case MenuAction::STATUS_BAR:
                // The switch only changes this game process; an unavailable bar stays off.
                memberStatusBar.setEnabled(!memberStatusBar.isEnabled());
                render();
                break;
            case MenuAction::MINIHUD:
                // Process only, like the status bar; switching on captures the nearby people once.
                memberMiniHud.setEnabled(!memberMiniHud.isEnabled());
                render();
                break;
            case MenuAction::MINIHUD_REFRESH:
                // The only other capture: an explicit request while the MiniHUD is on.
                memberMiniHud.refresh();
                render();
                break;
            case MenuAction::CLOSE:
            default:
                close("ui_close");
                break;
        }
    }

    // Game thread: the page names no URL; the shortcut opens only its configured destination.
    // A request it refuses keeps the earlier generation, so no later result can claim it.
    void MasterMenu::requestBrowser(const MenuCommand& argCommand) {
        const auto context = memberContext.snapshot();
        if (!memberOpen.load() || !contextMatches(context) || !memberGameState.gameLoaded() || GameState::blockingMenuOpen()) {
            close("context_changed");
            return;
        }
        if (memberBrowser) {
            const auto generation = memberBrowserGeneration + 1;
            if (memberBrowser->submit(argCommand.session, memberSession, generation, true)) {
                memberBrowserGeneration = generation;
            }
            memberLog.write("menu_browser_requested", "state=" + memberBrowser->state(memberSession));
        }
        render();
    }

    // Game thread: the context check runs first, so a stale menu closes before an outcome is kept.
    // Any owed result renders once, because a cancelled old result may only release the busy
    // indication in the current view.
    void MasterMenu::applyBrowserResult() {
        if (!memberBrowserOwed.exchange(false) || !memberBrowser) {
            return;
        }
        const auto result = memberBrowser->takeResult();
        checkContext();
        if (result && memberOpen.load() && result->session == memberSession && result->generation == memberBrowserGeneration
            && sessionCurrent()) {
            memberBrowserOutcome = result->opened ? "opened" : "open_failed";
            memberLog.write("menu_browser_result", "state=" + memberBrowserOutcome);
        }
        render();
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
