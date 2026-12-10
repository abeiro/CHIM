# Sample: Shrine Blessings (two halves)

Status: **docs only, not built.** It uses planned APIs (chevo extension API 1.6, `CHIM_API`
level 0). It shows how every part of a plugin fits together.

## What it does

1. The player prays at a vanilla shrine. The Papyrus half sends `ext.shrine-blessings.prayed` and
   asks the nearest NPC for a comment.
2. The server half stores the prayer in its own table and writes the comment's prompt.
3. Every NPC prompt shows recent blessings in a `recent_blessings` section.
4. An NPC may choose `GrantBlessing`. The player confirms it, Papyrus casts the blessing, and the NPC
   says one line about it.
5. A Blessings page in chevo lists them. Loading an older save removes blessings from the future.

## Files

The folder mirrors the mod's `Data` folder:

| File | Half | Shows |
|---|---|---|
| `ShrineBlessings.esp` (not included) | game | The records listed below |
| [Scripts/Source/ShrineBlessingsChim.psc](Scripts/Source/ShrineBlessingsChim.psc) | game | `SendContextEvent`, `RequestComment`, `OnChimAction`, `CompleteRequest`, `CHIM_ExtensionsReady`, `IsExtensionEnabled` |
| [extension.json](SKSE/Plugins/CHIM/Extensions/shrine-blessings/extension.json) | server | Manifest with event types, settings, actions, pages and `requires.plugins` |
| [src/ShrineBlessingsExtension.php](SKSE/Plugins/CHIM/Extensions/shrine-blessings/src/ShrineBlessingsExtension.php) | server | Entry class: deferred event, comment filter, prompt section, action follow-up, save rewind, route, page data |
| [src/GrantBlessingAction.php](SKSE/Plugins/CHIM/Extensions/shrine-blessings/src/GrantBlessingAction.php) | server | A versioned action whose outcome data goes to Papyrus |
| [migrations/0001_create_log.sql](SKSE/Plugins/CHIM/Extensions/shrine-blessings/migrations/0001_create_log.sql) and [.down.sql](SKSE/Plugins/CHIM/Extensions/shrine-blessings/migrations/0001_create_log.down.sql) | server | Own table, with a down migration so downgrades work |
| [ui/blessings.twig](SKSE/Plugins/CHIM/Extensions/shrine-blessings/ui/blessings.twig) | server | A page in chevo's shell |
| [assets/blessings.css](SKSE/Plugins/CHIM/Extensions/shrine-blessings/assets/blessings.css) | server | A served asset |
| [checksums.sha256](SKSE/Plugins/CHIM/Extensions/shrine-blessings/checksums.sha256) | server | Written by the PowerShell in [author-kit.md](../../author-kit.md#checksums) |

## The ESP

Make `ShrineBlessings.esp` in the Creation Kit:

- **Quest** `ShrineBlessingsQuest`, Start Game Enabled, FormID ending `000D62` (the script finds it
  with `GetFormFromFile(0x00000D62, "ShrineBlessings.esp")`; change both together).
- **Alias** 0, the player, with the script `ShrineBlessingsChim`.
- **FormList** `ShrineBlessingsEffects` (script property `BlessingEffects`): the vanilla shrine blessing
  magic effects.
- **FormList** `ShrineBlessingsSpells` (script property `BlessingSpells`): the vanilla shrine blessing
  spells, in the same order.
- Fill the script's `DeityNames` property in the same order, for example `Akatosh`, `Arkay`,
  `Dibella`, `Julianos`, `Kynareth`, `Mara`, `Stendarr`, `Talos`, `Zenithar`.

## Install

1. Compile `ShrineBlessingsChim.psc` against [CHIM_API.psc](../../CHIM_API.psc). Do not ship
   `CHIM_API.pex`.
2. Put `ShrineBlessings.esp`, `Scripts/ShrineBlessingsChim.pex` and the
   `SKSE/Plugins/CHIM/Extensions/shrine-blessings/` folder in one mod.
3. Write `checksums.sha256` again after any change to the extension folder.
4. Start the game. CHIM uploads and enables the extension on connect.

## Try it

- Pray at a shrine with a follower nearby. The follower comments.
- Ask the follower for a blessing. Confirm it. The blessing is cast and the follower says a line.
- Open Settings → Plugins → Blessings in chevo.
- Load an earlier save and open the page again. Later blessings are gone.
