// The PrismaUI MiniHUD (see MiniHud.h): its view, the player's switch, the bounded capture
// of nearby people and the de-duplicated snapshots.

#include "features/minihud/MiniHud.h"

#include "core/DisplayText.h"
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
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace chim {
    namespace {
        constexpr auto MINIHUD_VIEW_PATH = "CHIM4/minihud.html";
        constexpr auto MINIHUD_RENDER_FUNCTION = "chim4MiniHudRender";
        // The race keyword the engine uses for people; creatures and horses do not have it.
        constexpr auto NPC_RACE_KEYWORD = "ActorTypeNPC";

        // Every blocking menu needs its own entry in the set.
        static_assert(GameState::BLOCKING_MENU_COUNT <= BlockingMenuSet::CAPACITY);
        // onMenu() clears the snapshot by moving a default one in, which must not throw.
        static_assert(std::is_nothrow_move_assignable_v<MiniHudSnapshot>);
    }

    MiniHud* MiniHud::memberInstance = nullptr;

    // Called once at plugin load, before the view and its DOM-ready callback exist.
    MiniHud::MiniHud(GameState& argGameState, GameContext& argContext, Log& argLog) :
        memberGameState(argGameState), memberContext(argContext), memberLog(argLog) {
        memberInstance = this;
    }

    // Prisma thread: forwards to the one instance.
    void MiniHud::domReadyCallback(std::uint64_t argView) {
        if (memberInstance) {
            memberInstance->onDomReady(argView);
        }
    }

    // Game thread. Only the first MAX_SCAN_CANDIDATES handles are examined, whatever the
    // engine lists, so the work per capture is bounded. Each handle is resolved to a
    // reference-counted pointer that is released at the end of its iteration; only the form
    // ID, a cleaned name, the distance and two flags are copied. A person counts when loaded,
    // enabled, of a people race and within the same reach the chat uses (ActorTargeting).
    MiniHudSnapshot MiniHud::readNearby() {
        auto*       processes = RE::ProcessLists::GetSingleton();
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!processes || !player || !player->GetParentCell()) {
            MiniHudSnapshot snapshot;
            snapshot.state = MiniHudCapture::UNAVAILABLE;
            return snapshot;
        }
        const auto&       handles = processes->highActorHandles;
        const std::size_t total = handles.size();
        const std::size_t limit = (std::min)(total, MiniHudModel::MAX_SCAN_CANDIDATES);
        std::vector<NearbyActor> candidates;
        candidates.reserve(limit);
        for (std::size_t index = 0; index < limit; ++index) {
            const auto actor = handles[static_cast<RE::BSTArray<RE::ActorHandle>::size_type>(index)].get();
            if (!actor || actor.get() == player) {
                continue;
            }
            if (actor->IsDeleted() || actor->IsDisabled() || !actor->Is3DLoaded()) {
                continue;
            }
            const auto* race = actor->GetRace();
            if (!race || !race->HasKeywordString(NPC_RACE_KEYWORD)) {
                continue;
            }
            const float distance = ActorTargeting::targetReach(player, actor.get());
            if (distance < 0.0f) {
                continue;
            }
            NearbyActor nearby;
            nearby.rid = actor->GetFormID();
            nearby.name = DisplayText::copy(ActorTargeting::textOrNull(actor->GetDisplayFullName()).value_or(""), MiniHudModel::MAX_NAME_BYTES, true);
            nearby.distance = distance;
            nearby.dead = actor->IsDead();
            nearby.combat = actor->IsInCombat();
            candidates.push_back(std::move(nearby));
        }
        return MiniHudModel::normalize(std::move(candidates), total > limit);
    }

    // Game thread. The fences are read before the engine, so a context change during the
    // capture leaves a snapshot that the next render (queued by that change) clears. An
    // admitted attempt takes its capture number before reading, so a failed read is shown
    // under its own number rather than the previous capture's.
    void MiniHud::capture() noexcept {
        MiniHudSnapshot snapshot;
        std::uint64_t   sequence = 0;
        const auto      contextRevision = memberContext.revision();
        const auto      loadGeneration = memberGameState.loadGeneration();
        try {
            if (memberGameState.contextReady() && !memberBlockingMenus.any() && !GameState::blockingMenuOpen()) {
                memberCaptureCount = (std::min)(memberCaptureCount + 1, MiniHudModel::MAX_TOKEN);
                sequence = memberCaptureCount;
                snapshot = readNearby();
                snapshot.sequence = sequence;
                snapshot.contextRevision = contextRevision;
                snapshot.loadGeneration = loadGeneration;
            }
        } catch (...) {
            snapshot = MiniHudSnapshot{};
            snapshot.state = MiniHudCapture::UNAVAILABLE;
            snapshot.sequence = sequence;
            snapshot.contextRevision = contextRevision;
            snapshot.loadGeneration = loadGeneration;
            memberLog.writeFailure("minihud_capture_failed", {}, {}, std::current_exception());
        }
        memberSnapshot = std::move(snapshot);
        try {
            const char* state = "skipped";
            if (memberSnapshot.state == MiniHudCapture::READY) {
                state = "ready";
            } else if (memberSnapshot.state == MiniHudCapture::UNAVAILABLE) {
                state = "unavailable";
            }
            memberLog.write("minihud_captured", std::string("state=") + state + " sequence=" + std::to_string(memberSnapshot.sequence) +
                                                    " found=" + std::to_string(memberSnapshot.found) + " shown=" + std::to_string(memberSnapshot.actors.size()) +
                                                    " scan_limited=" + (memberSnapshot.scanLimited ? "1" : "0"));
        } catch (...) {
            // The capture itself succeeded; only its log line was lost.
        }
    }

    // Game thread. The inputs are read now, so a render queued earlier always shows the
    // current state. A snapshot from another context or load is dropped, not only hidden.
    // The page gets the snapshot before the view is shown, and the cleared hidden snapshot
    // before it is hidden. The snapshot is recorded as sent only after every call
    // succeeded; any failure goes to recoverRenderFailure(). Focus is never requested.
    void MiniHud::render() noexcept {
        if (!memberPrisma || !memberView || !memberDomReady) {
            return;
        }
        try {
            MiniHudInputs inputs;
            inputs.enabled = memberEnabled;
            inputs.available = true;
            inputs.gameReady = memberGameState.contextReady();
            // The menu events decide; the engine check can only add hiding.
            inputs.blockingMenu = memberBlockingMenus.any() || GameState::blockingMenuOpen();
            inputs.contextRevision = memberContext.revision();
            inputs.loadGeneration = memberGameState.loadGeneration();
            if (memberSnapshot.state != MiniHudCapture::NONE &&
                !MiniHudModel::isCurrent(memberSnapshot, inputs.contextRevision, inputs.loadGeneration)) {
                memberSnapshot = MiniHudSnapshot{};
            }
            inputs.snapshot = memberSnapshot;
            auto view = MiniHudModel::derive(inputs);
            if (!memberModel.changed(view)) {
                return;
            }
            view.revision = memberModel.takeRevision();
            const auto json = MiniHudModel::renderJson(view);
            if (!memberAppearance.empty()) { memberPrisma->InteropCall(memberView, "chim4AppearanceRender", memberAppearance.c_str()); }
            memberPrisma->InteropCall(memberView, MINIHUD_RENDER_FUNCTION, json.c_str());
            const bool hidden = memberPrisma->IsHidden(memberView);
            if (view.visible && hidden) {
                memberPrisma->Show(memberView);
            } else if (!view.visible && !hidden) {
                memberPrisma->Hide(memberView);
            }
            memberModel.commit(view);
        } catch (...) {
            recoverRenderFailure(std::current_exception());
        }
    }

    // Game thread. The next render sends a full snapshot again with a newer revision, and
    // until then the view is hidden when it still answers, so no old list stays on screen.
    void MiniHud::recoverRenderFailure(std::exception_ptr argError) noexcept {
        memberModel.reset();
        memberRenderOwed = true;
        try {
            if (!memberPrisma->IsHidden(memberView)) {
                memberPrisma->Hide(memberView);
            }
        } catch (...) {
            // The owed render retries the snapshot and the visibility together.
        }
        memberLog.writeFailure("minihud_render_failed", {}, {}, argError);
    }

    // Any thread. At most one render task is queued at a time; a render that cannot be
    // queued is owed, which stays one flag however many requests fail.
    void MiniHud::requestRender() noexcept {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberRenderOwed = true;
            SkseTasks::reportEnqueueFailure("minihud_render");
            return;
        }
        if (memberRenderQueued.exchange(true)) {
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
            SkseTasks::reportEnqueueFailure("minihud_render");
        }
    }

    // Game thread: the switch only changes this process. Switching on captures once;
    // switching off drops the snapshot, so turning it on again never shows an old list.
    void MiniHud::setEnabled(bool argEnabled) {
        if (!isAvailable()) {
            return;
        }
        memberEnabled = argEnabled;
        memberLog.write("minihud_switched", std::string("enabled=") + (argEnabled ? "1" : "0"));
        if (argEnabled) {
            capture();
        } else {
            memberSnapshot = MiniHudSnapshot{};
        }
        render();
    }

    // Game thread: an explicit refresh while the MiniHUD is on; otherwise nothing is read.
    void MiniHud::refresh() {
        if (!isAvailable() || !memberEnabled) {
            return;
        }
        capture();
        render();
    }

    // Any thread: the task reads the new context on the game thread and clears a stale snapshot.
    void MiniHud::onContextChanged() {
        requestRender();
    }

    // Game thread. The blocking menu is recorded before any render, because the engine may
    // not report an opening menu as open yet and a render queued earlier may run next. An
    // opening blocking menu also drops the snapshot (a default snapshot is built and moved
    // in, which cannot throw), so closing the menu shows "cleared" rather than an old list.
    void MiniHud::onMenu(std::string_view argMenu, bool argOpening) noexcept {
        const auto index = GameState::blockingMenuIndex(argMenu);
        const bool blocking = index < GameState::BLOCKING_MENU_COUNT;
        if (blocking) {
            memberBlockingMenus.update(index, argOpening);
        }
        if (blocking && argOpening) {
            memberSnapshot = MiniHudSnapshot{};
            render();
        } else {
            requestRender();
        }
    }

    // Game thread: the page of this view finished loading. The first snapshot is always sent.
    void MiniHud::domReady(std::uint64_t argView) {
        if (argView != memberView || memberDomReady) {
            return;
        }
        memberDomReady = true;
        memberModel.reset();
        memberLog.write("minihud_view_ready");
        render();
    }

    // Prisma thread: queues domReady(). If that fails, the view is kept for the recovery step.
    void MiniHud::onDomReady(std::uint64_t argView) {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            memberDomReadyDeferred = argView;
            SkseTasks::reportEnqueueFailure("minihud_dom_ready");
            return;
        }
        try {
            tasks->AddTask([this, argView]() { domReady(argView); });
        } catch (...) {
            memberDomReadyDeferred = argView;
            SkseTasks::reportEnqueueFailure("minihud_dom_ready");
        }
    }

    // Game thread, at DataLoaded. No listener is registered: the page sends nothing.
    void MiniHud::init() {
        memberPrisma = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
        if (!memberPrisma) {
            memberLog.write("minihud_disabled", "reason=prisma_missing");
            return;
        }
        memberView = memberPrisma->CreateView(MINIHUD_VIEW_PATH, domReadyCallback);
        if (!memberView || !memberPrisma->IsValid(memberView)) {
            memberView = 0;
            memberLog.write("minihud_disabled", "reason=view_create_failed");
            return;
        }
        memberPrisma->Hide(memberView);
        memberLog.write("minihud_view_created");
    }

    // Game thread: the DOM-ready keeps its own check and marks only the current view.
    void MiniHud::applyDeferredDomReady() {
        if (const auto view = memberDomReadyDeferred.exchange(0); view != 0) {
            domReady(view);
        }
    }

    // Game thread: the render reads the current state; a failing one is owed again.
    void MiniHud::applyDeferredRender() noexcept {
        if (memberRenderOwed.exchange(false)) {
            render();
        }
    }
}
