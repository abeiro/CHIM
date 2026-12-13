// Purchase, payment, arrest, rollback, console and narrator action confirmation dialog. See ConfirmationView.h. Built like the other views: the PrismaUI
// SDK header needs <Windows.h> with the Unicode API, so it is only included here.

#include "ui/ConfirmationView.h"

#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "ui/ViewSupport.h"

#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>

#include "ui/PrismaUI_API.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>
#include <system_error>
#include <utility>

namespace chim {
    namespace {
        // The SDK stays confined to this file; the header stores only its opaque pointer.
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }

        // Game menus whose opening takes the screen or pauses the game: the ones
        // ViewSupport::isGameMenuBlocking() looks for, and the game's own pausing menus. They are
        // compared by name because the menu listener's thread may not read the UI. PrismaUI's focus
        // menu, which this dialog opens itself, the HUD and the cursor are deliberately not listed.
        constexpr std::array<std::string_view, 24> INTERRUPTING_MENUS = {
            RE::MessageBoxMenu::MENU_NAME, RE::Console::MENU_NAME, RE::DialogueMenu::MENU_NAME, RE::LoadingMenu::MENU_NAME,
            RE::MainMenu::MENU_NAME, RE::InventoryMenu::MENU_NAME, RE::ContainerMenu::MENU_NAME, RE::BarterMenu::MENU_NAME,
            RE::GiftMenu::MENU_NAME, RE::MagicMenu::MENU_NAME, RE::FavoritesMenu::MENU_NAME, RE::CraftingMenu::MENU_NAME,
            RE::JournalMenu::MENU_NAME, RE::MapMenu::MENU_NAME, RE::TweenMenu::MENU_NAME, RE::StatsMenu::MENU_NAME,
            RE::LevelUpMenu::MENU_NAME, RE::SleepWaitMenu::MENU_NAME, RE::LockpickingMenu::MENU_NAME, RE::BookMenu::MENU_NAME,
            RE::TrainingMenu::MENU_NAME, RE::TutorialMenu::MENU_NAME, RE::RaceSexMenu::MENU_NAME, RE::CreditsMenu::MENU_NAME};

        // Log text of an arrest answer.
        const char* arrestAnswerName(ConfirmationView::ArrestAnswer argAnswer) {
            switch (argAnswer) {
                case ConfirmationView::ArrestAnswer::SUBMIT: return "submit";
                case ConfirmationView::ArrestAnswer::RESIST: return "resist";
                default: return "dismiss";
            }
        }

        // Log text of a rollback answer.
        const char* rollbackAnswerName(ConfirmationView::RollbackAnswer argAnswer) {
            switch (argAnswer) {
                case ConfirmationView::RollbackAnswer::KEEP: return "keep";
                case ConfirmationView::RollbackAnswer::DISCARD: return "delete";
                default: return "dismiss";
            }
        }

        // The one answer that accepts a purchase, a payment, a console question or a narrator action.
        const char* acceptWord(ConfirmationView::Kind argKind) {
            switch (argKind) {
                case ConfirmationView::Kind::PAYMENT: return "give";
                case ConfirmationView::Kind::CONSOLE: return "run";
                case ConfirmationView::Kind::ACTION: return "confirm";
                case ConfirmationView::Kind::NARRATOR: return "allow";
                case ConfirmationView::Kind::PLUGIN: return "allow";
                default: return "buy";
            }
        }

        // Kind name shared by the page state and the log.
        const char* kindName(ConfirmationView::Kind argKind) {
            switch (argKind) {
                case ConfirmationView::Kind::NARRATOR: return "narrator";
                case ConfirmationView::Kind::NEW_PLAYTHROUGH: return "newPlaythrough";
                case ConfirmationView::Kind::PLUGIN_ISSUES: return "pluginIssues";
                case ConfirmationView::Kind::VERSION: return "version";
                case ConfirmationView::Kind::INCOMPATIBLE: return "incompatible";
                case ConfirmationView::Kind::PLUGIN: return "plugin";
                case ConfirmationView::Kind::PAYMENT: return "payment";
                case ConfirmationView::Kind::ARREST: return "arrest";
                case ConfirmationView::Kind::ROLLBACK: return "rollback";
                case ConfirmationView::Kind::ROLLBACK_DELETE: return "rollbackDelete";
                case ConfirmationView::Kind::CONSOLE: return "console";
                case ConfirmationView::Kind::ACTION: return "action";
                default: return "purchase";
            }
        }
    }

    void ConfirmationView::init() {
        // Without PrismaUI open() always answers false and the game's message box is used.
        prisma = UiHost::request();
        if (!prisma) {
            spdlog::info("confirmation_view_disabled reason=prisma_missing");
            return;
        }
        view = api(prisma)->CreateView(VIEW_PATH, [](PrismaView) {
            // Counted here, not on the game thread, so the old page is refused from this moment on.
            const auto generation = latestDomGeneration.fetch_add(1) + 1;
            UiHost::postFromPageCallback([generation]() { onDomReady(generation); });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            spdlog::error("confirmation_view_disabled reason=view_create_failed path={}", VIEW_PATH);
            view = 0;
            return;
        }
        api(prisma)->Hide(view);
        UiHost::onFocusLost(view, []() { retire(); });
        api(prisma)->RegisterJSListener(view, ANSWER_FUNCTION, [](const char* argJson) {
            // The game being played and the page load are noted now, so a click that waits across a
            // game load or a page load is refused. The text is copied: the page's string is not ours.
            const auto originEpoch = LoadEpoch::current();
            const auto generation = latestDomGeneration.load();
            auto json = Text::from(argJson);
            if (json.size() > MAX_ANSWER_LENGTH) {
                spdlog::warn("confirmation_answer_ignored reason=too_long");
                return;
            }
            UiHost::postFromPageCallback([json = std::move(json), originEpoch, generation]() { onAnswer(json, originEpoch, generation); });
        });
        spdlog::info("confirmation_view_created path={}", VIEW_PATH);
    }

    void ConfirmationView::onDomReady(std::uint64_t argGeneration) {
        // Only the newest reported load is taken in. A dialog left open over a reloaded page is closed
        // without an answer; isAnswerable() then tells the caller to withdraw the purchase.
        if (!view || argGeneration <= domGeneration || argGeneration != latestDomGeneration.load()) {
            return;
        }
        if (isOpen) {
            spdlog::info("confirmation_closed token={} reason=page_reloaded", token);
            retire();
        } else {
            ++openingSequence;
        }
        pageCompatible = false;
        domGeneration = argGeneration;
        // PrismaUI's callback cannot carry data, so the script echoes this load's generation ("1/3").
        const auto script = "String(window.chim4ConfirmationVersion) + '/" + std::to_string(domGeneration) + "'";
        api(prisma)->Invoke(view, script.c_str(), [](const char* argResult) {
            UiHost::postFromPageCallback([result = Text::from(argResult)]() {
                // The result may come back as plain text or as a JSON string.
                std::string_view answer = result;
                if (answer.size() >= 2 && answer.front() == '"' && answer.back() == '"') {
                    answer = answer.substr(1, answer.size() - 2);
                }
                // The echoed load is read first: only the result of the page load taken in last, which
                // is still the newest, may change whether the page is used. A late result of an
                // earlier load, or one that names no load, changes nothing.
                const auto slash = answer.rfind('/');
                const auto echoed = slash == std::string_view::npos ? std::string_view() : answer.substr(slash + 1);
                std::uint64_t echoedGeneration = 0;
                const auto parsed = std::from_chars(echoed.data(), echoed.data() + echoed.size(), echoedGeneration);
                if (echoed.empty() || parsed.ec != std::errc() || parsed.ptr != echoed.data() + echoed.size()) {
                    spdlog::warn("confirmation_page_check_ignored reason=no_generation found={}", result);
                    return;
                }
                if (echoedGeneration != domGeneration || domGeneration != latestDomGeneration.load()) {
                    spdlog::info("confirmation_page_check_ignored reason=other_page generation={}", echoedGeneration);
                    return;
                }
                pageCompatible = answer.substr(0, slash) == PAGE_VERSION;
                if (!pageCompatible) {
                    spdlog::error("confirmation_view_disabled reason=page_version_mismatch expected={} found={}", PAGE_VERSION, result);
                }
            });
        });
    }

    bool ConfirmationView::supportsNativeBox() {
        // VR uses the native menu even if a desktop overlay is installed. Check the factory,
        // interface strings and QueueMessage mappings before accessing any of them.
        const auto version = REL::Module::get().version();
        if (!REL::Module::IsVR()) {
            return version == REL::Version{1, 6, 1170, 0};
        }
        return version == REL::Version{1, 4, 15, 0} && REL::ID{22843}.offset() == 0x335CA0 &&
               REL::ID{514286}.offset() == 0x1F85100 && REL::ID{51422}.offset() == 0x8D8420;
    }

    bool ConfirmationView::open(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, AnswerHandler argOnAnswer) {
        // The handler is stored only once the dialog is shown and focused, so a refusal leaves no trace.
        if (!show(Kind::PURCHASE, argToken, argEpoch, argMessage, argOnAnswer != nullptr)) {
            return false;
        }
        onAnswered = argOnAnswer;
        return true;
    }

    bool ConfirmationView::openPayment(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, AnswerHandler argOnAnswer) {
        // The same checks, focus, lifecycle and handler shape as a purchase; only the buttons differ.
        if (!show(Kind::PAYMENT, argToken, argEpoch, argMessage, argOnAnswer != nullptr)) {
            return false;
        }
        onAnswered = argOnAnswer;
        return true;
    }

    bool ConfirmationView::openConsole(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, AnswerHandler argOnAnswer) {
        // The same checks, focus, lifecycle and handler shape as a purchase; only the buttons differ.
        if (!show(Kind::CONSOLE, argToken, argEpoch, argMessage, argOnAnswer != nullptr)) {
            return false;
        }
        onAnswered = argOnAnswer;
        return true;
    }

    bool ConfirmationView::openNarrator(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, AnswerHandler argOnAnswer) {
        // The same checks, focus, lifecycle and handler shape as a purchase; only the buttons differ.
        if (!show(Kind::NARRATOR, argToken, argEpoch, argMessage, argOnAnswer != nullptr)) {
            return false;
        }
        onAnswered = argOnAnswer;
        return true;
    }

    bool ConfirmationView::openNewPlaythrough(const std::string& argMessage) {
        // The notice has no decision callback. Dismissal only returns focus to the game.
        return show(Kind::NEW_PLAYTHROUGH, 0, LoadEpoch::ready(), argMessage, true);
    }

    bool ConfirmationView::openCompatibility(const std::string& argMessage, Kind argKind, void (*argOnClosed)()) {
        // Only dismissible warnings may omit a gameplay answer handler.
        if (argKind != Kind::VERSION && argKind != Kind::INCOMPATIBLE && argKind != Kind::PLUGIN_ISSUES) {
            return false;
        }
        if (!show(argKind, 0, LoadEpoch::ready(), argMessage, argOnClosed != nullptr)) {
            return false;
        }
        onNoticeClosed = argOnClosed;
        return true;
    }

    bool ConfirmationView::openPlugin(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, AnswerHandler argOnAnswer) {
        // The same checks, focus, lifecycle and handler shape as a purchase; only the buttons differ.
        if (!show(Kind::PLUGIN, argToken, argEpoch, argMessage, argOnAnswer != nullptr)) {
            return false;
        }
        onAnswered = argOnAnswer;
        return true;
    }

    bool ConfirmationView::openArrest(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, ArrestAnswerHandler argOnAnswer) {
        // The same checks, focus and lifecycle as a purchase; only the buttons and the handler differ.
        if (!show(Kind::ARREST, argToken, argEpoch, argMessage, argOnAnswer != nullptr)) {
            return false;
        }
        onArrestAnswered = argOnAnswer;
        return true;
    }

    bool ConfirmationView::openAction(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, AnswerHandler argOnAnswer) {
        // The same checks, focus, lifecycle and handler shape as a purchase; only the buttons differ.
        if (!show(Kind::ACTION, argToken, argEpoch, argMessage, argOnAnswer != nullptr)) {
            return false;
        }
        onAnswered = argOnAnswer;
        return true;
    }

    bool ConfirmationView::openRollback(Kind argKind, std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage,
        RollbackAnswerHandler argOnAnswer) {
        // The same checks, focus and lifecycle as a purchase; only the buttons and the handler differ.
        if ((argKind != Kind::ROLLBACK && argKind != Kind::ROLLBACK_DELETE) ||
            !show(argKind, argToken, argEpoch, argMessage, argOnAnswer != nullptr)) {
            return false;
        }
        onRollbackAnswered = argOnAnswer;
        return true;
    }

    bool ConfirmationView::show(Kind argKind, std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argMessage, bool argHasHandler) {
        // Every refusal happens before anything is shown, so the caller's own fallback (the message
        // box of a purchase or a payment, an unavailable notice of an arrest) is the only question on screen. The
        // host must be able to handle an active gamepad before we take focus.
        // The menu count is read before the screen is checked: a menu that opens during the checks is
        // then either seen by them or counted as an interruption of this opening.
        const auto interruptionsBefore = menuInterruptions.load();
        auto* ui = RE::UI::GetSingleton();
        auto* input = RE::BSInputDeviceManager::GetSingleton();
        const char* refusal = nullptr;
        const char* kind = kindName(argKind);
        if (!prisma || !view) {
            refusal = "no_view";
        } else if (!pageCompatible || domGeneration != latestDomGeneration.load()) {
            refusal = "page_not_ready";
        } else if (isOpen || !argHasHandler || argMessage.empty() || argMessage.size() > MAX_MESSAGE_BYTES) {
            refusal = "busy_or_invalid";
        } else if (argEpoch == 0 || argEpoch != LoadEpoch::current() || !LoadEpoch::isReady(argEpoch)) {
            refusal = "other_game";
        // On VR IsGamepadEnabled() reads a device pointer that is not a device there and crashes.
        } else if (!input || (!REL::Module::IsVR() && input->IsGamepadEnabled() && !UiHost::supportsGamepad(view))) {
            refusal = "gamepad";
        } else if (!ui || ui->GameIsPaused() || ViewSupport::isGameMenuBlocking() || api(prisma)->HasAnyActiveFocus()) {
            refusal = "screen_in_use";
        }
        if (refusal) {
            spdlog::info("confirmation_not_opened token={} kind={} reason={}", argToken, kind, refusal);
            return false;
        }
        // A name the game holds in another encoding is shown with replacement characters. The page
        // gets the question and its kind before it is shown, and shows it as text, never as markup.
        ++openingSequence;
        const auto state =
            nlohmann::json{{"opening", std::to_string(openingSequence)}, {"status", "open"}, {"kind", kind}, {"message", argMessage}}
                .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        api(prisma)->InteropCall(view, SET_STATE_FUNCTION, state.c_str());
        api(prisma)->Show(view);
        // Not paused: the caller's answer is carried out by the player update, which must keep running.
        if (!api(prisma)->Focus(view, false, false)) {
            retire();
            spdlog::warn("confirmation_not_opened token={} kind={} reason=focus_refused", argToken, kind);
            return false;
        }
        isOpen = true;
        openKind = argKind;
        token = argToken;
        openEpoch = argEpoch;
        openInterruptions = interruptionsBefore;
        spdlog::info("confirmation_opened token={} kind={} opening={}", token, kind, openingSequence);
        return true;
    }

    bool ConfirmationView::ownsScreen() {
        // A visible flag is not proof: the focus, the page, the game and the absence of any game menu
        // or pause are all checked again. A menu that opened and closed again in between is no longer
        // on screen, so the count of menu openings taken by open() must also be unchanged.
        auto* ui = RE::UI::GetSingleton();
        return isOpen && prisma && view && ui && menuInterruptions.load() == openInterruptions && !ui->GameIsPaused() &&
            !ViewSupport::isGameMenuBlocking() && api(prisma)->HasFocus(view) && domGeneration == latestDomGeneration.load() &&
            openEpoch == LoadEpoch::current() && LoadEpoch::isReady(openEpoch);
    }

    bool ConfirmationView::isAnswerable(std::uint64_t argToken, Kind argKind) {
        // A dialog that was interrupted is closed here and never offered again, so its answer
        // cannot be applied after the menu that covered it has gone.
        if (!isOpen || token != argToken || openKind != argKind) {
            return false;
        }
        if (!ownsScreen()) {
            spdlog::info("confirmation_closed token={} reason=interrupted", token);
            retire();
            return false;
        }
        return true;
    }

    void ConfirmationView::close(std::uint64_t argToken, Kind argKind) {
        // Only the dialog of that question; no answer is reported, because the caller already decided.
        if (isOpen && token == argToken && openKind == argKind) {
            spdlog::info("confirmation_closed token={} reason=withdrawn", token);
            retire();
        }
    }

    void ConfirmationView::onGameEnding() {
        // The caller withdraws its question through its own load handling; nothing is answered here.
        if (isOpen) {
            spdlog::info("confirmation_closed token={} reason=game_ending", token);
            retire();
        }
    }

    bool ConfirmationView::isInterruptingMenuOpen() {
        // A missing UI counts as open, so nothing asks before the game can show it.
        auto* ui = RE::UI::GetSingleton();
        if (!ui) {
            return true;
        }
        return std::any_of(INTERRUPTING_MENUS.begin(), INTERRUPTING_MENUS.end(),
            [ui](std::string_view argName) { return ui->IsMenuOpen(RE::BSFixedString(std::string(argName).c_str())); });
    }

    void ConfirmationView::onGameMenuChanged(std::string_view argMenuName, bool argOpening) {
        // The listener may run on a UI thread, so only the event itself and the atomic count are used
        // here. Counting at once is what ends the dialog: ownsScreen() fails from now on, also when
        // the menu has closed again before the task below runs.
        if (!argOpening || std::find(INTERRUPTING_MENUS.begin(), INTERRUPTING_MENUS.end(), argMenuName) == INTERRUPTING_MENUS.end()) {
            return;
        }
        const auto interruption = menuInterruptions.fetch_add(1) + 1;
        // The task closes only a dialog that was open when this menu opened; a dialog opened later
        // took a count that already includes it. The task also runs while the game is paused.
        ViewSupport::onGameThread([interruption, menuName = std::string(argMenuName)]() {
            if (isOpen && openInterruptions < interruption) {
                spdlog::info("confirmation_closed token={} reason=menu_interrupted menu={}", token, menuName);
                retire();
            }
        });
    }

    void ConfirmationView::retire() {
        // Also used when focus was refused or the page reloaded, so it never assumes the dialog is
        // open. The new opening number makes every click still on its way a stale one.
        if (prisma && view) {
            if (pageCompatible && domGeneration == latestDomGeneration.load()) {
                const auto state = nlohmann::json{{"opening", std::to_string(openingSequence)}, {"status", "closed"}}.dump();
                api(prisma)->InteropCall(view, SET_STATE_FUNCTION, state.c_str());
            }
            api(prisma)->Unfocus(view);
            api(prisma)->Hide(view);
        }
        ++openingSequence;
        isOpen = false;
        openKind = Kind::PURCHASE;
        token = 0;
        openEpoch = 0;
        onAnswered = nullptr;
        onArrestAnswered = nullptr;
        onRollbackAnswered = nullptr;
        // Recheck pending warnings after dismissal or an interruption, once focus is released.
        if (const auto closed = std::exchange(onNoticeClosed, nullptr)) {
            closed();
        }
    }

    void ConfirmationView::onAnswer(const std::string& argJson, std::uint64_t argOriginEpoch, std::uint64_t argGeneration) {
        // Answers are data from the page: a malformed one, or one of an earlier opening or page, is
        // logged and does nothing. The opening is retired before the answer is reported, so a second
        // click finds no dialog, and the focus is back with the game before the purchase can start.
        const auto answer = nlohmann::json::parse(argJson, nullptr, false);
        if (!answer.is_object()) {
            spdlog::warn("confirmation_answer_ignored reason=not_json");
            return;
        }
        // Treat missing or non-string fields as malformed, without JSON conversion exceptions.
        const auto readText = [&answer](const char* argKey) {
            const auto found = answer.find(argKey);
            return found != answer.end() && found->is_string() ? found->get<std::string>() : std::string();
        };
        if (argGeneration != domGeneration || argGeneration != latestDomGeneration.load()) {
            spdlog::info("confirmation_answer_ignored reason=other_page");
            return;
        }
        if (!isOpen || readText("opening") != std::to_string(openingSequence)) {
            spdlog::info("confirmation_answer_ignored reason=earlier_opening");
            return;
        }
        // Only the answers of the open kind are known; any other one leaves the dialog open.
        const auto choice = readText("answer");
        bool known = false;
        switch (openKind) {
            case Kind::ARREST: known = choice == "submit" || choice == "resist" || choice == "dismiss"; break;
            case Kind::PAYMENT: known = choice == "give" || choice == "cancel"; break;
            case Kind::ROLLBACK_DELETE: known = choice == "confirmDelete" || choice == "dismiss"; break;
            case Kind::ROLLBACK: known = choice == "keep" || choice == "delete" || choice == "dismiss"; break;
            case Kind::CONSOLE: known = choice == "run" || choice == "cancel"; break;
            case Kind::ACTION: known = choice == "confirm" || choice == "cancel"; break;
            case Kind::NARRATOR: known = choice == "allow" || choice == "cancel"; break;
            case Kind::NEW_PLAYTHROUGH:
            case Kind::PLUGIN_ISSUES:
            case Kind::VERSION:
            case Kind::INCOMPATIBLE: known = choice == "dismiss"; break;
            case Kind::PLUGIN: known = choice == "allow" || choice == "cancel"; break;
            default: known = choice == "buy" || choice == "cancel"; break;
        }
        if (!known) {
            spdlog::warn("confirmation_answer_ignored reason=unknown_answer");
            return;
        }
        // Buy, Give Gold, Submit, Resist, Keep, Delete, Run and Allow count only from a dialog that was clicked in its own game and still
        // owns the screen now, with no game menu opened over it since open(); anything else is a
        // Cancel or a Dismiss. The screen is checked before retire() gives the focus back.
        const bool effective = choice != "cancel" && choice != "dismiss" && argOriginEpoch == openEpoch && ownsScreen();
        const auto answeredKind = openKind;
        const auto answeredToken = token;
        const auto answeredEpoch = openEpoch;
        const auto purchaseHandler = onAnswered;
        const auto arrestHandler = onArrestAnswered;
        const auto rollbackHandler = onRollbackAnswered;
        if (answeredKind == Kind::NEW_PLAYTHROUGH || onNoticeClosed) {
            retire();
            return;
        }
        if (answeredKind == Kind::ROLLBACK || answeredKind == Kind::ROLLBACK_DELETE) {
            auto result = RollbackAnswer::DISMISS;
            if (effective && choice == "keep") {
                result = RollbackAnswer::KEEP;
            } else if (effective && (choice == "delete" || choice == "confirmDelete")) {
                result = RollbackAnswer::DISCARD;
            }
            spdlog::info("confirmation_answered token={} kind={} answer={} result={}", answeredToken, kindName(answeredKind), choice,
                rollbackAnswerName(result));
            retire();
            rollbackHandler(answeredToken, answeredEpoch, result);
            return;
        }
        if (answeredKind != Kind::ARREST) {
            // A purchase accepts only Buy, a payment only Give Gold, a console question only Run, an action only Confirm
            // and a narrator action only Allow; all report to onAnswered.
            const bool accepted = effective && choice == acceptWord(answeredKind);
            spdlog::info("confirmation_answered token={} kind={} answer={} accepted={}", answeredToken, kindName(answeredKind), choice,
                accepted);
            retire();
            purchaseHandler(answeredToken, answeredEpoch, accepted);
            return;
        }
        auto result = ArrestAnswer::DISMISS;
        if (effective && choice == "submit") {
            result = ArrestAnswer::SUBMIT;
        } else if (effective && choice == "resist") {
            result = ArrestAnswer::RESIST;
        }
        spdlog::info("confirmation_answered token={} kind=arrest answer={} result={}", answeredToken, choice, arrestAnswerName(result));
        retire();
        arrestHandler(answeredToken, answeredEpoch, result);
    }
}
