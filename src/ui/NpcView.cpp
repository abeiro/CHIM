// Shows read-only NPC information without taking focus or changing gameplay input.
#include "ui/NpcView.h"
#include "core/AgentRegistry.h"
#include "core/Text.h"
#include "features/references/ReferenceResolver.h"
#include "net/ApiClient.h"
#include "ui/MasterMenuView.h"
#include "ui/ViewSupport.h"
#include "skyrim/Crosshair.h"
#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>
#include "ui/PrismaUI_API.h"

namespace chim {
    namespace {
        // The Prisma SDK stays local to this view.
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }

        // Read the settled pick rather than retaining a pointer from an event.
        RE::ObjectRefHandle crosshairActor() {
            const auto* pick = RE::CrosshairPickData::GetSingleton();
            if (!pick) {
                return {};
            }
            const auto ref = Crosshair::target(pick);
            if (!ref || ref.get() == RE::PlayerCharacter::GetSingleton() || !ref->As<RE::Actor>()) {
                return {};
            }
            return Crosshair::targetHandle(pick);
        }

        // Accept only a registration already acknowledged for this load.
        std::int64_t registeredId(RE::TESObjectREFR* argRef, const LoadSession& argSession) {
            const auto agent = AgentRegistry::get().find(ReferenceResolver::toRid(argRef->GetFormID()));
            if (!agent || agent->state != Agent::State::MANAGED || !agent->active ||
                agent->sessionId != argSession.sessionId ||
                (ReferenceResolver::isRuntimeForm(argRef->GetFormID()) && agent->name != Text::from(argRef->GetDisplayFullName()))) {
                return 0;
            }
            return agent->characterId;
        }

        // The game retains this sink. It only schedules updates while the view is open.
        class CrosshairSink final : public RE::BSTEventSink<SKSE::CrosshairRefEvent> {
        public:
            explicit CrosshairSink(void (*argChanged)()) : changed(argChanged) {}

            // The callback coalesces target reads on the game thread.
            RE::BSEventNotifyControl ProcessEvent(const SKSE::CrosshairRefEvent*,
                RE::BSTEventSource<SKSE::CrosshairRefEvent>*) override {
                changed();
                return RE::BSEventNotifyControl::kContinue;
            }

        private:
            void (*changed)();
        };
    }

    void NpcView::init() {
        // Page reloads invalidate every in-flight response before the game thread runs again.
        prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
        auto* source = SKSE::GetCrosshairRefEventSource();
        if (!prisma || !source) {
            return;
        }
        view = api(prisma)->CreateView("CHIM4/aiview.html", [](PrismaView) {
            const auto generation = latestPage.fetch_add(1) + 1;
            ViewSupport::onGameThread([generation]() {
                if (generation != latestPage.load() || !view) {
                    return;
                }
                close();
                page = generation;
                compatible = false;
                const auto script = "String(window.chim4NpcViewVersion) + '/" + std::to_string(page) + "'";
                api(prisma)->Invoke(view, script.c_str(), [](const char* argResult) {
                    ViewSupport::onGameThread([result = Text::from(argResult)]() {
                        const auto expected = "2/" + std::to_string(page);
                        if (page == latestPage.load() && (result == expected || result == "\"" + expected + "\"")) {
                            compatible = true;
                            // A reloaded page starts unfolded; give it the fold the player chose.
                            sendLayout();
                        }
                    });
                });
            });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            view = 0;
            return;
        }
        // Keep the passive overlay below the menu that can close it.
        api(prisma)->SetOrder(view, -1);
        api(prisma)->Hide(view);
        static CrosshairSink sink([]() {
            if (listening.load() && !targetUpdateQueued.exchange(true)) {
                ViewSupport::onGameThread([]() {
                    targetUpdateQueued.store(false);
                    updateTarget();
                });
            }
        });
        source->AddEventSink(&sink);
    }

    void NpcView::toggleFromMenu() {
        // After release, gameplay can update its crosshair without a focused overlay.
        if (!MasterMenuView::releaseFocus()) {
            return;
        }
        if (isOpen) {
            close();
            return;
        }
        const auto load = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!view || !compatible || page != latestPage.load() || !load || ViewSupport::isGameMenuBlocking()) {
            RE::DebugNotification("Terminator View is unavailable.", nullptr, false);
            return;
        }
        session = *load;
        ++opening;
        ++request;
        isOpen = true;
        listening.store(true);
        observed = {};
        observedCharacter = 0;
        sendState("none");
        api(prisma)->Show(view);
        updateTarget();
    }

    void NpcView::updateTarget() {
        // A target change clears the previous details even when the next actor cannot be read.
        if (!isOpen || page != latestPage.load() || !LoadEpoch::matches(session)) {
            return;
        }
        const auto handle = crosshairActor();
        const auto ref = handle.get();
        const auto character = ref ? registeredId(ref.get(), session) : 0;
        if (handle == observed && character == observedCharacter) {
            return;
        }
        observed = handle;
        observedCharacter = character;
        const auto serial = ++request;
        if (!ref) {
            sendState("none");
            return;
        }
        const auto name = Text::limit(Text::from(ref->GetDisplayFullName()), 128);
        if (character <= 0) {
            sendState("unavailable", {{"name", name}});
            return;
        }
        sendState("loading", {{"name", name}});
        const auto origin = session;
        const auto originPage = page;
        const auto originOpening = opening;
        const auto rid = ReferenceResolver::toRid(ref->GetFormID());
        const auto body = nlohmann::json{{"type", "npc.view.read"}, {"playthrough_id", origin.playthroughId},
            {"session_id", origin.sessionId}, {"rid", rid}, {"character_id", character}};
        const bool queued = ApiClient::get().post("/api/v1/npc/view", body,
            [origin, originPage, originOpening, serial, handle, name, rid, character](const ApiResponse& argResponse) {
                // Check the live pick again in case its event is queued behind this response.
                ViewSupport::onGameThread([response = argResponse, origin, originPage, originOpening, serial, handle, name, rid, character]() {
                    if (!isOpen || opening != originOpening || request.load() != serial ||
                        latestPage.load() != originPage || !LoadEpoch::matches(origin)) {
                        return;
                    }
                    const auto current = crosshairActor();
                    const auto target = current.get();
                    if (current != handle || !target || registeredId(target.get(), origin) != character) {
                        updateTarget();
                        return;
                    }
                    const auto& result = response.body;
                    if (response.status != 200 || !result.is_object() ||
                        result.value("type", nlohmann::json()) != "npc.view.result" ||
                        result.value("playthrough_id", nlohmann::json()) != origin.playthroughId ||
                        result.value("session_id", nlohmann::json()) != origin.sessionId ||
                        result.value("rid", nlohmann::json()) != rid ||
                        result.value("character_id", nlohmann::json()) != character ||
                        !result.contains("data") || !result["data"].is_object()) {
                        sendState("unavailable", {{"name", name}});
                        return;
                    }
                    // Keep unexpected sections, nested objects and oversized strings out of the view.
                    const auto& data = result["data"];
                    nlohmann::json display = {{"name", name}};
                    for (const auto* section : {"identity", "profile", "models", "settings", "bio"}) {
                        if (!data.contains(section) || !data[section].is_object() || data[section].size() > 10) {
                            sendState("unavailable", {{"name", name}});
                            return;
                        }
                        display[section] = nlohmann::json::object();
                        for (const auto& [label, value] : data[section].items()) {
                            if (!value.is_string() || label.size() > 40) {
                                sendState("unavailable", {{"name", name}});
                                return;
                            }
                            display[section][label] = Text::limit(value.get<std::string>(), 4800);
                        }
                    }
                    sendState("ready", display);
                });
            }, origin.localEpoch, [serial, originPage]() {
                return request.load() == serial && latestPage.load() == originPage;
            });
        if (!queued) {
            sendState("unavailable", {{"name", name}});
        }
    }

    void NpcView::sendState(const char* argStatus, const nlohmann::json& argData) {
        // Use decimal strings to keep ordering exact in the page.
        if (view && compatible && page == latestPage.load()) {
            const auto payload = nlohmann::json{{"opening", std::to_string(opening)},
                {"request", std::to_string(request.load())}, {"status", argStatus}, {"data", argData}}.dump();
            api(prisma)->InteropCall(view, "chim4NpcViewSetState", payload.c_str());
        }
    }

    void NpcView::setProfileShown(bool argShown) {
        // Only the page's layout changes: no read is repeated and no input is taken.
        profileShown = argShown;
        sendLayout();
    }

    void NpcView::sendLayout() {
        // Sent whether or not the view is open, so the next opening already shows the chosen fold.
        if (view && compatible && page == latestPage.load()) {
            const auto payload = nlohmann::json{{"profile", profileShown}}.dump();
            api(prisma)->InteropCall(view, "chim4NpcViewSetLayout", payload.c_str());
        }
    }

    void NpcView::close() {
        // Retire the request before hiding so queued work cannot restore the target.
        listening.store(false);
        ++request;
        if (isOpen) {
            sendState("closed");
        }
        if (view) {
            api(prisma)->Hide(view);
        }
        isOpen = false;
        session = {};
        observed = {};
        observedCharacter = 0;
    }
}
