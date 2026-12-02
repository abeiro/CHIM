// Cheat Mode console command. See CheatConsole.h. The command goes to the engine's own console compiler
// (RE::Script::CompileAndRun with no selected reference), so it behaves as if typed in the console.

#include "features/dialogue/CheatConsole.h"

#include "features/connection/ServerHandshake.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <memory>

namespace chim {
    namespace {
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
    }

    CheatConsole& CheatConsole::get() {
        // One instance for the process. The offer is not saved.
        static CheatConsole instance;
        return instance;
    }

    std::optional<std::string> CheatConsole::acceptCommand(const std::string& argCommand) {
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
        const auto verb = verbOf(command);
        if (verb.empty() || std::find(BLOCKED_VERBS.begin(), BLOCKED_VERBS.end(), verb) != BLOCKED_VERBS.end()) {
            return std::nullopt;
        }
        return command;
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

    void CheatConsole::noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection) {
        // A new line without the flag, or another chain, ends the offer. A command already queued still runs.
        std::lock_guard lock(mutex);
        const bool same = capturedOffer && argConnection && capturedOffer->chainId == argChainId && capturedOffer->connection == *argConnection;
        if (!same) {
            capturedOffer.reset();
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
        std::lock_guard lock(mutex);
        capturedOffer.reset();
    }

    void CheatConsole::onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload) {
        // The action must name the chain and NPC the Cheat Mode line offered it to, on this load and connection,
        // and is taken once. A continuation's payload is never ours.
        const auto result = argPayload.value("result", nlohmann::json::object());
        const auto chainId = text(argPayload, "chain_id");
        const auto owner = text(result, "owner_rid");
        const auto command = acceptCommand(text(result, RESULT_FIELD));
        const auto connection = ServerHandshake::get().cheatConsoleGeneration();
        if (result.contains("rechat_parent_request_id") || chainId.empty() || owner.empty()) {
            spdlog::info("cheat_console_rejected message_id={} reason=binding_mismatch", argMessageId);
            return;
        }
        if (!command) {
            spdlog::info("cheat_console_rejected message_id={} reason=command_refused", argMessageId);
            return;
        }
        bool replay = false;
        bool accepted = false;
        {
            std::lock_guard lock(mutex);
            if (capturedOffer && capturedOffer->acceptedMessageId && *capturedOffer->acceptedMessageId == argMessageId) {
                replay = true;
            } else if (connection && capturedOffer && !capturedOffer->acceptedMessageId && capturedOffer->chainId == chainId &&
                       capturedOffer->ownerRid == owner && capturedOffer->connection == *connection && capturedOffer->session == argSession) {
                capturedOffer->acceptedMessageId = argMessageId;
                accepted = true;
            }
        }
        if (replay) {
            spdlog::info("cheat_console_replay message_id={}", argMessageId);
            return;
        }
        if (!accepted) {
            spdlog::info("cheat_console_rejected message_id={} reason=superseded", argMessageId);
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::warn("cheat_console_rejected message_id={} reason=helper_unavailable", argMessageId);
            return;
        }
        GameTask::add(tasks, [argMessageId, session = argSession, cmd = *command]() { run(argMessageId, session, cmd); });
    }

    void CheatConsole::run(std::int64_t argMessageId, const LoadSession& argSession, const std::string& argCommand) {
        // Game thread. A load since the action arrived runs nothing.
        if (!LoadEpoch::matches(argSession) || !ActorCondition::onMainThread()) {
            spdlog::info("cheat_console_rejected message_id={} reason=load", argMessageId);
            return;
        }
        const auto factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::Script>();
        const auto created = factory ? factory->Create() : nullptr;
        auto* script = created ? created->As<RE::Script>() : nullptr;
        if (!script) {
            spdlog::warn("cheat_console_failed message_id={} reason=script_unavailable", argMessageId);
            return;
        }
        // The form is the engine's temporary console script; it is deleted once the command has run.
        const std::unique_ptr<RE::Script> owned(script);
        owned->SetCommand(argCommand);
        owned->CompileAndRun(nullptr);
        spdlog::info("cheat_console_run message_id={} command={}", argMessageId, argCommand);
    }
}
