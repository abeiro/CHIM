// Cheat Mode console command: on a line the chat sent in Cheat Mode (dialogue.compliance "obey"), the plugin also
// offers cheat_console to a server that reports it. The server may then publish dialogue.action run_console_command
// with result.console_command, one Skyrim console command the model wrote. It is accepted at most once, and only for
// the exact chain, NPC, load and connection the offer recorded. A few commands that end or wreck the session
// (quitting, batch files, saving or loading, the menu and collision toggles) are refused here as well as on the
// server. Every other command is not run until the player confirms it: the exact command is shown in the CHIM
// confirmation dialog (Run / Cancel), or in the game's message box when the dialog cannot own the screen.
// Cancel, a new line, push-to-talk, a cancelled reply, an interrupted dialog, no answer in time or a load runs
// nothing and asks for no reply. A server that marked the action with action_receipt hears the outcome:
// applied (command_run), refused (binding_mismatch, superseded, command_refused, confirm_unavailable) or cancelled
// (player_cancel, new_line, push_to_talk, interrupted, expired, replaced). Every command run, and every refusal, is
// logged. Nothing is saved.

#pragma once

#include "core/LoadEpoch.h"
#include "features/dialogue/ActionReceipts.h"

#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace chim {
    // Offers the Cheat Mode console flag on a Cheat Mode line and runs the one command published for it once
    // the player confirmed it.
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
        // How long an accepted command may wait for the screen (the chat closed, no menu or pause) before it is
        // dropped, and how long a shown question waits for its answer.
        static constexpr auto SHOW_WAIT = std::chrono::seconds(60);
        static constexpr auto ANSWER_WAIT = std::chrono::seconds(60);
        // Message box buttons, in order. Cancel comes first so the resting choice runs nothing.
        static constexpr std::int32_t BOX_CANCEL = 0;
        static constexpr std::int32_t BOX_RUN = 1;

        // The one CheatConsole of the plugin.
        static CheatConsole& get();

        // Game thread: records the offer for this Cheat Mode line to argListener. True when the flag may be sent.
        bool offer(RE::Actor& argListener, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection);

        // Game thread: a direct line moved on, or the player cancelled the reply (empty argChainId). Drops an offer
        // that is not this line, and cancels a command of another chain that still waits for the player with
        // argReason (new_line, player_cancel or push_to_talk). argConnection is set only while this line still
        // carries the flag.
        void noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection, const char* argReason = "new_line");

        // Any thread: the line was not queued, so its offer must not accept an action.
        void withdrawOffer(const std::string& argChainId);

        // API worker: a dialogue.action whose result.action is run_console_command. argReceipt is the report the
        // server asked for, when it marked the action; every outcome of this message settles it exactly once.
        void onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
            std::optional<ActionReceipt> argReceipt);

        // Game thread, after each player update: shows a waiting question once the screen is free, and drops one
        // that waited too long or lost its dialog. Returns at once when none waits.
        void onPlayerUpdate();

        // Any thread: a load or a new game drops the offer and a waiting question. Nothing is run or reported.
        void clear();

        // The command to run, or nothing when it is not a consoleLine or its verb is blocked.
        static std::optional<std::string> acceptCommand(const std::string& argCommand);

        // The trimmed command, or nothing when it is empty, longer than MAX_LENGTH or not one printable line. Any
        // verb passes; the distro assistant uses this check alone.
        static std::optional<std::string> consoleLine(const std::string& argCommand);

        // Game thread: hands one command to the engine's console compiler with no selected reference, as if typed in
        // the console. No confirmation and no verb check. False when the console script could not be created.
        static bool execute(const std::string& argCommand);

        // The question shown to the player: who asks, then the exact command on its own line.
        static std::string question(const std::string& argNpcName, const std::string& argCommand);

        // Any thread: the message box's button index. Moved to the game thread before it acts.
        void queueBoxAnswer(std::uint64_t argToken, std::uint64_t argEpoch, std::int32_t argButton);

    private:
        using Clock = std::chrono::steady_clock;

        // The Cheat Mode line that carried the flag.
        struct Offer {
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            std::uint64_t connection = 0;
            std::optional<std::int64_t> acceptedMessageId;
        };

        // An accepted command waiting for the player's answer.
        struct Confirmation {
            std::int64_t messageId = 0;
            LoadSession session;
            std::string chainId;
            std::string ownerRid;
            std::string command;
            std::optional<ActionReceipt> receipt;
            std::uint64_t token = 0;
            bool shown = false;
            bool inDialog = false;
            bool chatNoticeSent = false;
            Clock::time_point showBy{};
            Clock::time_point answerBy{};
        };

        CheatConsole() = default;

        // ConfirmationView's answer, on the game thread.
        static void onViewAnswer(std::uint64_t argToken, std::uint64_t argEpoch, bool argAccepted);

        // Game thread: ends the question of argToken. Runs the command only when argRun is true and the question
        // is still the current one of the game being played; otherwise reports cancelled (player_cancel).
        void finish(std::uint64_t argToken, std::uint64_t argEpoch, bool argRun);

        // Any thread: ends the waiting question, if any, without running it. Posts argOutcome / argReason when the
        // server asked for a receipt and closes its dialog on the game thread. argToken 0 ends whichever waits.
        void drop(ActionReceipts::Outcome argOutcome, const char* argReason, std::uint64_t argToken = 0);

        // Game thread: rechecks the load, then hands the command to the console compiler. Reports applied.
        static void run(std::int64_t argMessageId, const LoadSession& argSession, const std::string& argCommand,
            const std::optional<ActionReceipt>& argReceipt);

        // Game thread: shows argText in ConfirmationView, else in the game's message box. False when neither could
        // be shown. argInDialog tells which one asks.
        static bool ask(std::uint64_t argToken, std::uint64_t argEpoch, const std::string& argText, bool& argInDialog);

        std::mutex mutex;
        std::optional<Offer> capturedOffer;
        std::optional<Confirmation> confirmation;
        std::uint64_t nextToken = 0;
    };
}
