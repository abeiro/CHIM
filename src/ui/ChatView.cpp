// Chat window. See ChatView.h. The PrismaUI SDK header needs <Windows.h> for GetModuleHandle, as
// in the previous CHIM plugin; it is only included here.

#include "ui/ChatView.h"

#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "features/dialogue/PushToTalk.h"
#include "features/narrator/NarratorDialogue.h"
#include "skyrim/ActorCondition.h"
#include "ui/ViewSupport.h"

// The SDK calls GetModuleHandle with a wide string, so this unit uses the Unicode Windows API.
#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>

#include "ui/PrismaUI_API.h"

#include <nlohmann/json.hpp>

namespace chim {
    namespace {
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }
    }

    void ChatView::init(std::uint32_t argToggleKey, SubmitHandler argOnSubmit, TargetHandler argDescribeTarget, CancelHandler argOnCancel, OpenHandler argOnOpen) {
        // The key sink is registered even without PrismaUI, so the key can say why nothing opens.
        toggleKey = argToggleKey;
        onSubmit = std::move(argOnSubmit);
        describeTarget = std::move(argDescribeTarget);
        onCancel = std::move(argOnCancel);
        onOpen = std::move(argOnOpen);
        if (toggleKey != 0) {
            ViewSupport::listenForKeys([](std::uint32_t argKey) {
                if (argKey == toggleKey) {
                    toggle();
                }
            });
        }

        prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
        if (!prisma) {
            spdlog::warn("chat_disabled reason=prisma_missing");
            return;
        }
        view = api(prisma)->CreateView(VIEW_PATH, [](PrismaView) {
            // Counted here, not on the game thread, so the old page is refused from this moment on.
            const auto generation = latestDomGeneration.fetch_add(1) + 1;
            ViewSupport::onGameThread([generation]() { onDomReady(generation); });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            spdlog::error("chat_disabled reason=view_create_failed path={}", VIEW_PATH);
            view = 0;
            return;
        }
        api(prisma)->Hide(view);
        api(prisma)->RegisterJSListener(view, COMMAND_FUNCTION, [](const char* argJson) {
            // Copied before leaving PrismaUI's thread; the page's string is not ours to keep. The game
            // being played and the page load are noted now, so a command that waits across a game load
            // or a page load is refused.
            ViewSupport::onGameThread([json = Text::from(argJson), originEpoch = LoadEpoch::ready(), generation = latestDomGeneration.load()]() {
                onCommand(json, originEpoch, generation);
            });
        });
        spdlog::info("chat_view_created path={} toggle_key={}", VIEW_PATH, toggleKey);
    }

    void ChatView::onDomReady(std::uint64_t argGeneration) {
        // Only the newest reported load is taken in. An older one arriving late, or one replaced before
        // its turn, changes nothing: the newer load's own task does the work.
        if (argGeneration <= domGeneration || argGeneration != latestDomGeneration.load()) {
            spdlog::info("chat_page_load_ignored reason=replaced generation={}", argGeneration);
            return;
        }
        // Each page load gets a new opening, so nothing of the previous page can act on this one. A
        // window left open over a reloaded page is closed to give the keyboard back.
        domReady = true;
        pageCompatible = false;
        pageChecked = false;
        domGeneration = argGeneration;
        ++openingSequence;
        if (isOpen) {
            close();
        }
        // The page must be this plugin's chat.js: an older CHIM chat page (left in another mod or
        // folder) never answers our commands and would keep keyboard focus with no way to close it.
        // PrismaUI's callback cannot carry data, so the script echoes this page load's generation after
        // the version ("6/3"); an answer for a page replaced since is ignored.
        const auto script = std::string(PAGE_CHECK_SCRIPT) + " + '/" + std::to_string(domGeneration) + "'";
        api(prisma)->Invoke(view, script.c_str(), [](const char* argResult) {
            ViewSupport::onGameThread([result = Text::from(argResult)]() {
                // The result may come back as plain text or as a JSON string.
                auto answer = result;
                if (answer.size() >= 2 && answer.front() == '"' && answer.back() == '"') {
                    answer = answer.substr(1, answer.size() - 2);
                }
                // Only an answer for the page load taken in last, and not replaced since, counts.
                const auto separator = answer.rfind('/');
                if (separator == std::string::npos || answer.substr(separator + 1) != std::to_string(domGeneration) || !isCurrentPage(domGeneration)) {
                    spdlog::info("chat_page_check_ignored reason=other_page found={}", result);
                    return;
                }
                pageCompatible = answer.substr(0, separator) == PAGE_VERSION;
                pageChecked = true;
                if (!pageCompatible) {
                    spdlog::error("chat_disabled reason=page_version_mismatch expected={} found={}", PAGE_VERSION, result);
                }
            });
        });
    }

    void ChatView::addLine(const std::string& argSpeaker, const std::string& argText, const char* argKind) {
        // The log keeps lines even while the window is hidden, so they are there when it opens.
        callPage(ADD_LINE_FUNCTION, nlohmann::json{{"speaker", Text::limit(argSpeaker, 128)}, {"text", Text::limit(argText, MAX_LINE_LENGTH)}, {"kind", argKind}}
                                        .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    }

    void ChatView::setStatus(const std::string& argText) {
        // Like the log, the status is kept while the window is hidden.
        callPage(SET_STATUS_FUNCTION, nlohmann::json{{"text", Text::limit(argText, MAX_LINE_LENGTH)}}.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    }

    void ChatView::toggle() {
        // Ignored while a game menu is open, so the key does not fight the inventory or the console.
        if (isOpen) {
            close();
            return;
        }
        auto* ui = RE::UI::GetSingleton();
        if (ui && ui->GameIsPaused()) {
            return;
        }
        open();
    }

    void ChatView::open() {
        // Shows who will answer, then takes keyboard focus so typing goes to the page. Once open, the
        // open handler given by GameEvents runs.
        if (!prisma || !view) {
            RE::DebugNotification("CHIM chat needs PrismaUI.", nullptr, false);
            return;
        }
        if (!domReady || !pageChecked || !isCurrentPage(domGeneration)) {
            RE::DebugNotification("CHIM chat is still loading.", nullptr, false);
            return;
        }
        if (!pageCompatible) {
            RE::DebugNotification("CHIM chat files are outdated: reinstall PrismaUI/views/CHIM4 from this CHIM version.", nullptr, false);
            return;
        }
        if (api(prisma)->HasAnyActiveFocus()) {
            return;
        }
        // The token tells the page which load its draft belongs to: the newest local epoch, confirmed or
        // not, so a draft survives a temporary suspension of the same load and every real load (even
        // between two unconfirmed ones) clears it. It never makes a send acceptable: readiness is checked
        // in onCommand. The opening is new each time, so commands of an earlier opening are ignored.
        const auto currentEpoch = LoadEpoch::current();
        const auto token = currentEpoch == 0 ? std::string() : std::to_string(currentEpoch);
        ++openingSequence;
        nlohmann::json target{{"name", describeTarget ? describeTarget() : std::string()}, {"token", token},
            {"opening", std::to_string(openingSequence)}};
        if (const auto session = LoadEpoch::sessionOf(currentEpoch)) {
            target["narratorStatus"] = NarratorDialogue::status(*session);
            if (const auto narrator = NarratorCheckpoint::view(*session)) {
                const bool active = NarratorDialogue::isTarget(*session);
                target["narrator"] = {{"selected", narrator->narratorId}, {"checkpoint", narrator->token}, {"active", active},
                    {"definitions", narrator->narrators}, {"history", narrator->history}};
                if (active) {
                    target["name"] = narrator->name;
                }
            } else {
                NarratorDialogue::onLoad(*session);
            }
        }
        callPage(SET_TARGET_FUNCTION, target.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
        api(prisma)->Show(view);
        // The game pauses while the chat has focus, like a menu, as the previous CHIM chat did.
        if (!api(prisma)->Focus(view, true, false)) {
            api(prisma)->Hide(view);
            spdlog::warn("chat_open_failed reason=focus_refused");
            return;
        }
        isOpen = true;
        if (onOpen) {
            onOpen();
        }
    }

    void ChatView::close() {
        callPage("chim4ChatClearNarrator", "{}");
        // Gives keyboard focus back to the game before hiding the page.
        if (prisma && view) {
            api(prisma)->Unfocus(view);
            api(prisma)->Hide(view);
        }
        isOpen = false;
    }

    bool ChatView::isCurrentPage(std::uint64_t argGeneration) {
        // A page load PrismaUI reported but the game thread has not taken in yet is not current.
        return argGeneration == domGeneration && argGeneration == latestDomGeneration.load();
    }

    void ChatView::onCommand(const std::string& argJson, std::uint64_t argOriginEpoch, std::uint64_t argGeneration) {
        // Commands are data from the page: malformed ones, and those of an earlier opening or page, are
        // logged and ignored without any effect. A cancel of another game is refused before it can end a
        // push-to-talk take or reply of this one.
        const auto command = nlohmann::json::parse(argJson, nullptr, false);
        if (!command.is_object()) {
            spdlog::warn("chat_command_ignored reason=not_json");
            return;
        }
        const auto readText = [&command](const char* argKey) {
            const auto found = command.find(argKey);
            return found != command.end() && found->is_string() ? found->get<std::string>() : std::string();
        };
        const auto action = readText("action");
        if (!isCurrentPage(argGeneration)) {
            spdlog::info("chat_command_ignored action={} reason=other_page", action);
            return;
        }
        if (!isOpen || readText("opening") != std::to_string(openingSequence)) {
            spdlog::info("chat_command_ignored action={} reason=earlier_opening", action);
            return;
        }
        const auto token = LoadEpoch::parseToken(readText("token"));
        if (action == "close") {
            close();
        } else if (action == "cancel") {
            if (!LoadEpoch::isReady(argOriginEpoch) || token != argOriginEpoch) {
                spdlog::info("chat_command_refused action=cancel reason=other_game");
            } else if (onCancel) {
                if (const auto session = LoadEpoch::sessionOf(argOriginEpoch)) {
                    NarratorDialogue::cancel(*session);
                }
                onCancel();
            }
        } else if (action == "narratorTarget" || action == "narratorSelect" || action == "narratorEdit" || action == "narratorCommentary") {
            if (!ActorCondition::onMainThread() || token != argOriginEpoch) {
                return;
            }
            const auto session = LoadEpoch::sessionOf(argOriginEpoch);
            if (!session) {
                return;
            }
            if (action == "narratorTarget") {
                const bool narrator = readText("target") == "narrator";
                if (narrator && !NarratorCheckpoint::view(*session)) {
                    setStatus("Create or select a ready narrator first.");
                    NarratorDialogue::onLoad(*session);
                    return;
                }
                PushToTalk::get().cancel("chat_target_changed");
                if (!narrator) {
                    NarratorDialogue::cancel(*session);
                }
                NarratorDialogue::setTarget(*session, narrator);
                close();
                return;
            }
            bool queued = false;
            if (action == "narratorSelect") {
                queued = NarratorDialogue::select(*session, readText("narrator"), readText("checkpoint"));
            } else if (action == "narratorEdit") {
                const auto settings = command.find("settings");
                if (settings != command.end() && settings->is_object() && settings->dump().size() <= 20000) {
                    const auto narrator = readText("narrator");
                    queued = NarratorDialogue::edit(*session, narrator.empty() ? Uuid::random() : narrator, *settings, readText("checkpoint"));
                }
            } else {
                const auto expected = readText("target");
                const auto operation = expected.empty() ? std::nullopt : NarratorDialogue::begin(*session, expected);
                queued = operation && NarratorDialogue::requestCommentary(*operation);
            }
            if (queued) {
                close();
            } else {
                setStatus("The narrator action could not be queued.");
            }
        } else if (action == "send" || action == "query") {
            // A request is a positive decimal number, unique and increasing within one page.
            const auto page = readText("page");
            const auto request = LoadEpoch::parseToken(readText("request"));
            if (page.empty() || page.size() > MAX_PAGE_ID_LENGTH || request == 0) {
                spdlog::warn("chat_command_ignored action={} reason=bad_request", action);
                return;
            }
            if (action == "send") {
                onSend(page, request, readText("text"), readText("target"), token, argOriginEpoch);
            } else {
                onQuery(page, request);
            }
        } else {
            spdlog::warn("chat_command_ignored action={}", action);
        }
    }

    void ChatView::onSend(const std::string& argPage, std::uint64_t argRequest, const std::string& argText, const std::string& argTarget, std::uint64_t argToken,
        std::uint64_t argOriginEpoch) {
        // A request already decided (a repeated Enter, or an older one arriving late) is never sent
        // again; the remembered outcome of the newest one is repeated so the page can settle it.
        if (argPage == receiptPage && argRequest <= receiptRequest) {
            spdlog::info("chat_send_ignored reason=repeated_request request={}", argRequest);
            if (argRequest == receiptRequest) {
                reportOutcome(argPage, argRequest, receiptOutcome);
            }
            return;
        }
        receiptPage = argPage;
        receiptRequest = argRequest;

        // The game must be confirmed both when PrismaUI delivered the line and now, and be the one the
        // text was typed for. The same load, only not confirmed yet (or suspended), keeps the draft and
        // the window; another load closes it, and the next opening clears the old text.
        const auto text = Text::limit(argText, MAX_LINE_LENGTH);
        std::string outcome;
        if (LoadEpoch::isReady(argOriginEpoch) && argToken == argOriginEpoch) {
            outcome = "not_sent";
            const auto session = LoadEpoch::sessionOf(argOriginEpoch);
            if (!text.empty() && session) {
                if (argTarget == "npc" && !NarratorDialogue::isTarget(*session) && onSubmit && onSubmit(text, argOriginEpoch)) {
                    outcome = "accepted";
                } else if (!argTarget.empty() && argTarget != "npc" && NarratorDialogue::isTarget(*session) && ActorCondition::onMainThread()) {
                    const auto operation = NarratorDialogue::begin(*session, argTarget);
                    if (operation) {
                        PushToTalk::get().cancel("typed_narrator_line");
                        if (NarratorDialogue::sendLine(*operation, text)) {
                            outcome = "accepted";
                        }
                    }
                }
            }
        } else if (argToken != 0 && argToken == LoadEpoch::current() && (argOriginEpoch == 0 || argOriginEpoch == argToken)) {
            outcome = "not_ready";
        } else {
            outcome = "other_game";
        }
        receiptOutcome = outcome;
        spdlog::info("chat_send_decided request={} outcome={}", argRequest, outcome);
        reportOutcome(argPage, argRequest, outcome);
        // The window closes once the line is queued, so the player can watch the reply in the game.
        if (outcome == "accepted" || outcome == "other_game") {
            close();
        }
    }

    void ChatView::onQuery(const std::string& argPage, std::uint64_t argRequest) {
        // Read back for a send whose outcome the page never got. An older request is no longer waited
        // on. A newer one never arrived here: it is recorded as not received, so if it arrives late it
        // is refused as repeated, and the page may offer to send the text again. Nothing is sent.
        if (argPage == receiptPage && argRequest < receiptRequest) {
            spdlog::info("chat_query_ignored reason=older_request request={}", argRequest);
            return;
        }
        if (argPage != receiptPage || argRequest > receiptRequest) {
            receiptPage = argPage;
            receiptRequest = argRequest;
            receiptOutcome = "not_received";
            spdlog::info("chat_query_marked_not_received request={}", argRequest);
        }
        reportOutcome(argPage, argRequest, receiptOutcome);
    }

    void ChatView::reportOutcome(const std::string& argPage, std::uint64_t argRequest, const std::string& argOutcome) {
        // Carries the current opening: the page ignores an outcome meant for an earlier opening.
        callPage(SEND_RESULT_FUNCTION, nlohmann::json{{"page", argPage}, {"request", std::to_string(argRequest)},
                                           {"opening", std::to_string(openingSequence)}, {"outcome", argOutcome}}
                                           .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    }

    void ChatView::callPage(const char* argFunction, const std::string& argJson) {
        // Before the page is ready its functions do not exist yet; the call is dropped.
        if (prisma && view && domReady) {
            api(prisma)->InteropCall(view, argFunction, argJson.c_str());
        }
    }
}
