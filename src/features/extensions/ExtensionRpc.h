// Server-to-game pushes of plugin server halves (docs/extensions/game-api.md, "Wire messages"). chevo's GameBridge
// sends them as RPC calls on the game socket; each is checked here and handed to its owner:
//   ext.notify     one HUD line, optionally also a system line in CHIM's chat
//   ext.comment    one unprompted line, as CHIM_API.RequestComment (in_combat lets it through a fight)
//   ext.turn       a waiting extension turn, asked for once the floor is free (ExtensionTurns)
//   ext.director   a waiting extension Director scene, started once the floor is free (ExtensionTurns)
//   ext.letter     a readable letter for the player, by the courier or by hand (BglLetterNotes)
//   ext.mod_event  the mod event CHIM_Ext_<snake>_<name> to Papyrus
//   ext.override   BeginOverride or EndOverride for a scene (NpcOverrides)
//   ext.action     an extension action run in game (ExtensionActions)
//   ext.say        one fixed line for an NPC or the narrator, on the speech queue (SpeakerManager)
//   ext.interrupt  stops the speech of everyone, the narrator or one NPC and drops their waiting lines
// Every call names its load (playthrough_id, session_id), its extension_id and its request_id. A call for a load the
// game no longer plays is answered not_in_game; any other well-formed call is answered {"accepted": true} at once and
// its work runs on the owner's own path.

#pragma once

#include "core/LoadEpoch.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>

namespace chim {
    // Registers the ext.* RPC methods and reads the fields every push shares.
    class ExtensionRpc {
    public:
        static constexpr auto NOTIFY_METHOD = "ext.notify";
        static constexpr auto COMMENT_METHOD = "ext.comment";
        static constexpr auto TURN_METHOD = "ext.turn";
        static constexpr auto MOD_EVENT_METHOD = "ext.mod_event";
        static constexpr auto OVERRIDE_METHOD = "ext.override";
        static constexpr auto ACTION_METHOD = "ext.action";
        static constexpr auto SAY_METHOD = "ext.say";
        static constexpr auto INTERRUPT_METHOD = "ext.interrupt";
        static constexpr auto DIRECTOR_METHOD = "ext.director";
        static constexpr auto LETTER_METHOD = "ext.letter";

        // The fields every push carries, checked against the ready load.
        struct Push {
            LoadSession session;
            std::string extensionId;
            std::string requestId;
        };

        // Plugin load, before the socket starts: adds the methods to RpcDispatcher.
        static void install();

        // Game thread: the loaded actor an actor reference names ({"plugin", "refid"}, plugin "" with the full rid for
        // a runtime actor, as BGL calls name actors), or nullptr.
        static RE::Actor* actorOf(const nlohmann::json& argReference);
    };
}
