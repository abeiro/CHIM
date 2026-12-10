// Server-to-game pushes of plugin server halves (docs/extensions/server-api.md, "Talk to the game"). chevo's
// GameService sends them as RPC calls on the game socket; each is checked here and handed to its owner:
//   ext.notify     one HUD line, optionally also a system line in CHIM's chat
//   ext.comment    one unprompted line, as CHIM_API.RequestComment
//   ext.mod_event  the mod event CHIM_Ext_<snake>_<name> to Papyrus
//   ext.override   BeginOverride or EndOverride for a scene (NpcOverrides)
//   ext.action     an extension action run in game (ExtensionActions)
// ext.turn is not a game call: server-started turns reach the game as ordinary dialogue messages.

#pragma once

namespace chim {
    // Registers the ext.* RPC methods.
    class ExtensionRpc {
    public:
        static constexpr auto NOTIFY_METHOD = "ext.notify";
        static constexpr auto COMMENT_METHOD = "ext.comment";
        static constexpr auto MOD_EVENT_METHOD = "ext.mod_event";
        static constexpr auto OVERRIDE_METHOD = "ext.override";
        static constexpr auto ACTION_METHOD = "ext.action";

        // Plugin load, before the socket starts: adds the methods to RpcDispatcher.
        static void install();
    };
}
