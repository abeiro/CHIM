// Cheat Mode console command: on a line the chat sent in Cheat Mode (dialogue.compliance "obey"), the plugin also
// offers cheat_console to a server that reports it. The server may then publish dialogue.action run_console_command
// with result.console_command, one Skyrim console command the model wrote. It is run on the game thread through the
// engine's console compiler, at most once, and only for the exact chain, NPC, load and connection the offer recorded.
// A later line, a load, a cancelled line or a replayed message runs nothing. A few commands that end or wreck the
// session (quitting, batch files, saving or loading, the menu and collision toggles) are refused here as well as on
// the server. Every command run, and every refusal, is logged. No receipt is posted; nothing is saved.

#pragma once

#include "core/LoadEpoch.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace chim {
    // Offers the Cheat Mode console flag on a Cheat Mode line and runs the one command published for it.
    class CheatConsole {
    public:
        // Health capability and the integer flag on a Cheat Mode line.
        static constexpr auto CAPABILITY = "cheat_console";
        // dialogue.action name and its result field.
        static constexpr auto ACTION = "run_console_command";
        static constexpr auto RESULT_FIELD = "console_command";
        // The most characters a command may have, as the server allows.
        static constexpr std::size_t MAX_LENGTH = 200;
        // Verbs never run, lower case: quit, batch files, save and load, and the menu and collision toggles.
        static constexpr std::array<std::string_view, 12> BLOCKED_VERBS{"qqq", "quitgame", "bat", "runbatchscript", "save", "load",
            "saveini", "reloadallini", "tm", "togglemenus", "tcl", "togglecollision"};

        // The one CheatConsole of the plugin.
        static CheatConsole& get();

        // Game thread: records the offer for this Cheat Mode line to argListener. True when the flag may be sent.
        bool offer(RE::Actor& argListener, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection);

        // Game thread: a direct line moved on. Drops an offer that is not this line. argConnection is set only while
        // this line still carries the flag.
        void noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection);

        // Any thread: the line was not queued, so its offer must not accept an action.
        void withdrawOffer(const std::string& argChainId);

        // API worker: a dialogue.action whose result.action is run_console_command.
        void onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload);

        // Any thread: a load or a new game drops the offer.
        void clear();

        // The command to run, or nothing when it is empty, too long, not one line or a blocked verb.
        static std::optional<std::string> acceptCommand(const std::string& argCommand);

    private:
        // The Cheat Mode line that carried the flag.
        struct Offer {
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            std::uint64_t connection = 0;
            std::optional<std::int64_t> acceptedMessageId;
        };

        CheatConsole() = default;

        // Game thread: rechecks the load, then hands the command to the console compiler.
        static void run(std::int64_t argMessageId, const LoadSession& argSession, const std::string& argCommand);

        std::mutex mutex;
        std::optional<Offer> capturedOffer;
    };
}
