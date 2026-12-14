// Cheat Mode console command. See CheatConsole.h. The command goes to the engine's own console compiler
// (RE::Script::CompileAndRun with no selected reference), so it behaves as if typed in the console, and only after
// the player chose Run in the confirmation dialog or the game's message box.

#include "features/dialogue/CheatConsole.h"

#include "core/Text.h"
#include "features/connection/ServerHandshake.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"
#include "ui/BackgroundLifeView.h"
#include "ui/BrowserView.h"
#include "ui/ChatView.h"
#include "ui/ConfigManagerView.h"
#include "ui/ConfirmationView.h"
#include "ui/DiariesView.h"
#include "ui/InteractView.h"
#include "ui/MasterMenuView.h"
#include "ui/UtilitiesView.h"
#include "ui/ViewSupport.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <sstream>
#include <format>
#include <memory>
#include <utility>

namespace chim {
    namespace {
        constexpr auto BUTTON_CANCEL = "Cancel";
        constexpr auto BUTTON_RUN = "Run";
        constexpr std::size_t MAX_NAME_BYTES = 96;

        // Receives the box's answer and only queues the button index. The game thread applies it.
        class ConsoleBoxCallback final : public RE::IMessageBoxCallback {
        public:
            // Remembers which question this is and the load it was shown in.
            ConsoleBoxCallback(std::uint64_t argToken, std::uint64_t argEpoch) : token(argToken), epoch(argEpoch) {
                pad0C = 0;
            }

            // SDK override. argMessage is the index of the pressed button.
            void operator()(std::uint8_t argMessage) override {
                CheatConsole::get().queueBoxAnswer(token, epoch, static_cast<std::int32_t>(argMessage));
            }

        private:
            std::uint64_t token;
            std::uint64_t epoch;
        };

        // The text at argObject[argKey], or empty when it is missing or not a string.
        std::string text(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return {};
            }
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        // argText without spaces and tabs at either end.
        std::string trimmed(const std::string& argText) {
            const auto first = argText.find_first_not_of(" \t");
            if (first == std::string::npos) {
                return {};
            }
            const auto last = argText.find_last_not_of(" \t");
            return argText.substr(first, last - first + 1);
        }

        // The command's verb in lower case: its first word without a leading "reference." prefix.
        std::string verbOf(const std::string& argCommand) {
            const auto end = argCommand.find_first_of(" \t");
            std::string first = argCommand.substr(0, end);
            const auto dot = first.rfind('.');
            if (dot != std::string::npos) {
                first = first.substr(dot + 1);
            }
            std::transform(first.begin(), first.end(), first.begin(), [](unsigned char argChar) { return static_cast<char>(std::tolower(argChar)); });
            return first;
        }

        // Most references one placeatme may create.
        constexpr std::int32_t MAX_PLACED = 10;

        // Runs "[player.]placeatme <form ID in hex> [count]" with PlaceObjectAtMe on the player. The console compiler
        // crashed the game compiling placeatme from the plugin, so this verb never reaches it. Any other reference,
        // an editor ID or a form that cannot be placed is refused. Game thread only.
        bool placeAtPlayer(const std::string& argCommand) {
            std::istringstream words(argCommand);
            std::string        verb;
            std::string        formText;
            std::string        countText;
            words >> verb >> formText >> countText;
            if (const auto dot = verb.rfind('.'); dot != std::string::npos) {
                auto prefix = verb.substr(0, dot);
                std::transform(prefix.begin(), prefix.end(), prefix.begin(), [](unsigned char argChar) { return static_cast<char>(std::tolower(argChar)); });
                if (prefix != "player") {
                    spdlog::warn("cheat_console_refused verb=placeatme reason=not_player");
                    return false;
                }
            }
            if (formText.starts_with("0x") || formText.starts_with("0X")) {
                formText.erase(0, 2);
            }
            RE::FormID formId = 0;
            const auto parsed = std::from_chars(formText.data(), formText.data() + formText.size(), formId, 16);
            std::int32_t count = 1;
            if (!countText.empty()) {
                const auto parsedCount = std::from_chars(countText.data(), countText.data() + countText.size(), count);
                if (parsedCount.ec != std::errc() || parsedCount.ptr != countText.data() + countText.size()) {
                    count = 1;
                }
            }
            count = std::clamp(count, 1, MAX_PLACED);
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* base = parsed.ec == std::errc() && parsed.ptr == formText.data() + formText.size() ? RE::TESForm::LookupByID<RE::TESBoundObject>(formId) : nullptr;
            if (!player || !base || !player->GetParentCell()) {
                spdlog::warn("cheat_console_refused verb=placeatme reason=no_form form={}", Text::limit(formText, 16));
                return false;
            }
            for (std::int32_t index = 0; index < count; ++index) {
                player->PlaceObjectAtMe(base, false);
            }
            spdlog::info("cheat_console_placed form={:08X} count={}", formId, count);
            return true;
        }

        // True while a CHIM window other than the chat, a pause or a game menu owns the screen.
        bool screenBusy() {
            if (UtilitiesView::isVisible() || MasterMenuView::isVisible() || DiariesView::isVisible() || BackgroundLifeView::isVisible() ||
                BrowserView::isVisible() || ConfigManagerView::isVisible() || ConfirmationView::isVisible() ||
                InteractView::isVisible()) {
                return true;
            }
            auto* ui = RE::UI::GetSingleton();
            return !ui || ui->GameIsPaused() || ViewSupport::isGameMenuBlocking() || ConfirmationView::isInterruptingMenuOpen();
        }

        // One short notice in the chat and on screen. Game thread.
        void notify(const std::string& argText) {
            RE::SendHUDMessage::ShowHUDMessage(argText.c_str(), nullptr, false);
            ChatView::addLine({}, argText, "system");
        }

        // The NPC's shown name, or a neutral word when the reference is gone.
        std::string npcName(const std::string& argOwnerRid) {
            const auto formId = ReferenceResolver::parseRid(argOwnerRid);
            auto* actor = formId ? RE::TESForm::LookupByID<RE::Actor>(*formId) : nullptr;
            const auto name = actor ? Text::from(actor->GetDisplayFullName()) : std::string();
            return name.empty() ? std::string("Cheat Mode") : Text::limit(name, MAX_NAME_BYTES);
        }

        // Posts argOutcome when the server asked for a receipt.
        void report(const std::optional<ActionReceipt>& argReceipt, ActionReceipts::Outcome argOutcome, const char* argReason) {
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, argOutcome, argReason);
            }
        }
    }

    CheatConsole& CheatConsole::get() {
        // One instance for the process. The offer and the question are not saved.
        static CheatConsole instance;
        return instance;
    }

    std::optional<std::string> CheatConsole::consoleLine(const std::string& argCommand) {
        // One line of printable text. Control characters (line breaks included) are refused, not stripped.
        for (const unsigned char character : argCommand) {
            if (character < 0x20 || character == 0x7F) {
                return std::nullopt;
            }
        }
        auto command = trimmed(argCommand);
        // Code points, counted by their lead bytes, as the server counts characters.
        const auto characters = static_cast<std::size_t>(
            std::count_if(command.begin(), command.end(), [](unsigned char argChar) { return (argChar & 0xC0) != 0x80; }));
        if (command.empty() || characters > MAX_LENGTH) {
            return std::nullopt;
        }
        return command;
    }

    std::optional<std::string> CheatConsole::acceptCommand(const std::string& argCommand) {
        auto command = consoleLine(argCommand);
        if (!command) {
            return std::nullopt;
        }
        const auto verb = verbOf(*command);
        if (verb.empty() || std::find(BLOCKED_VERBS.begin(), BLOCKED_VERBS.end(), verb) != BLOCKED_VERBS.end()) {
            return std::nullopt;
        }
        return command;
    }

    bool CheatConsole::execute(const std::string& argCommand) {
        if (verbOf(argCommand) == "placeatme") {
            return placeAtPlayer(argCommand);
        }
        const auto factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::Script>();
        const auto created = factory ? factory->Create() : nullptr;
        auto* script = created ? created->As<RE::Script>() : nullptr;
        if (!script) {
            return false;
        }
        // The form is the engine's temporary console script; it is deleted once the command has run.
        const std::unique_ptr<RE::Script> owned(script);
        owned->SetCommand(argCommand);
        owned->CompileAndRun(nullptr);
        return true;
    }

    std::string CheatConsole::question(const std::string& argNpcName, const std::string& argCommand) {
        // Plain text: the view shows it as text and the box as its body. The command is never cut: it is at most
        // MAX_LENGTH characters, so the whole question stays inside the dialog's limit.
        return Text::limit(std::format("{} wants to run this console command:\n\n{}\n\nRun it?", argNpcName, argCommand),
            ConfirmationView::MAX_MESSAGE_BYTES);
    }

    bool CheatConsole::offer(RE::Actor& argListener, const LoadSession& argSession, const std::string& argChainId,
        std::uint64_t argConnection) {
        // Game thread. Recorded only for the actor this Cheat Mode line speaks to. A later line replaces it.
        if (argChainId.empty() || argConnection == 0 || !LoadEpoch::matches(argSession) || argListener.IsPlayerRef()) {
            return false;
        }
        std::lock_guard lock(mutex);
        capturedOffer = Offer{argSession, argChainId, ReferenceResolver::toRid(argListener.GetFormID()), argConnection, std::nullopt};
        return true;
    }

    void CheatConsole::noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection, const char* argReason) {
        // A new line without the flag, or another chain, ends the offer. A question of another chain is cancelled:
        // the player moved on, so the command never runs.
        bool dropQuestion = false;
        {
            std::lock_guard lock(mutex);
            const bool same = capturedOffer && argConnection && capturedOffer->chainId == argChainId && capturedOffer->connection == *argConnection;
            if (!same) {
                capturedOffer.reset();
            }
            dropQuestion = confirmation && (argChainId.empty() || confirmation->chainId != argChainId);
        }
        if (dropQuestion) {
            drop(ActionReceipts::Outcome::CANCELLED, argReason);
        }
    }

    void CheatConsole::withdrawOffer(const std::string& argChainId) {
        // The line never left the plugin, so an action for it is not one we offered.
        std::lock_guard lock(mutex);
        if (capturedOffer && capturedOffer->chainId == argChainId) {
            capturedOffer.reset();
        }
    }

    void CheatConsole::clear() {
        // The load already invalidated every unsent receipt; the dialog is closed by ConfirmationView's own load handling.
        std::optional<ActionReceipt> receipt;
        {
            std::lock_guard lock(mutex);
            capturedOffer.reset();
            if (confirmation) {
                spdlog::info("cheat_console_cancelled message_id={} reason=load", confirmation->messageId);
                receipt = std::move(confirmation->receipt);
                confirmation.reset();
            }
        }
        if (receipt) {
            ActionReceipts::get().discard(*receipt);
        }
    }

    void CheatConsole::onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
        std::optional<ActionReceipt> argReceipt) {
        // The action must name the chain and NPC the Cheat Mode line offered it to, on this load and connection,
        // and is taken once. A continuation's payload is never ours. Nothing runs here: the player is asked first.
        const auto result = argPayload.value("result", nlohmann::json::object());
        const auto chainId = text(argPayload, "chain_id");
        const auto owner = text(result, "owner_rid");
        const auto command = acceptCommand(text(result, RESULT_FIELD));
        const auto connection = ServerHandshake::get().cheatConsoleGeneration();
        if (result.contains("rechat_parent_request_id") || chainId.empty() || owner.empty()) {
            spdlog::info("cheat_console_rejected message_id={} reason=binding_mismatch", argMessageId);
            report(argReceipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
            return;
        }
        if (!command) {
            spdlog::info("cheat_console_rejected message_id={} reason=command_refused", argMessageId);
            report(argReceipt, ActionReceipts::Outcome::REFUSED, "command_refused");
            return;
        }
        bool replay = false;
        bool accepted = false;
        std::optional<ActionReceipt> replaced;
        std::uint64_t replacedToken = 0;
        {
            std::lock_guard lock(mutex);
            if (capturedOffer && capturedOffer->acceptedMessageId && *capturedOffer->acceptedMessageId == argMessageId) {
                replay = true;
            } else if (connection && capturedOffer && !capturedOffer->acceptedMessageId && capturedOffer->chainId == chainId &&
                       capturedOffer->ownerRid == owner && capturedOffer->connection == *connection && capturedOffer->session == argSession) {
                capturedOffer->acceptedMessageId = argMessageId;
                accepted = true;
                if (confirmation) {
                    // Only one question at a time; an older one is withdrawn and runs nothing.
                    spdlog::info("cheat_console_cancelled message_id={} reason=replaced", confirmation->messageId);
                    replaced = std::move(confirmation->receipt);
                    replacedToken = confirmation->shown && confirmation->inDialog ? confirmation->token : 0;
                    confirmation.reset();
                }
                const auto now = Clock::now();
                Confirmation waiting;
                waiting.messageId = argMessageId;
                waiting.session = argSession;
                waiting.chainId = chainId;
                waiting.ownerRid = owner;
                waiting.command = *command;
                waiting.receipt = std::move(argReceipt);
                waiting.token = ++nextToken;
                waiting.showBy = now + SHOW_WAIT;
                waiting.answerBy = waiting.showBy + ANSWER_WAIT;
                confirmation = std::move(waiting);
            }
        }
        if (replaced) {
            ActionReceipts::get().report(*replaced, ActionReceipts::Outcome::CANCELLED, "replaced");
        }
        if (replacedToken != 0) {
            ViewSupport::onGameThread([replacedToken]() { ConfirmationView::close(replacedToken, ConfirmationView::Kind::CONSOLE); });
        }
        if (replay) {
            spdlog::info("cheat_console_replay message_id={}", argMessageId);
            return;
        }
        if (!accepted) {
            spdlog::info("cheat_console_rejected message_id={} reason=superseded", argMessageId);
            report(argReceipt, ActionReceipts::Outcome::REFUSED, "superseded");
            return;
        }
        spdlog::info("cheat_console_awaiting_confirmation message_id={} command={}", argMessageId, *command);
    }

    void CheatConsole::onPlayerUpdate() {
        // Game thread. Order: drop what no longer belongs to the game, watch an open question, then wait for a
        // free screen before asking.
        enum class Step { NONE, GONE, EXPIRED, INTERRUPTED, CHAT, BUSY, ASK };
        Step step = Step::NONE;
        std::uint64_t token = 0;
        std::uint64_t epoch = 0;
        std::string ownerRid;
        std::string command;
        bool sendChatNotice = false;
        {
            std::lock_guard lock(mutex);
            if (!confirmation) {
                return;
            }
            auto& waiting = *confirmation;
            const auto now = Clock::now();
            token = waiting.token;
            epoch = waiting.session.localEpoch;
            if (!LoadEpoch::matches(waiting.session)) {
                step = Step::GONE;
            } else if (waiting.shown) {
                if (now >= waiting.answerBy) {
                    step = Step::EXPIRED;
                } else if (waiting.inDialog && !ConfirmationView::isAnswerable(waiting.token, ConfirmationView::Kind::CONSOLE)) {
                    // A game menu, a pause or a reloaded page took the dialog away: the command is never run later.
                    step = Step::INTERRUPTED;
                }
            } else if (now >= waiting.showBy) {
                step = Step::EXPIRED;
            } else if (ChatView::isVisible()) {
                step = Step::CHAT;
                sendChatNotice = !waiting.chatNoticeSent;
                waiting.chatNoticeSent = true;
            } else if (screenBusy()) {
                step = Step::BUSY;
            } else {
                step = Step::ASK;
                ownerRid = waiting.ownerRid;
                command = waiting.command;
            }
        }
        switch (step) {
            case Step::GONE:
                clear();
                return;
            case Step::EXPIRED:
                drop(ActionReceipts::Outcome::CANCELLED, "expired", token);
                notify("The console command was not run: nobody answered in time.");
                return;
            case Step::INTERRUPTED:
                drop(ActionReceipts::Outcome::CANCELLED, "interrupted", token);
                notify("The console command was not run.");
                return;
            case Step::CHAT:
                if (sendChatNotice) {
                    notify("Cheat Mode wants to run a console command. Close the chat to see it and answer.");
                }
                return;
            case Step::ASK:
                break;
            default:
                return;
        }
        bool inDialog = false;
        if (!ask(token, epoch, question(npcName(ownerRid), command), inDialog)) {
            drop(ActionReceipts::Outcome::REFUSED, "confirm_unavailable", token);
            notify("The console command could not be shown, so it was not run.");
            return;
        }
        std::lock_guard lock(mutex);
        if (confirmation && confirmation->token == token) {
            confirmation->shown = true;
            confirmation->inDialog = inDialog;
            confirmation->answerBy = Clock::now() + ANSWER_WAIT;
            spdlog::info("cheat_console_question_shown message_id={} dialog={}", confirmation->messageId, inDialog);
        } else if (inDialog) {
            // Withdrawn while it was being shown; the token answers nothing.
            ConfirmationView::close(token, ConfirmationView::Kind::CONSOLE);
        }
    }

    bool CheatConsole::ask(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argText, bool& argInDialog) {
        // The CHIM dialog asks when it can own the screen; otherwise the game's box asks, so only one is ever shown.
        argInDialog = ConfirmationView::openConsole(argToken, argEpoch, argText, &CheatConsole::onViewAnswer);
        if (argInDialog) {
            return true;
        }
        auto* factory = RE::MessageDataFactoryManager::GetSingleton();
        const auto* strings = RE::InterfaceStrings::GetSingleton();
        const auto* creator = factory && strings ? factory->GetCreator<RE::MessageBoxData>(strings->messageBoxData) : nullptr;
        auto* box = creator ? creator->Create() : nullptr;
        if (!box) {
            spdlog::error("cheat_console_box_refused token={} reason=factory_unavailable", argToken);
            return false;
        }
        if (!box->buttonText.empty()) {
            // A box handed out with buttons already set is not the qualified one.
            creator->Destroy(box);
            spdlog::error("cheat_console_box_refused token={} reason=default_buttons", argToken);
            return false;
        }
        box->bodyText = RE::BSString(argText.c_str());
        box->buttonText.push_back(RE::BSString(BUTTON_CANCEL));
        box->buttonText.push_back(RE::BSString(BUTTON_RUN));
        box->callback = RE::BSTSmartPointer<RE::IMessageBoxCallback>(new ConsoleBoxCallback(argToken, argEpoch));
        RE::MessageBoxMenu::QueueMessage(box);
        return true;
    }

    void CheatConsole::onViewAnswer(std::uint64_t argToken, std::uint64_t argEpoch, bool argAccepted) {
        // Cancel, Escape, the close control and a Run that no longer counts all arrive as false.
        get().finish(argToken, argEpoch, argAccepted);
    }

    void CheatConsole::queueBoxAnswer(std::uint64_t argToken, std::uint64_t argEpoch, std::int32_t argButton) {
        // The box may answer from its own callback; the answer acts on the game thread only.
        ViewSupport::onGameThread([argToken, argEpoch, argButton]() { get().finish(argToken, argEpoch, argButton == BOX_RUN); });
    }

    void CheatConsole::finish(std::uint64_t argToken, std::uint64_t argEpoch, bool argRun) {
        // Only the shown question of the game still played may answer. Anything else changes nothing.
        std::optional<Confirmation> answered;
        {
            std::lock_guard lock(mutex);
            if (!confirmation || !confirmation->shown || confirmation->token != argToken || confirmation->session.localEpoch != argEpoch ||
                !LoadEpoch::matches(confirmation->session)) {
                spdlog::info("cheat_console_answer_ignored token={} reason=stale", argToken);
                return;
            }
            answered = std::move(confirmation);
            confirmation.reset();
        }
        if (!argRun) {
            // A hard cancel: nothing runs and no reply is asked for. Only the receipt tells the server.
            spdlog::info("cheat_console_cancelled message_id={} reason=player_cancel", answered->messageId);
            report(answered->receipt, ActionReceipts::Outcome::CANCELLED, "player_cancel");
            notify("Console command cancelled.");
            return;
        }
        run(answered->messageId, answered->session, answered->command, answered->receipt);
    }

    void CheatConsole::drop(ActionReceipts::Outcome argOutcome, const char* argReason, std::uint64_t argToken) {
        // Any thread. The command never runs; the dialog, when it was the one asking, is closed on the game thread.
        std::optional<ActionReceipt> receipt;
        std::uint64_t closeToken = 0;
        {
            std::lock_guard lock(mutex);
            if (!confirmation || (argToken != 0 && confirmation->token != argToken)) {
                return;
            }
            spdlog::info("cheat_console_cancelled message_id={} reason={}", confirmation->messageId, argReason);
            receipt = std::move(confirmation->receipt);
            closeToken = confirmation->shown && confirmation->inDialog ? confirmation->token : 0;
            confirmation.reset();
        }
        report(receipt, argOutcome, argReason);
        if (closeToken != 0) {
            ViewSupport::onGameThread([closeToken]() { ConfirmationView::close(closeToken, ConfirmationView::Kind::CONSOLE); });
        }
    }

    void CheatConsole::run(std::int64_t argMessageId, const LoadSession& argSession, const std::string& argCommand,
        const std::optional<ActionReceipt>& argReceipt) {
        // Game thread. A load since the action arrived runs nothing.
        if (!LoadEpoch::matches(argSession) || !ActorCondition::onMainThread()) {
            spdlog::info("cheat_console_rejected message_id={} reason=load", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().discard(*argReceipt);
            }
            return;
        }
        if (!execute(argCommand)) {
            spdlog::warn("cheat_console_failed message_id={} reason=script_unavailable", argMessageId);
            report(argReceipt, ActionReceipts::Outcome::FAILED, "helper_unavailable");
            return;
        }
        spdlog::info("cheat_console_run message_id={} command={}", argMessageId, argCommand);
        // The console compiler reports no result, so applied means the confirmed command was handed to it.
        report(argReceipt, ActionReceipts::Outcome::APPLIED, "command_run");
    }
}
