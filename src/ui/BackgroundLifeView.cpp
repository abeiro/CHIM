// Native Background Life page: lifecycle, the server reads and writes, and the live positions read in
// the game. HTTP callbacks keep their load, opening and request, so an answer cannot fill another
// save, a later refresh or a reopened page. Engine reads happen only on the game thread.
#include "ui/BackgroundLifeView.h"
#include "core/Text.h"
#include "features/bgl/BglRoster.h"
#include "features/references/ReferenceResolver.h"
#include "net/ApiClient.h"
#include "ui/BrowserView.h"
#include "ui/ChatView.h"
#include "ui/ConfigManagerView.h"
#include "ui/ConfirmationView.h"
#include "ui/HistoryView.h"
#include "ui/InteractView.h"
#include "ui/MasterMenuView.h"
#include "ui/SettingsView.h"
#include "ui/UtilitiesView.h"
#include "ui/ViewSupport.h"
#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>
#include "ui/PrismaUI_API.h"
#include <nlohmann/json.hpp>
#include <cmath>
#include <system_error>
#include <thread>
#include <utility>

namespace chim {
    namespace {
        // Keep the SDK type out of the public header.
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }

        // Skyrim's own worldspace. The page's parchment map is drawn in its coordinates.
        constexpr RE::FormID TAMRIEL = 0x3C;
        // Longest text values sent to the page.
        constexpr std::size_t MAX_NAME = 128;
        constexpr std::size_t MAX_TEXT = 160;
        constexpr std::size_t MAX_WORD = 32;

        // Where an NPC is on a map, as the page draws it.
        struct Placement {
            // "skyrim": x and y are Tamriel coordinates; "other": another worldspace; "none": unknown.
            std::string map = "none";
            std::string worldspace;
            double      x = 0.0;
            double      y = 0.0;
            bool        interior = false;
            std::string cell;
            // "live" (the actor itself), "door" (the door out of its interior), "location" (its
            // location's map marker), "server" (the server's newest sample) or "none".
            std::string source = "none";
        };

        // True for Tamriel and for the worldspaces inside it (the walled cities), which share its coordinates.
        bool onSkyrimMap(const RE::TESWorldSpace* argWorld) {
            for (int depth = 0; argWorld && depth < 8; ++depth, argWorld = argWorld->parentWorld) {
                if (argWorld->GetFormID() == TAMRIEL) {
                    return true;
                }
            }
            return false;
        }

        // A worldspace's name for the page: its display name, else its editor ID.
        std::string worldName(const RE::TESWorldSpace& argWorld) {
            auto name = Text::from(argWorld.GetFullName());
            if (name.empty()) {
                name = Text::from(argWorld.GetFormEditorID());
            }
            return Text::limit(name, MAX_TEXT);
        }

        // Fills argOut with where an outdoor reference stands. False indoors, without a worldspace or
        // when the game gives a position that is not a number.
        bool exteriorPoint(const RE::TESObjectREFR& argRef, Placement& argOut, const char* argSource) {
            const auto* cell = argRef.GetParentCell();
            if (!cell) {
                cell = argRef.GetSaveParentCell();
            }
            const auto* world = cell && !cell->IsInteriorCell() ? argRef.GetWorldspace() : nullptr;
            const auto  position = argRef.GetPosition();
            if (!world || !std::isfinite(position.x) || !std::isfinite(position.y)) {
                return false;
            }
            argOut.map = onSkyrimMap(world) ? "skyrim" : "other";
            argOut.worldspace = worldName(*world);
            argOut.x = position.x;
            argOut.y = position.y;
            argOut.source = argSource;
            return true;
        }

        // The outside end of a door in argCell that leads out of it, if any of its doors does.
        bool exteriorDoor(const RE::TESObjectCELL& argCell, Placement& argOut) {
            bool found = false;
            argCell.ForEachReference([&](RE::TESObjectREFR* argRef) {
                auto* teleport = argRef ? argRef->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
                const auto linked = teleport && teleport->teleportData ? teleport->teleportData->linkedDoor.get() : RE::NiPointer<RE::TESObjectREFR>();
                if (linked && exteriorPoint(*linked, argOut, "door")) {
                    found = true;
                    return RE::BSContainer::ForEachResult::kStop;
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
            return found;
        }

        // The map marker of argLocation or of the nearest location above it that has one.
        bool locationMarker(const RE::BGSLocation* argLocation, Placement& argOut) {
            for (int depth = 0; argLocation && depth < 6; ++depth, argLocation = argLocation->parentLoc) {
                const auto marker = argLocation->worldLocMarker.get();
                if (marker && exteriorPoint(*marker, argOut, "location")) {
                    return true;
                }
            }
            return false;
        }

        // Where argActor is now. Indoors it is drawn at the door out of its building, else at its
        // location's map marker; an unloaded persistent actor keeps the cell and position the save holds.
        Placement livePlacement(RE::Actor& argActor) {
            Placement placement;
            const auto* cell = argActor.GetParentCell();
            if (!cell) {
                cell = argActor.GetSaveParentCell();
            }
            if (!cell) {
                return placement;
            }
            if (!cell->IsInteriorCell()) {
                exteriorPoint(argActor, placement, "live");
                return placement;
            }
            const auto cellName = Text::limit(Text::from(cell->GetFullName()), MAX_TEXT);
            const auto* location = argActor.GetCurrentLocation();
            if (!location) {
                location = cell->GetLocation();
            }
            if (!exteriorDoor(*cell, placement)) {
                locationMarker(location, placement);
            }
            placement.interior = true;
            placement.cell = cellName;
            return placement;
        }

        // The actor of one server reference {"plugin", "refid"}: plugin + local FormID, or the full
        // runtime FormID when the plugin is empty. Game thread.
        RE::Actor* findActor(const nlohmann::json& argReference) {
            if (!argReference.is_object() || !argReference.contains("plugin") || !argReference["plugin"].is_string() ||
                !argReference.contains("refid") || !argReference["refid"].is_string()) {
                return nullptr;
            }
            const auto plugin = argReference["plugin"].get<std::string>();
            const auto formId = ReferenceResolver::parseRid(argReference["refid"].get<std::string>());
            if (!formId) {
                return nullptr;
            }
            return plugin.empty() ? ReferenceResolver::findActor(*formId) : ReferenceResolver::findActor(plugin, *formId);
        }

        // A string field of argObject, limited, or null when it is missing or not a string.
        nlohmann::json textOrNull(const nlohmann::json& argObject, const char* argKey, std::size_t argLimit) {
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() ? nlohmann::json(Text::limit(found->get<std::string>(), argLimit)) : nlohmann::json();
        }

        // One word field of argObject from argAllowed, or "" when it is anything else.
        std::string wordOf(const nlohmann::json& argObject, const char* argKey, std::initializer_list<const char*> argAllowed) {
            const auto found = argObject.find(argKey);
            if (found == argObject.end() || !found->is_string()) {
                return {};
            }
            const auto value = found->get<std::string>();
            for (const auto* allowed : argAllowed) {
                if (value == allowed) {
                    return value;
                }
            }
            return {};
        }

        bool flagOf(const nlohmann::json& argObject, const char* argKey) {
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_boolean() && found->get<bool>();
        }

        // A CHIM window that opened while an open was waiting keeps the keyboard and the screen.
        bool isOtherWindowOpen() {
            return ChatView::isVisible() || UtilitiesView::isVisible() || MasterMenuView::isVisible() || HistoryView::isVisible() ||
                SettingsView::isVisible() || ConfirmationView::isVisible() || InteractView::isVisible() || ConfigManagerView::isVisible() ||
                BrowserView::isVisible();
        }

        // The actor under the crosshair, read from the settled pick; never the player.
        RE::Actor* crosshairActor() {
            const auto* pick = RE::CrosshairPickData::GetSingleton();
            const auto ref = pick ? pick->target.get() : RE::NiPointer<RE::TESObjectREFR>();
            auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            return actor && actor != RE::PlayerCharacter::GetSingleton() ? actor : nullptr;
        }

        // What a refused rules write means to the player. The server's tokens are a fixed list.
        std::string rulesMessage(const std::string& argError) {
            if (argError == "inactive_playthrough" || argError == "inactive_session") {
                return "The server follows another game. Load the save again and retry.";
            }
            if (argError == "unknown_actor") {
                return "The server doesn't know this NPC yet. Talk to them once, then try again.";
            }
            if (argError == "ambiguous_actor") {
                return "The server can't tell this NPC apart from another one.";
            }
            if (argError == "conflict") {
                return "Their settings changed meanwhile. Refresh and try again.";
            }
            return "The server refused the change.";
        }
    }

    void BackgroundLifeView::init() {
        // No commands are registered when Prisma is unavailable.
        prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
        if (!prisma) {
            return;
        }
        view = api(prisma)->CreateView("CHIM4/background_life.html", [](PrismaView) {
            const auto next = latestGeneration.fetch_add(1) + 1;
            ViewSupport::onGameThread([next]() { onDomReady(next); });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            view = 0;
            return;
        }
        api(prisma)->Hide(view);
        api(prisma)->RegisterJSListener(view, "chim4BglCommand", [](const char* argJson) {
            const auto page = latestGeneration.load();
            const auto epoch = LoadEpoch::ready();
            auto json = Text::from(argJson);
            if (json.size() <= 256) {
                ViewSupport::onGameThread([json = std::move(json), page, epoch]() { onCommand(json, page, epoch); });
            }
        });
    }

    void BackgroundLifeView::onDomReady(std::uint64_t argGeneration) {
        // A newer DOM closes the old opening and must answer its own page version.
        if (argGeneration <= generation || argGeneration != latestGeneration.load()) {
            return;
        }
        close();
        generation = argGeneration;
        compatible = false;
        const auto check = "String(window.chim4BglVersion) + '/" + std::to_string(generation) + "'";
        api(prisma)->Invoke(view, check.c_str(), [](const char* argResult) {
            ViewSupport::onGameThread([result = Text::from(argResult)]() {
                const auto expected = std::string(PAGE_VERSION) + "/" + std::to_string(generation);
                if (generation == latestGeneration.load() && (result == expected || result == "\"" + expected + "\"")) {
                    compatible = true;
                }
            });
        });
    }

    void BackgroundLifeView::openFromMenu() {
        // A failed handoff stays closed; it never restores the menu or steals another owner's focus.
        if (!MasterMenuView::releaseFocus()) {
            return;
        }
        requestOpen();
    }

    void BackgroundLifeView::openAfterHandoff() {
        // The caller has already closed its own window and checked that it owned the keyboard.
        requestOpen();
    }

    void BackgroundLifeView::requestOpen() {
        // The window that asked was focused with a pause, which may only lift on a later frame. A short
        // wait off the game thread asks the game thread to look again; it touches no game object.
        const auto current = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!current) {
            RE::DebugNotification("Load a game before opening Background Life.", nullptr, false);
            return;
        }
        const auto ticket = pendingOpen.fetch_add(1) + 1;
        const auto deadline = std::chrono::steady_clock::now() + SETTLE_TIMEOUT;
        const auto origin = *current;
        try {
            std::thread([ticket, origin, deadline]() {
                while (pendingOpen.load() == ticket) {
                    std::this_thread::sleep_for(SETTLE_INTERVAL);
                    ViewSupport::onGameThread([ticket, origin, deadline]() { settleOpen(ticket, origin, deadline); });
                    if (std::chrono::steady_clock::now() >= deadline) {
                        break;
                    }
                }
            }).detach();
        } catch (const std::system_error&) {
            pendingOpen.fetch_add(1);
            spdlog::warn("bgl_page_open_failed reason=thread_start");
            RE::DebugNotification("Background Life is unavailable.", nullptr, false);
        }
    }

    void BackgroundLifeView::settleOpen(std::uint64_t argTicket, const LoadSession& argSession, std::chrono::steady_clock::time_point argDeadline) {
        // Every way out except waiting changes the ticket, so the checks still queued do nothing.
        if (pendingOpen.load() != argTicket) {
            return;
        }
        if (std::chrono::steady_clock::now() >= argDeadline) {
            pendingOpen.fetch_add(1);
            spdlog::warn("bgl_page_open_dropped reason=release_not_settled");
            RE::DebugNotification("Background Life is unavailable.", nullptr, false);
            return;
        }
        if (!LoadEpoch::matches(argSession)) {
            pendingOpen.fetch_add(1);
            return;
        }
        if (ViewSupport::isGameMenuBlocking() || isOtherWindowOpen()) {
            pendingOpen.fetch_add(1);
            RE::DebugNotification("Background Life is unavailable.", nullptr, false);
            return;
        }
        auto* ui = RE::UI::GetSingleton();
        if ((ui && ui->GameIsPaused()) || (prisma && api(prisma)->HasAnyActiveFocus())) {
            return;
        }
        pendingOpen.fetch_add(1);
        open();
    }

    void BackgroundLifeView::open() {
        auto* ui = RE::UI::GetSingleton();
        if (!prisma || !view || !compatible || generation != latestGeneration.load() || ViewSupport::isGameMenuBlocking() ||
            (ui && ui->GameIsPaused()) || api(prisma)->HasAnyActiveFocus()) {
            RE::DebugNotification("Background Life is unavailable.", nullptr, false);
            return;
        }
        const auto current = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!current) {
            RE::DebugNotification("Load a game before opening Background Life.", nullptr, false);
            return;
        }
        session = *current;
        // The target is taken now and kept for this opening: the game pauses while the page is shown.
        auto* target = crosshairActor();
        targetActor = target ? target->GetFormID() : 0;
        targetName = target ? Text::limit(Text::from(target->GetDisplayFullName()), MAX_NAME) : std::string();
        actorsById.clear();
        ++opening;
        isOpen = true;
        sendState("loading");
        api(prisma)->Show(view);
        if (!api(prisma)->Focus(view, true, false)) {
            close();
            return;
        }
        refresh();
    }

    void BackgroundLifeView::refresh(std::uint64_t argRequest) {
        // Each read retires the last one, including a refused enqueue.
        request = argRequest == 0 ? request + 1 : argRequest;
        sendState("loading");
        const auto origin = session;
        const auto originOpening = opening;
        const auto originRequest = request;
        const auto originPage = generation;
        const auto body = nlohmann::json{{"type", "bgl.game.roster"}, {"playthrough_id", origin.playthroughId}, {"session_id", origin.sessionId}};
        const bool queued = ApiClient::get().post(ROSTER_PATH, body,
            [origin, originOpening, originRequest, originPage](const ApiResponse& argResponse) {
                // No page calls or engine reads occur on the HTTP worker.
                const auto response = argResponse;
                ViewSupport::onGameThread([response, origin, originOpening, originRequest, originPage]() {
                    if (!isOpen || opening != originOpening || request != originRequest || generation != originPage ||
                        latestGeneration.load() != originPage || !LoadEpoch::matches(origin)) {
                        return;
                    }
                    const auto& data = response.body;
                    if (response.status == 409) {
                        sendState("stale");
                        return;
                    }
                    if (response.status == 404 || response.status == 405) {
                        // A server from before the roster read.
                        sendState("unsupported");
                        return;
                    }
                    if (response.status != 200 || !data.is_object() || data.value("type", nlohmann::json()) != "bgl.game.roster" ||
                        data.value("playthrough_id", nlohmann::json()) != origin.playthroughId ||
                        data.value("session_id", nlohmann::json()) != origin.sessionId || !data.contains("npcs") ||
                        !data["npcs"].is_array() || data["npcs"].size() > MAX_NPCS) {
                        sendState("error");
                        return;
                    }
                    actorsById.clear();
                    auto npcs = nlohmann::json::array();
                    bool targetEnrolled = false;
                    for (const auto& npc : data["npcs"]) {
                        const auto id = npc.is_object() ? npc.value("character_id", nlohmann::json()) : nlohmann::json();
                        const auto name = npc.is_object() ? npc.value("name", nlohmann::json()) : nlohmann::json();
                        if (!id.is_number_integer() || id.get<std::int64_t>() < 1 || !name.is_string()) {
                            sendState("error");
                            return;
                        }
                        const auto characterId = id.get<std::int64_t>();
                        // The first actor reference that is found in this game; its live position wins.
                        RE::Actor* actor = nullptr;
                        if (npc.contains("actors") && npc["actors"].is_array()) {
                            for (const auto& reference : npc["actors"]) {
                                actor = findActor(reference);
                                if (actor) {
                                    break;
                                }
                            }
                        }
                        Placement placement;
                        if (actor) {
                            actorsById[characterId] = actor->GetFormID();
                            targetEnrolled = targetEnrolled || actor->GetFormID() == targetActor;
                            placement = livePlacement(*actor);
                        }
                        // Without a live map position, the server's newest sample is drawn.
                        const auto map = npc.value("map", nlohmann::json());
                        if (placement.source == "none" && map.is_object() && map.contains("x") && map["x"].is_number() &&
                            map.contains("y") && map["y"].is_number()) {
                            placement.map = flagOf(map, "skyrim") ? "skyrim" : "other";
                            placement.x = map["x"].get<double>();
                            placement.y = map["y"].get<double>();
                            placement.interior = placement.interior || flagOf(map, "interior");
                            placement.source = "server";
                        }
                        nlohmann::json seen;
                        if (const auto raw = npc.value("seen", nlohmann::json()); raw.is_object()) {
                            seen = {{"date", textOrNull(raw, "date", MAX_WORD * 2)}, {"time", textOrNull(raw, "time", MAX_WORD)},
                                {"near", flagOf(raw, "near_player")}};
                        }
                        nlohmann::json lastRun;
                        if (const auto raw = npc.value("last_run", nlohmann::json()); raw.is_object()) {
                            lastRun = {{"date", textOrNull(raw, "date", MAX_WORD * 2)}, {"time", textOrNull(raw, "time", MAX_WORD)},
                                {"status", wordOf(raw, "status", {"done", "invalid"})}, {"trigger", wordOf(raw, "trigger", {"manual", "schedule", "auto"})}};
                        }
                        nlohmann::json drive;
                        if (const auto raw = npc.value("drive", nlohmann::json()); raw.is_object()) {
                            drive = {{"action", wordOf(raw, "action", {"travel", "stay"})}, {"place", textOrNull(raw, "place", MAX_TEXT)},
                                {"status", wordOf(raw, "status", {"proposed", "executed"})}, {"home", flagOf(raw, "home")},
                                {"intent", wordOf(raw, "intent", {"sleep", "eat", "work", "socialize", "relax"})}};
                        }
                        const auto finite = std::isfinite(placement.x) && std::isfinite(placement.y);
                        npcs.push_back({
                            {"id", std::to_string(characterId)},
                            {"name", Text::limit(name.get<std::string>(), MAX_NAME)},
                            {"schedule", wordOf(npc, "schedule", {"standard", "daily"})},
                            {"control", wordOf(npc, "control", {"observe", "drive"})},
                            {"relation", wordOf(npc, "relation", {"detached", "companion"})},
                            {"state", wordOf(npc, "state", {"travel", "stay", "own"})},
                            {"drive", drive},
                            {"place", textOrNull(npc, "place", MAX_TEXT)},
                            {"seen", seen},
                            {"lastRun", lastRun},
                            {"runPending", flagOf(npc, "run_pending")},
                            {"found", actor != nullptr},
                            {"pos", {{"map", finite ? placement.map : std::string("none")}, {"worldspace", placement.worldspace},
                                        {"x", finite ? placement.x : 0.0}, {"y", finite ? placement.y : 0.0},
                                        {"interior", placement.interior}, {"cell", placement.cell}, {"source", finite ? placement.source : std::string("none")}}},
                        });
                    }
                    const auto state = nlohmann::json{{"npcs", std::move(npcs)}, {"truncated", flagOf(data, "truncated")},
                        {"target", targetActor ? nlohmann::json{{"name", targetName}, {"enrolled", targetEnrolled}} : nlohmann::json()}};
                    sendState("ready", state.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
                });
            }, origin.localEpoch);
        if (!queued) {
            sendState("error");
        }
    }

    void BackgroundLifeView::writeEnabled(std::uint64_t argWrite, RE::FormID argActor, bool argEnabled) {
        // One rules write: the server checks the session and the actor and writes bgl.enabled. After a
        // change the game's roster copy is asked for again, so the package watcher follows it.
        write = argWrite;
        const auto origin = session;
        const auto originOpening = opening;
        const auto originPage = generation;
        const auto body = nlohmann::json{{"type", "bgl.npc.rules"}, {"playthrough_id", origin.playthroughId}, {"session_id", origin.sessionId},
            {"rid", ReferenceResolver::toRid(argActor)}, {"rules", {{"enabled", argEnabled}}}};
        const bool queued = ApiClient::get().post(RULES_PATH, body,
            [origin, originOpening, originPage, argWrite](const ApiResponse& argResponse) {
                const auto response = argResponse;
                ViewSupport::onGameThread([response, origin, originOpening, originPage, argWrite]() {
                    if (!isOpen || opening != originOpening || generation != originPage || latestGeneration.load() != originPage ||
                        write != argWrite || !LoadEpoch::matches(origin)) {
                        return;
                    }
                    const auto& data = response.body;
                    if (response.status == 200 && data.is_object() && data.value("type", nlohmann::json()) == "bgl.npc.rules" &&
                        data.value("playthrough_id", nlohmann::json()) == origin.playthroughId) {
                        sendWrite(argWrite, "done", "");
                        BglRoster::synchronize();
                        refresh();
                        return;
                    }
                    if (response.status == 409 && data.is_object() && data.contains("error") && data["error"].is_string()) {
                        sendWrite(argWrite, "refused", rulesMessage(data["error"].get<std::string>()));
                        return;
                    }
                    if (response.status == 400 || response.status == 404 || response.status == 405) {
                        sendWrite(argWrite, "refused", "The server refused the change.");
                        return;
                    }
                    sendWrite(argWrite, "unknown", "No clear answer from the server. Refresh to see whether it changed.");
                });
            }, origin.localEpoch);
        if (!queued) {
            sendWrite(argWrite, "not_sent", "Not sent: the server link is busy or down.");
        }
    }

    void BackgroundLifeView::onCommand(std::string argJson, std::uint64_t argGeneration, std::uint64_t argEpoch) {
        // Close stays available during a load; everything else needs the exact ready session and focus.
        const auto command = nlohmann::json::parse(argJson, nullptr, false);
        if (!isOpen || argGeneration != generation || argGeneration != latestGeneration.load() || !command.is_object() ||
            command.value("opening", nlohmann::json()) != std::to_string(opening)) {
            return;
        }
        const auto action = command.value("action", nlohmann::json());
        if (action == "close") {
            close();
            return;
        }
        const bool owned = argEpoch == session.localEpoch && LoadEpoch::matches(session) && api(prisma)->HasFocus(view) &&
            !ViewSupport::isGameMenuBlocking();
        if (action == "server" || action == "serverHistory") {
            if (owned) {
                openOnServer(action == "serverHistory");
            } else {
                close();
            }
            return;
        }
        if (!owned) {
            return;
        }
        const auto readToken = [&command](const char* argKey) {
            const auto found = command.find(argKey);
            return found != command.end() && found->is_string() ? LoadEpoch::parseToken(found->get<std::string>()) : 0;
        };
        if (action == "refresh") {
            const auto next = readToken("request");
            if (next > request) {
                refresh(next);
            }
        } else if (action == "enrol" || action == "remove") {
            const auto next = readToken("write");
            if (next <= write) {
                return;
            }
            RE::FormID actor = 0;
            if (action == "enrol") {
                actor = targetActor;
            } else {
                const auto id = command.value("id", nlohmann::json());
                const auto characterId = id.is_string() ? LoadEpoch::parseToken(id.get<std::string>()) : 0;
                const auto found = actorsById.find(static_cast<std::int64_t>(characterId));
                actor = found != actorsById.end() ? found->second : 0;
            }
            if (actor == 0) {
                write = next;
                sendWrite(next, "refused", "That NPC isn't in this game.");
                return;
            }
            writeEnabled(next, actor, action == "enrol");
        }
    }

    void BackgroundLifeView::openOnServer(bool argHistory) {
        // The page gives up the keyboard first; the browser waits for the pause to lift.
        close();
        BrowserView::openAfterHandoff(argHistory ? BrowserView::Page::BACKGROUND_LIFE_HISTORY : BrowserView::Page::BACKGROUND_LIFE);
    }

    void BackgroundLifeView::sendState(const std::string& argStatus, const std::string& argData) {
        // The public DTO and receipts are the only values sent to Prisma.
        if (prisma && view && compatible && generation == latestGeneration.load()) {
            const auto state = nlohmann::json{{"opening", std::to_string(opening)}, {"request", std::to_string(request)},
                {"status", argStatus}, {"data", nlohmann::json::parse(argData, nullptr, false)}}
                                   .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            api(prisma)->InteropCall(view, "chim4BglSetState", state.c_str());
        }
    }

    void BackgroundLifeView::sendWrite(std::uint64_t argWrite, const std::string& argOutcome, const std::string& argMessage) {
        if (prisma && view && compatible && generation == latestGeneration.load()) {
            const auto state = nlohmann::json{{"opening", std::to_string(opening)}, {"write", std::to_string(argWrite)},
                {"outcome", argOutcome}, {"message", argMessage}}
                                   .dump();
            api(prisma)->InteropCall(view, "chim4BglSetWrite", state.c_str());
        }
    }

    void BackgroundLifeView::close() {
        // Retire the page receipt before hiding, so delayed answers cannot fill its rows again.
        sendState("closed");
        ++opening;
        ++request;
        pendingOpen.fetch_add(1);
        if (prisma && view) {
            if (api(prisma)->HasFocus(view)) {
                api(prisma)->Unfocus(view);
            }
            api(prisma)->Hide(view);
        }
        isOpen = false;
        session = {};
        targetActor = 0;
        targetName.clear();
        actorsById.clear();
    }

    void BackgroundLifeView::onGameEnding() {
        // Called through the save invalidation callback on the game thread.
        close();
    }
}
