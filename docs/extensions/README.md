# CHIM extensions

Status: **frozen spec, not yet implemented.** Manifest schema 1, game API 1 (level 0; level 1
signatures fixed), data API 1.0 and 1.1, sync protocol 1. Frozen 2026-12-09. This folder is the source of truth for CHIM 4
(`chim.dll` with the chevo server) and CHIM Turbo (`CHIMTurbo.dll` with its local worker).

An extension lets a Skyrim mod teach CHIM about itself: new events NPCs remember, comments they
make, prompt text, actions they can take, live state, lore and NPC bios. One file works on both
products.

## Quick start for authors

1. Pick an id: lowercase words joined by hyphens, at most 31 characters, for example `my-mod`.
2. Write `extension.json` ([manifest.md](manifest.md)):

   ```json
   {
     "schema": 1,
     "id": "my-mod",
     "name": "My Mod for CHIM",
     "version": "1.0.0",
     "api": { "game": "^1.0", "data": "^1.0" },
     "runs_on": ["chevo", "turbo"],
     "settings": {
       "include_door_opened": { "type": "boolean", "default": true, "label": "NPCs remember doors" }
     }
   }
   ```

3. Add data files in `data/` ([data-layer.md](data-layer.md)), for example `data/events.json`:

   ```json
   [{ "name": "door_opened", "description": "The player opened a sealed door.", "roles": ["opener"] }]
   ```

4. Call the game API from your Papyrus ([game-api.md](game-api.md)):

   ```papyrus
   Actor[] actors = new Actor[1]
   actors[0] = Game.GetPlayer()
   String[] roles = new String[1]
   roles[0] = "opener"
   CHIM_API.SendContextEvent("ext.my-mod.door_opened", actors, roles, "{\"text\":\"The player opened the sealed door.\"}")
   ```

5. Zip `extension.json` and `data/` as `my-mod.chimext` ([package.md](package.md)).
6. Ship it in your mod at `SKSE/Plugins/CHIM/Extensions/my-mod.chimext`. Do not ship `CHIM_API.pex`.

CHIM 4 uploads and enables it on the next connect ([sync.md](sync.md)). CHIM Turbo reads it
directly.

A complete example is in [examples/ostim-scenes/](examples/ostim-scenes/README.md).

## Documents

| Document | Contents | Main readers |
|---|---|---|
| [package.md](package.md) | `.chimext` location, zip rules, layout, limits | authors, all hosts |
| [manifest.md](manifest.md) | `extension.json` schema 1, every field | authors, all hosts |
| [extension.schema.json](extension.schema.json) | JSON Schema of the manifest, used by parity checks and the author kit | tools |
| [data-layer.md](data-layer.md) | `data/` files, data API 1.0 and 1.1 | authors, chevo, Turbo |
| [game-api.md](game-api.md) | `CHIM_API` Papyrus, mod events, aliases | authors, CHIM_4, Turbo |
| [CHIM_API.psc](CHIM_API.psc) | Reference script, level 0 | CHIM_4, Turbo |
| [cpp-api.md](cpp-api.md) | `CHIM_API.h` function table over SKSE messaging | DLL authors, CHIM_4, Turbo |
| [CHIM_API.h](CHIM_API.h) | Reference header | CHIM_4, Turbo |
| [push.md](push.md) | Server-to-game push, RPC methods | chevo, CHIM_4, Turbo |
| [sync.md](sync.md) | Sync on connect: HTTP, chunks, states, ledger, MO2 profiles | chevo, CHIM_4 |
| [versioning.md](versioning.md) | Versions, ranges, deprecation, parity check | everyone |

## Where things run

| Layer | Folder | CHIM 4 | CHIM Turbo |
|---|---|---|---|
| Data | `data/` | yes (chevo core adapter) | yes |
| PHP code | `chevo/` | yes | ignored |
| Turbo pack | `turbo/` | ignored | yes |
| Game API | `CHIM_API` | `chim.dll` | `CHIMTurbo.dll` |

## Rules that hold everywhere

- One archive per extension, named `<id>.chimext`. One version, in the manifest.
- Extensions are trusted. They install and enable automatically. Security is out of scope.
- CHIM 4 always does a **full sync**: an extension missing from the game is disabled on the server,
  data kept. This holds on every server, local or shared.
- Unknown fields are refused, so typos fail loudly.
- An extension can only touch its own names: its event types, comments, actions, state keys and
  mod events.

## Replaces

Once implemented, this spec supersedes the extension calls in
[../mod-integration.md](../mod-integration.md). Those calls stay as aliases
([game-api.md](game-api.md#old-calls-kept-as-aliases)).
