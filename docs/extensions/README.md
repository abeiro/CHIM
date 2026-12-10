# CHIM 4 plugins (extensions)

Status: **steps 1 to 3 are built** (chevo extension API 1.7.2); step 4 is planned. It follows the
owner's CHIM 4 plugin plan of 2026-12-09. Each feature is marked **built** (with the chevo
extension API version that has it) or **planned** (with the build step that adds it).

A CHIM 4 plugin is a normal Skyrim mod with two halves:

- **Game half (optional):** an ESP, Papyrus scripts or an SKSE DLL that talk to `chim.dll`.
- **Server half:** a full chevo PHP extension in a loose folder. CHIM uploads it to the server and
  installs it on connect.

chevo calls the server half an **extension**. In chevo, "plugin" means an ESP or ESM. This spec uses
"plugin" for the whole mod and "extension" for the server half.

## What a plugin can do

| Area | What it gives | Status |
|---|---|---|
| Install from the mod | Loose folder in `Data/SKSE/Plugins/CHIM/Extensions/<id>/`, uploaded, migrated and enabled on connect | built (step 1) |
| Hooks | 22 hooks: prompt sections, prompt messages, reply data, game events, TTS text, saves, action results | built (API 1.5): every AI turn with `turnKind`; step 3 hooks (API 1.6); `core.action.completed` (API 1.7.2) |
| Own data | Own tables, key/value store, per-NPC data that follows saves | built (API 1.5), with any SQL and the save-aware store |
| UI pages | Pages in chevo's page shell, served assets, settings dialog | built (API 1.5, step 2) |
| Routes and workers | HTTP routes under `/api/v1/ext/<id>/` and background workers | built (API 1.0) |
| AI actions | Actions NPCs pick in dialogue, run on the server | built (API 1.2) |
| Actions in game | Papyrus callback, confirmation, cooldowns, availability, a follow-up line | built (API 1.6, step 3) |
| Read and write core data | Party, playthrough, events, location, NPCs; record events, thoughts, memories, relationships | built (API 1.5; `player()->summary()` and `tagEvent()` in 1.7.0; relationship writes toward the player in 1.7.2), except the party `order` |
| LLM calls | `llm()->chat()` with the user's connectors | built (API 1.5, step 2) |
| Talk to the game | HUD lines, comments, full dialogue turns, mod events, Papyrus actions | built (API 1.6, step 3) |
| Unprompted speech | Claim or skip idle lines, Rechat, narration and core comments | built (API 1.6, step 3) |
| Game API | `CHIM_API` Papyrus, mod events, a C++ API for DLLs | `CHIM_API` and mod events built (step 3); C++ API, `ext.say`/`ext.interrupt` and the level 1 events built (game API level 1) |

## Build steps

The plan builds in four steps. "Planned (step N)" in these documents refers to them. Version 1 is
all four steps.

| Step | Name | Contents |
|---|---|---|
| 1 | Install from the mod | Folder scan and sync, upload, install, migrations, enable, worker reload, health `extensions` map, `pack` command |
| 2 | Full power | Any SQL, UI pages, the Extensions page with a log tab, served assets, the save-aware store, hooks on every AI turn, core read and write helpers, `llm()`, `per_npc`, manifest checks |
| 3 | Talk to the game | Server-to-game push, `startTurn`, `CHIM_API`, mod events, actions with Papyrus callbacks, confirmation, overrides, unprompted-speech control |
| 4 | Extras | C++ API, author kit (scaffold, dev mode), the full sample, ports |

## Quick start

1. Pick an id: lowercase words joined by hyphens, for example `my-mod`.
2. Make the folder `Data/SKSE/Plugins/CHIM/Extensions/my-mod/` in your mod ([layout.md](layout.md)).
3. Write `extension.json` ([manifest.md](manifest.md)):

   ```json
   {
     "id": "my-mod",
     "name": "My Mod for CHIM",
     "version": "1.0.0",
     "api": "^1.4",
     "entry": "MyMod\\MyModExtension",
     "autoload": {"psr-4": {"MyMod\\": "src/"}},
     "hooks": ["dialogue.context.sections"],
     "provides": {"context_sections": ["my_mod_state"]}
   }
   ```

4. Write the entry class in `src/MyModExtension.php` ([server-api.md](server-api.md)):

   ```php
   <?php
   declare(strict_types=1);

   namespace MyMod;

   use Chevo\Managers\ExtensionManager\Api\ExtensionInterface;
   use Chevo\Managers\ExtensionManager\Api\ExtensionRegistrar;
   use Chevo\Managers\ExtensionManager\Api\Payload\ContextSectionsPayload;

   final class MyModExtension implements ExtensionInterface
   {
       public function register(ExtensionRegistrar $registrar): void
       {
           $registrar->filter('dialogue.context.sections', static function (ContextSectionsPayload $context): ContextSectionsPayload {
               return $context->withExtensionSection('my_mod_state', ['The moons are full tonight.'], 'world');
           });
       }
   }
   ```

5. Ship the mod. No checksum file is needed: CHIM hashes the folder itself. CHIM uploads and enables the extension on the next connect ([sync.md](sync.md)).

The [cookbook](cookbook/README.md) has five complete recipes. [examples/shrine-blessings](examples/shrine-blessings/README.md)
is a full two-half plugin.

## Documents

| Document | Contents | Main readers |
|---|---|---|
| [layout.md](layout.md) | Mod layout, extension folder, limits, MO2 notes, merged folders | authors, CHIM_4, chevo |
| [manifest.md](manifest.md) | `extension.json`, every field, built and new | authors, chevo |
| [extension.schema.json](extension.schema.json) | JSON Schema of the manifest | tools, authors |
| [server-api.md](server-api.md) | Hooks, payloads and every `ExtensionContext` service | authors, chevo |
| [core-events.md](core-events.md) | Core event types and payloads | authors, chevo |
| [game-api.md](game-api.md) | `CHIM_API` Papyrus, mod events, C++ API, aliases | authors, CHIM_4 |
| [CHIM_API.psc](CHIM_API.psc), [CHIM_API.h](CHIM_API.h) | Reference script (built, step 3) and header (built, game API level 1) | authors, CHIM_4 |
| [ui-pages.md](ui-pages.md) | Plugin pages, assets, settings UI, the Extensions page | authors, chevo |
| [sync.md](sync.md) | Install lifecycle and wire protocol | CHIM_4, chevo |
| [versioning.md](versioning.md) | Versions, ranges, deprecation | everyone |
| [author-kit.md](author-kit.md) | Scaffold, dev mode, logs, testing, IDE stubs | authors |
| [cookbook/](cookbook/README.md) | Five recipes | authors |
| [porting.md](porting.md) | Old CHIM to CHIM 4 mapping, notes per add-on | authors |
| [examples/shrine-blessings/](examples/shrine-blessings/README.md) | One full two-half sample (docs only, not built) | authors |

## Rules that hold everywhere

- **Trusted code.** An extension is PHP running inside chevo with full trust, like the old
  HerikaServer `ext/` folders. Security is out of scope.
- **Mod-only install.** Users install plugins only as Skyrim mods. A plugin found in the game is
  installed and enabled automatically.
- **Full sync.** An extension that came from a mod and is no longer in the game is disabled. Its
  data is kept until the user deletes it.
- **Sticky off.** A sync never re-enables an extension the user disabled or chevo auto-disabled.
- **Unknown manifest fields are refused,** so typos fail loudly.
- **One id, one folder.** The folder name equals the manifest `id`.

## Replaces

This spec replaces the shared CHIM 4 + CHIM Turbo `.chimext` spec merged in CHIM_4#101. There is no
zip format, data layer, `rules.json` or Turbo pack. The calls in
[../mod-integration.md](../mod-integration.md) keep working and become aliases of `CHIM_API`
([game-api.md](game-api.md#aliases-and-deprecation)).
