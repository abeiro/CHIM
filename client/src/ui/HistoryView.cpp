// Native History lifecycle and public server read. HTTP callbacks retain their original load and
// opening, so a response cannot populate another save, a later refresh or a reopened page.
#include "ui/HistoryView.h"
#include "core/Text.h"
#include "net/ApiClient.h"
#include "ui/MasterMenuView.h"
#include "ui/ViewSupport.h"
#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>
#include "ui/PrismaUI_API.h"
#include <nlohmann/json.hpp>
#include <utility>

namespace chim {
    namespace {
        // Keep the SDK type out of the public header.
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }
    }

    void HistoryView::init() {
        // No commands or key listener are registered when Prisma is unavailable.
        prisma = UiHost::request();
        if (!prisma) {
            return;
        }
        view = api(prisma)->CreateView("CHIM4/history.html", [](PrismaView) {
            const auto next = latestGeneration.fetch_add(1) + 1;
            ViewSupport::onGameThread([next]() { onDomReady(next); });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            view = 0;
            return;
        }
        api(prisma)->Hide(view);
        UiHost::onFocusLost(view, []() { close(); });
        api(prisma)->RegisterJSListener(view, "chim4HistoryCommand", [](const char* argJson) {
            const auto page = latestGeneration.load();
            const auto epoch = LoadEpoch::ready();
            auto json = Text::from(argJson);
            if (json.size() <= 256) {
                ViewSupport::onGameThread([json = std::move(json), page, epoch]() { onCommand(json, page, epoch); });
            }
        });
    }

    void HistoryView::onDomReady(std::uint64_t argGeneration) {
        // A newer DOM closes the old opening and requires its own page version answer.
        if (argGeneration <= generation || argGeneration != latestGeneration.load()) {
            return;
        }
        close();
        generation = argGeneration;
        compatible = false;
        const auto check = "String(window.chim4HistoryVersion) + '/" + std::to_string(generation) + "'";
        api(prisma)->Invoke(view, check.c_str(), [](const char* argResult) {
            ViewSupport::onGameThread([result = Text::from(argResult)]() {
                const auto expected = std::string(PAGE_VERSION) + "/" + std::to_string(generation);
                if (generation == latestGeneration.load() && (result == expected || result == "\"" + expected + "\"")) {
                    compatible = true;
                }
            });
        });
    }

    void HistoryView::openFromMenu() {
        // A failed handoff stays closed; it never restores the parent or steals another owner's focus.
        if (!MasterMenuView::releaseFocus()) {
            return;
        }
        auto* ui = RE::UI::GetSingleton();
        if (!prisma || !view || !compatible || generation != latestGeneration.load() ||
            ViewSupport::isGameMenuBlocking() || (ui && ui->GameIsPaused()) || api(prisma)->HasAnyActiveFocus()) {
            RE::DebugNotification("Conversation History is unavailable.", nullptr, false);
            return;
        }
        const auto current = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!current) {
            RE::DebugNotification("Load a game before opening History.", nullptr, false);
            return;
        }
        session = *current;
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

    void HistoryView::onLineAdded() {
        // Only an open window of the game being played reads again; a read already running takes the
        // line into account by reading once more when it answers.
        if (!isOpen || !LoadEpoch::matches(session)) {
            return;
        }
        if (reading) {
            readAgain = true;
            return;
        }
        refresh(0, true);
    }

    void HistoryView::refresh(std::uint64_t argRequest, bool argQuiet) {
        // A Refresh shows "loading", which the page answers by dimming the rows it shows (or showing
        // Loading when it has none); a live update sends nothing until the answer replaces them. Each
        // read, including a refused enqueue, retires the last one.
        request = argRequest == 0 ? request + 1 : argRequest;
        reading = true;
        if (!argQuiet) {
            sendState("loading");
        }
        const auto origin = session;
        const auto originOpening = opening;
        const auto originRequest = request;
        const auto originPage = generation;
        const auto body = nlohmann::json{{"type", "history.read"}, {"playthrough_id", origin.playthroughId}, {"session_id", origin.sessionId}};
        const bool queued = ApiClient::get().post("/api/v1/context/history", body,
            [origin, originOpening, originRequest, originPage](const ApiResponse& argResponse) {
                // No page calls or engine reads occur on the HTTP worker.
                const auto response = argResponse;
                ViewSupport::onGameThread([response, origin, originOpening, originRequest, originPage]() {
                    if (!isOpen || opening != originOpening || request != originRequest || generation != originPage ||
                        latestGeneration.load() != originPage || !LoadEpoch::matches(origin)) {
                        return;
                    }
                    // This is the newest read. Lines that came while it ran are read once more, after
                    // this answer is shown: the queued task runs once this one has returned.
                    reading = false;
                    if (std::exchange(readAgain, false)) {
                        ViewSupport::onGameThread([]() { onLineAdded(); });
                    }
                    const auto& data = response.body;
                    if (response.status != 200 || !data.is_object() || data.value("type", nlohmann::json()) != "history.result" ||
                        data.value("playthrough_id", nlohmann::json()) != origin.playthroughId ||
                        data.value("session_id", nlohmann::json()) != origin.sessionId ||
                        !data.contains("items") || !data["items"].is_array() || data["items"].size() > 100) {
                        sendState("error");
                        return;
                    }
                    auto items = nlohmann::json::array();
                    for (const auto& item : data["items"]) {
                        if (!item.is_object() || !item.contains("speaker") || !item["speaker"].is_string() ||
                            !item.contains("text") || !item["text"].is_string() ||
                            !item.contains("gamets") || !item["gamets"].is_string() ||
                            !item.contains("kind") || (item["kind"] != "player" && item["kind"] != "npc")) {
                            sendState("error");
                            return;
                        }
                        items.push_back({{"speaker", Text::limit(item["speaker"].get<std::string>(), 128)},
                            {"text", Text::limit(item["text"].get<std::string>(), 1000)},
                            {"gamets", Text::limit(item["gamets"].get<std::string>(), 20)}, {"kind", item["kind"]}});
                    }
                    sendState("ready", items.dump());
                });
            }, origin.localEpoch);
        if (!queued) {
            reading = false;
            sendState("error");
        }
    }

    void HistoryView::onCommand(std::string argJson, std::uint64_t argGeneration, std::uint64_t argEpoch) {
        // Close remains available during a load, while refresh requires the exact ready session.
        const auto command = nlohmann::json::parse(argJson, nullptr, false);
        if (!isOpen || argGeneration != generation || argGeneration != latestGeneration.load() || !command.is_object() ||
            command.value("opening", nlohmann::json()) != std::to_string(opening)) {
            return;
        }
        if (command.value("action", nlohmann::json()) == "close") {
            close();
        } else if (command.value("action", nlohmann::json()) == "refresh" && argEpoch == session.localEpoch &&
            LoadEpoch::matches(session) && api(prisma)->HasFocus(view) && !ViewSupport::isGameMenuBlocking()) {
            const auto serial = command.value("request", nlohmann::json());
            const auto next = serial.is_string() ? LoadEpoch::parseToken(serial.get<std::string>()) : 0;
            if (next > request) {
                refresh(next);
            }
        }
    }

    void HistoryView::sendState(const std::string& argStatus, const std::string& argItems) {
        // The public DTO and receipts are the only values sent to Prisma.
        if (prisma && view && compatible && generation == latestGeneration.load()) {
            const auto state = nlohmann::json{{"opening", std::to_string(opening)}, {"request", std::to_string(request)},
                {"status", argStatus}, {"items", nlohmann::json::parse(argItems)}}.dump();
            api(prisma)->InteropCall(view, "chim4HistorySetState", state.c_str());
        }
    }

    void HistoryView::close() {
        // Retire the page receipt before hiding so delayed ready states cannot repopulate its rows.
        sendState("closed");
        ++opening;
        ++request;
        if (prisma && view) {
            api(prisma)->Unfocus(view);
            api(prisma)->Hide(view);
        }
        isOpen = false;
        session = {};
        reading = false;
        readAgain = false;
    }

    void HistoryView::onGameEnding() {
        // Called through the existing save invalidation callback on the game thread.
        close();
    }
}
