// The [Npcs] ChoiceKey box: for the placed NPC under the crosshair it reads the player's saved
// activation choice for this playthrough, shows it in the game's own message box with the NPC's
// readiness in this game, and saves the button the player picks (Automatic, Always enabled or
// Excluded). Each step is fenced to the same load session and the same live actor.

#pragma once

#include "core/LoadEpoch.h"
#include "features/npcs/NpcActivation.h"

#include <cstdint>
#include <optional>
#include <string>

namespace chim {
    // One choice at a time, from key press to the server's answer. All state is kept on the game
    // thread; the box and the network only queue game-thread tasks with plain data.
    class NpcActivationChoice {
    public:
        // The game where the message box answers were qualified (as for ConfirmedTrading).
        static constexpr REL::Version BOX_RUNTIME{1, 6, 1170, 0};
        // The box's buttons, in this order; any other answer counts as Cancel.
        static constexpr std::int32_t ANSWER_AUTOMATIC = 0;
        static constexpr std::int32_t ANSWER_ALWAYS = 1;
        static constexpr std::int32_t ANSWER_EXCLUDED = 2;

        // [Npcs] ChoiceKey on the game thread, with the actor under the crosshair (nullptr for none). An
        // actor created during play (FF) is refused with a notice, as no lasting choice can belong to it.
        static void open(RE::Actor* argActor);

        // Any thread: the box with argToken was answered with button argButton. Only queues a game-thread task.
        static void queueAnswer(std::uint64_t argToken, std::int32_t argButton);

    private:
        // How far the open choice has come.
        enum class Stage {
            READING,  // the saved choice is being read
            SHOWN,    // the box waits for the player
            WRITING,  // the picked value is being saved
        };

        // The open choice: which actor, in which session, and what the read answered.
        struct Pending {
            std::uint64_t             token = 0;
            Stage                     stage = Stage::READING;
            LoadSession               session;
            RE::ObjectRefHandle       handle;
            RE::FormID                formId = 0;
            NpcActivation::ActorKey   key;
            std::string               name;
            NpcActivation::Witness    witness;
            NpcActivation::Preference saved = NpcActivation::Preference::AUTOMATIC;
            // The choice was uncertain when the key was pressed, so a matching read resumes discovery.
            bool                      resumeDiscovery = false;
        };

        // Game thread: the read for argToken answered. Shows the box while the choice, session and actor still match.
        static void onRead(std::uint64_t argToken, const NpcActivation::ReadResult& argResult);

        // Game thread: the player picked argButton in the box of argToken. Saves it, unless it is Cancel,
        // the value already saved, or the session or actor changed.
        static void onAnswer(std::uint64_t argToken, std::int32_t argButton);

        // Game thread: the write for argToken answered. Tells the player and, after a saved change, lets
        // registration catch up for the live actor.
        static void onWritten(std::uint64_t argToken, NpcActivation::Preference argPrevious, NpcActivation::Preference argValue,
            const NpcActivation::WriteResult& argResult);

        // The actor argPending was opened for, counted, only while its handle still names that same placed
        // reference and the actor is alive, enabled and loaded; empty otherwise.
        static RE::NiPointer<RE::Actor> liveActor(const Pending& argPending);

        // Queues the four-button box with argBody. Returns false when the game's box factory is not usable.
        static bool showBox(const std::string& argBody, std::uint64_t argToken);

        // The player-facing name of argValue.
        static const char* label(NpcActivation::Preference argValue);

        // Game thread only.
        static inline std::optional<Pending> pending;
        static inline std::uint64_t          lastToken = 0;
    };
}
