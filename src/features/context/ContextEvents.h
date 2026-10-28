// DLL side of the server ContextManager: reports what happens in the game (location changes,
// ambient dialogue, weapon actions) with POST /api/v1/context/event, so NPCs can take it into
// account when they talk.

#pragma once

#include "net/ApiClient.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <set>
#include <string>

namespace chim {
    // Builds and sends context events. Every public method runs on the game's main thread, because
    // it reads engine objects; only the finished JSON goes to the API worker.
    class ContextEvents {
    public:
        static constexpr auto EVENT_PATH = "/api/v1/context/event";
        // Longest dialogue line sent; the request body limit is 64 KB.
        static constexpr std::size_t MAX_TEXT_LENGTH = 4000;
        // How often the subtitles are checked. A line stays on screen for seconds, so none is missed.
        static constexpr auto SUBTITLE_POLL = std::chrono::milliseconds(250);
        // Value of SubtitleInfo::pad04 that the plugin will set on subtitles it shows for its own AI
        // lines, so they are not reported back as ambient dialogue.
        static constexpr std::uint32_t AI_SUBTITLE_MARK = 0xABCD;

        // The player entered argLocation. Sends a location event with its name, rid and the cell.
        static void onPlayerLocationChanged(RE::BGSLocation* argLocation);

        // Starts the thread that asks the game thread to check the subtitles every SUBTITLE_POLL.
        // Called once from the plugin entry point; the thread lives for the whole process.
        static void startSubtitleWatch();

        // Reads the subtitles on screen (game thread) and sends ambient_dialogue once for each new
        // line of a managed NPC within [Context] ListenDistance of the player.
        static void scanSubtitles();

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

        // Speaker rid + text of the subtitles seen in the previous scan. A line is sent when it first
        // appears; once it leaves the screen, the same line said again later is sent again. Only the
        // game thread uses it.
        static inline std::set<std::string> subtitlesOnScreen;
    };
}
