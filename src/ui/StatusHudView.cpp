// CHIM status displays. See StatusHudView.h. Built like the other views: the PrismaUI SDK header
// needs <Windows.h> with the Unicode API, so it is only included here.

#include "ui/StatusHudView.h"

#include "audio/AudioManager.h"
#include "core/AgentRegistry.h"
#include "core/Text.h"
#include "features/references/ReferenceResolver.h"
#include "net/ServerSocket.h"
#include "ui/MasterMenuView.h"
#include "ui/ViewSupport.h"

#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>

#include "ui/PrismaUI_API.h"

#include <nlohmann/json.hpp>

#include <initializer_list>
#include <string_view>

namespace chim {
    namespace {
        // The SDK stays confined to this file; the header stores only its opaque pointer.
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }

        // The actor under the crosshair, read from the settled pick; never the player.
        RE::TESObjectREFRPtr crosshairActor() {
            const auto* pick = RE::CrosshairPickData::GetSingleton();
            auto ref = pick ? pick->target.get() : RE::TESObjectREFRPtr();
            if (!ref || ref.get() == RE::PlayerCharacter::GetSingleton() || !ref->As<RE::Actor>()) {
                return {};
            }
            return ref;
        }

        // Where argRef stands with the server in the load of argSession: "active" (AI-driven),
        // "inactive" (registered, not AI-driven), "pending" (sent, no answer yet) or "none". A record
        // of another load, or of the actor that used a runtime FormID before, counts as "none".
        const char* registrationOf(RE::TESObjectREFR& argRef, const LoadSession& argSession) {
            const auto agent = AgentRegistry::get().find(ReferenceResolver::toRid(argRef.GetFormID()));
            if (!agent || agent->sessionId != argSession.sessionId ||
                (ReferenceResolver::isRuntimeForm(argRef.GetFormID()) && agent->name != Text::from(argRef.GetDisplayFullName()))) {
                return "none";
            }
            if (agent->state == Agent::State::MANAGED) {
                return agent->active ? "active" : "inactive";
            }
            return agent->state == Agent::State::SENT ? "pending" : "none";
        }
    }

    void StatusHudView::init() {
        // Without PrismaUI neither display exists, and the master menu that offers them does not either.
        prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
        if (!prisma) {
            spdlog::warn("status_hud_disabled reason=prisma_missing");
            return;
        }
        createPanel(overlay, OVERLAY_PATH, [](PrismaView) { onPageLoaded(overlay); });
        createPanel(status, STATUS_PATH, [](PrismaView) { onPageLoaded(status); });
    }

    void StatusHudView::createPanel(Panel& argPanel, const char* argPath, void (*argOnPageLoaded)(std::uint64_t argView)) {
        // No listener is registered: the pages send nothing. The view sits below the CHIM windows, so
        // the master menu that hides it again is always on top.
        argPanel.view = api(prisma)->CreateView(argPath, argOnPageLoaded);
        if (!argPanel.view || !api(prisma)->IsValid(argPanel.view)) {
            spdlog::error("status_hud_disabled panel={} reason=view_create_failed path={}", argPanel.name, argPath);
            argPanel.view = 0;
            return;
        }
        api(prisma)->SetOrder(argPanel.view, -1);
        api(prisma)->Hide(argPanel.view);
        spdlog::info("status_hud_view_created panel={} path={}", argPanel.name, argPath);
    }

    void StatusHudView::onPageLoaded(Panel& argPanel) {
        // The panels are static, so the reference outlives the queued task.
        const auto generation = argPanel.latestPage.fetch_add(1) + 1;
        ViewSupport::onGameThread([&argPanel, generation]() { onDomReady(argPanel, generation); });
    }

    void StatusHudView::onDomReady(Panel& argPanel, std::uint64_t argGeneration) {
        // Only the newest reported load is taken in. A display left on a reloaded page is hidden, not
        // shown again by itself: the new page starts empty and the player turns it on from the menu.
        if (!argPanel.view || argGeneration <= argPanel.page || argGeneration != argPanel.latestPage.load()) {
            return;
        }
        hide(argPanel);
        argPanel.page = argGeneration;
        argPanel.compatible = false;
        // The answer names the panel and the load, because the callback cannot carry either.
        const auto script = "'" + std::string(argPanel.name) + "/' + String(window." + argPanel.versionGlobal + ") + '/" +
            std::to_string(argGeneration) + "'";
        api(prisma)->Invoke(argPanel.view, script.c_str(), [](const char* argResult) {
            ViewSupport::onGameThread([result = Text::from(argResult)]() { onPageChecked(result); });
        });
    }

    void StatusHudView::onPageChecked(const std::string& argAnswer) {
        // The result may come back as plain text or as a JSON string. An answer of a replaced page or
        // of another version matches nothing, and that panel stays unusable.
        std::string_view answer = argAnswer;
        if (answer.size() >= 2 && answer.front() == '"' && answer.back() == '"') {
            answer = answer.substr(1, answer.size() - 2);
        }
        for (auto* panel : {&overlay, &status}) {
            const auto prefix = std::string(panel->name) + "/";
            if (!answer.starts_with(prefix)) {
                continue;
            }
            const auto expected = prefix + PAGE_VERSION + "/" + std::to_string(panel->page);
            if (panel->page == panel->latestPage.load() && answer == expected) {
                panel->compatible = true;
            } else if (panel->page == panel->latestPage.load()) {
                spdlog::error("status_hud_disabled panel={} reason=page_version_mismatch expected={} found={}", panel->name, expected, argAnswer);
            }
        }
    }

    void StatusHudView::toggleOverlayFromMenu() {
        // The card and the mini HUD are independent; see toggle().
        toggle(overlay);
    }

    void StatusHudView::toggleStatusFromMenu() {
        // The card and the mini HUD are independent; see toggle().
        toggle(status);
    }

    void StatusHudView::toggle(Panel& argPanel) {
        // The menu's own focus is the proof that the player asked. Nothing is focused in its place:
        // the display is passive, and the game simply goes on.
        if (!MasterMenuView::releaseFocus()) {
            return;
        }
        if (argPanel.shown) {
            hide(argPanel);
            nextPoll = {};
            return;
        }
        const auto load = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!prisma || !argPanel.view || !argPanel.compatible || argPanel.page != argPanel.latestPage.load() || !load ||
            ViewSupport::isGameMenuBlocking()) {
            RE::DebugNotification((std::string(argPanel.title) + " is unavailable.").c_str(), nullptr, false);
            return;
        }
        // A display still on from an earlier load is closed before this load's session is taken.
        if (session != *load) {
            closeAll();
            session = *load;
        }
        // It starts masked, so the first refresh fills the page before the view is shown.
        ++argPanel.opening;
        argPanel.shown = true;
        argPanel.masked = true;
        argPanel.lastSent.clear();
        refresh();
        nextPoll = {};
    }

    void StatusHudView::closeAll() {
        // Also the load and revert path, so it never assumes a display is shown.
        hide(overlay);
        hide(status);
        session = {};
    }

    void StatusHudView::poll(RE::PlayerCharacter&) {
        // The player update is the only clock: no timer, thread or event listener is added. The
        // argument is the caller's proof that this is the player update on the game thread.
        if (!overlay.shown && !status.shown) {
            return;
        }
        const auto now = Clock::now();
        if (now < nextPoll) {
            return;
        }
        nextPoll = now + POLL_INTERVAL;
        if (!LoadEpoch::matches(session)) {
            closeAll();
            return;
        }
        refresh();
    }

    void StatusHudView::onGameMenuChanged() {
        // The menu listener may run on a UI thread, so nothing is read here; the game thread decides.
        ViewSupport::onGameThread([]() {
            if ((overlay.shown || status.shown) && LoadEpoch::matches(session)) {
                refresh();
            }
        });
    }

    void StatusHudView::refresh() {
        // One short read per call: the crosshair pick, one registry lookup by rid, the socket's client
        // id and the audio player's line id. Nothing is scanned, and nothing is read while masked.
        auto* ui = RE::UI::GetSingleton();
        const bool masked = ViewSupport::isGameMenuBlocking() || (ui && ui->GameIsPaused());
        nlohmann::json facts;
        if (!masked) {
            facts = {{"connected", !ServerSocket::get().clientId().empty()}, {"speaking", AudioManager::get().playingId() != 0},
                {"target", nullptr}};
            if (const auto ref = crosshairActor()) {
                facts["target"] = {{"name", Text::limit(Text::from(ref->GetDisplayFullName()), MAX_NAME_BYTES)},
                    {"registration", registrationOf(*ref, session)}};
            }
        }
        for (auto* panel : {&overlay, &status}) {
            if (!panel->shown) {
                continue;
            }
            if (masked) {
                if (!panel->masked) {
                    push(*panel, {});
                    api(prisma)->Hide(panel->view);
                    panel->masked = true;
                }
                continue;
            }
            // The mini HUD moves aside while the card uses the same corner. A game name that is not
            // valid UTF-8 is sent with replacement characters instead of failing the whole state.
            facts["besideOverlay"] = panel == &status && overlay.shown;
            push(*panel, facts.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
            if (panel->masked) {
                api(prisma)->Show(panel->view);
                panel->masked = false;
            }
        }
    }

    void StatusHudView::push(Panel& argPanel, const std::string& argFacts) {
        // Only a change is sent. A page that is not the checked, newest load gets nothing; its
        // replacement starts empty anyway.
        if (!argPanel.view || !argPanel.compatible || argPanel.page != argPanel.latestPage.load() ||
            (argFacts == argPanel.lastSent && !argFacts.empty())) {
            return;
        }
        argPanel.lastSent = argFacts;
        const auto state = "{\"opening\":\"" + std::to_string(argPanel.opening) + "\",\"status\":\"" + (argFacts.empty() ? "hidden" : "shown") +
            "\",\"facts\":" + (argFacts.empty() ? "null" : argFacts) + "}";
        api(prisma)->InteropCall(argPanel.view, argPanel.setStateFunction, state.c_str());
    }

    void StatusHudView::hide(Panel& argPanel) {
        // The page is cleared before the opening number moves on, so a state still on its way from the
        // closed showing is an earlier opening and is ignored.
        if (argPanel.shown) {
            push(argPanel, {});
        }
        if (prisma && argPanel.view) {
            api(prisma)->Hide(argPanel.view);
        }
        ++argPanel.opening;
        argPanel.shown = false;
        argPanel.masked = false;
        argPanel.lastSent.clear();
    }
}
