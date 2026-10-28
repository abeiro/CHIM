// DLL side of the server ContextManager: reports what happens in the game (location changes,
// ambient dialogue, weapon actions) with POST /api/v1/context/event, so NPCs can take it into
// account when they talk.

#pragma once

#include "net/ApiClient.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <initializer_list>
#include <string>

namespace chim {
    // Builds and sends context events. Every public method runs on the game's main thread, because
    // it reads engine objects; only the finished JSON goes to the API worker.
    class ContextEvents {
    public:
        static constexpr auto EVENT_PATH = "/api/v1/context/event";
        // Longest dialogue line sent; the request body limit is 64 KB.
        static constexpr std::size_t MAX_TEXT_LENGTH = 4000;

        // The player entered argLocation. Sends a location event with its name, rid and the cell.
        static void onPlayerLocationChanged(RE::BGSLocation* argLocation);

        // argSpeaker started a dialogue line. Sends ambient_dialogue with the line's text when the
        // speaker is an NPC the plugin manages.
        static void onTopicInfoBegin(RE::TESObjectREFR* argSpeaker, RE::FormID argTopicInfoId);

        // argActor finished drawing (argDrawn) or sheathing a weapon. Sends player.action for the
        // player and npc.action for managed NPCs.
        static void onWeaponAction(RE::Actor* argActor, RE::TESForm* argWeapon, bool argDrawn);

        // Real-world time in milliseconds since 1970, sent as gametm.
        static std::int64_t currentGametm();

    private:
        // One actor taking part in an event and its role (speaker, actor, target, ...).
        struct Character {
            RE::Actor*  actor;
            const char* role;
        };

        // Adds the common fields and queues the event. Skipped until the server knows which save is
        // played, because events are only accepted for the playthrough it follows.
        static void send(const char* argEventType, std::initializer_list<Character> argCharacters, nlohmann::json argPayload);

        // The player's followers loaded near the player, as [{rid}].
        static nlohmann::json party();

        // API worker: logs the answer and, from the game thread, registers the actors the server did
        // not know (unresolved_references), so it can link them to the event.
        static void onRecorded(const ApiResponse& argResponse);
    };
}
