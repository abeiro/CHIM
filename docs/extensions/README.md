# CHIM 4 plugins (extensions)

Status: **all four steps are built** (chevo extension API 1.15.0, game API level 2). It follows the
owner's CHIM 4 plugin plan of 2026-12-09. Each feature is marked **built** (with the chevo
extension API version that has it) or **later** (not in version 1).

## Modders: read these 3

1. This page's [Quick start](#quick-start).
2. [manifest.md](manifest.md): every `extension.json` field.
3. [author-kit.md](author-kit.md): the scaffold, dev mode, logs, testing and
   [publishing](author-kit.md#publish-your-plugin).

Then pick a [cookbook](cookbook/README.md) recipe or [server-api.md](server-api.md) for the calls
you need. You can skip [sync.md](sync.md), the wire messages in [game-api.md](game-api.md) and the
hash format in [layout.md](layout.md): CHIM and chevo handle those.

These docs and chevo are private for now. chevo's own reference (`extensions/README.md`) is
readable at `/opt/chevo/extensions/` inside the DwemerDistro WSL distro (`DwemerAI4Skyrim3`).

A CHIM 4 plugin is a normal Skyrim mod with two halves:

- **Game half (optional):** an ESP, Papyrus scripts or an SKSE DLL that talk to `chim.dll`.
- **Server half:** a full chevo PHP extension in a loose folder. CHIM uploads it to the server and
  installs it on connect.

chevo calls the server half an **extension**. In chevo, "plugin" means an ESP or ESM. This spec uses
"plugin" for the whole mod and "extension" for the server half.

## What a plugin can do

| Area | What it gives | Status |
|---|---|---|
| Install from the mod | Loose folder in `Data/SKSE/Plugins/CHIM/Extensions/<id>/`, uploaded, migrated and enabled on connect; problems the game finds show on Server Plugins | built (step 1); problems and plain HUD lines (API 1.9.2) |
| Lighter manifest | `provides` lists of actions, event types and workers are taken from their objects; `permissions` is optional and ignored | built (API 1.10) |
| Hooks | 27 hooks: prompt sections, prompt messages, reply data, game events, heard lines, TTS text, saves, action and comment results, relationship changes, playthrough copies and deletes | built (API 1.5): every AI turn with `turnKind`; step 3 hooks (API 1.6); `core.action.completed` (API 1.7.2); `relationship.changed`, `playthrough.copied`, `playthrough.deleted` (API 1.8.0); `dialogue.listener.resolved` deprecated (API 1.10); `extension.comment.completed` (API 1.12); `dialogue.line.spoken` (API 1.14) |
| Prompt switches | Hide core or extension actions for one turn, add emotion words, ask for an action; send the player's line to another NPC; force the reply's emotion and listener while lines keep streaming | built (API 1.8.0); forced emotion and listener (API 1.10) |
| Own data | Own tables, key/value store, per-NPC data that follows saves; secret settings kept on the server | built (API 1.5), with any SQL and the save-aware store; `secret` settings (API 1.14) |
| UI pages | One page per plugin, opened from its Server Plugins card: chevo's page shell or fully custom pages (own HTML, CSS, JS and PHP) from a `web` folder; served assets; a settings form | built (API 1.5, step 2); custom web pages (API 1.9.0); settings form (API 1.9.2) |
| Routes and workers | HTTP routes under `/api/v1/ext/<id>/` and background workers | built (API 1.0); interval workers and `wakeWorker()` (API 1.8.0); routes called from the plugin's own DLL (API 1.12); persistent workers (API 1.14) |
| Services | One extension offers an object; another that `requires` or `suggests` it uses it | built (API 1.8.0); `suggests` (API 1.14) |
| Content files | Oghma lore articles and NPC biographies shipped as JSON | built (API 1.8.0 lore, 1.8.1 biographies) |
| AI actions | Actions NPCs pick in dialogue, run on the server | built (API 1.2) |
| Actions in game | Papyrus callback, confirmation, cooldowns, availability, a follow-up line | built (API 1.6, step 3); `cooldown_scope` and later results (API 1.8.0) |
| Read and write core data | Party, playthrough, events, location, NPCs; record events, thoughts, memories, relationships | built (API 1.5; `player()->summary()` and `tagEvent()` in 1.7.0; relationship writes toward the player in 1.7.2; NPC profile fields in 1.8.0; extension-owned memories in 1.8.1; the player's live state, `recordEvent()` with the player and `isChild` in 1.12; memory lists, a location's town and hold and `nearbyActors()` in 1.14; `isEssential` in 1.15), except the party `order` |
| LLM and TTS calls | `llm()->chat()` and `tts()->synthesize()` with the user's connectors | built (`llm()` API 1.5, `tts()` API 1.8.0) |
| Talk to the game | HUD lines, comments, full dialogue turns, Director scenes, letters, mod events, Papyrus actions, fixed voiced lines, interrupts | built (API 1.6, step 3); `say()` and `interrupt()` (API 1.8.0); `giveLetter()` and comments in combat (API 1.12); full turns and `director()` (API 1.13) |
| Unprompted speech | Claim or skip idle lines, Rechat, narration and core comments | built (API 1.6, step 3) |
| Game API | `CHIM_API` Papyrus, mod events, a C++ API for DLLs | `CHIM_API` and mod events built (step 3); C++ API, `ext.say`/`ext.interrupt` and the level 1 events built (game API level 1); comment results, combat comments, route calls, letters, extension Director scenes and full turns (game API level 2) |
| Author kit | Scaffold, dev mode, PHPUnit base class, a full sample, `build.ps1` with Papyrus compile and release zip | built (API 1.8.2); scaffold `--with web` (API 1.9.0); `pack` runs `php -l`, `help`, `build.ps1 -Compile`/`-Zip` (API 1.9.2); `pack`/`link` hook warnings, a one-page scaffold (API 1.10) |

## Version numbers

Three numbers matter to a plugin author:

| Number | What it is | Where to read it | What you write |
|---|---|---|---|
| Plugin `version` | Your own release, such as `1.2.0` | Your manifest `version` | Raise it for every release. Match your GitHub tag. |
| chevo extension API | What the server offers (now 1.15.0) | `ExtensionApi::VERSION`; health `extension_api.version` | The manifest `api` range, such as `^1.14.0`: the lowest version whose features you use ([versioning.md](versioning.md#chevo-api-versions)). A server outside the range does not load the plugin. |
| Game API level | What `chim.dll` offers (now level 2) | `CHIM_API.GetApiLevel()` in Papyrus | Nothing in the manifest. Check it in your Papyrus before you call a newer function. |

`CHIM_API.GetApiVersion()` is the game API major (1). It changes only with a new script name. The
`CHIMInteractExtensions` script has its own `GetApiVersion()` (also 1). Details:
[versioning.md](versioning.md).

## Build steps

The plan built in four steps. "Step N" in these documents refers to them. Version 1 is all four
steps, and all four are built.

| Step | Name | Contents |
|---|---|---|
| 1 | Install from the mod | Folder scan and sync, upload, install, migrations, enable, worker reload, health `extensions` map, `pack` command |
| 2 | Full power | Any SQL, UI pages, the Server Plugins page, served assets, the save-aware store, hooks on every AI turn, core read and write helpers, `llm()`, `per_npc`, manifest checks |
| 3 | Talk to the game | Server-to-game push, `startTurn`, `CHIM_API`, mod events, actions with Papyrus callbacks, confirmation, overrides, unprompted-speech control |
| 4 | Extras | C++ API, author kit (scaffold, dev mode, tests), the full sample, ports, and the port gaps closed in API 1.8.0 and 1.8.1 |

## Later (not in version 1)

Seed memories in the manifest, a `try` command and a hook trace in the author kit, plugin pages in
the in-game browser, a relationship tier label, the NPC's in-game AI task, a game API call for a
later action result, and custom hooks between extensions.

## Quick start

A server-only plugin needs no ESP. If you add one, its only master is `Skyrim.esm`, never
`CHIM.esp`.

1. Pick an id: lowercase words joined by hyphens, for example `my-mod`.
2. Let chevo write a working skeleton. Open the DwemerDistro WSL distro and run
   `new` ([author-kit.md](author-kit.md#scaffold)):

   ```text
   wsl -d DwemerAI4Skyrim3
   php /opt/chevo/bin/extensions.php new my-mod --with section,page /mnt/c/Mods
   ```

   The target folder (`/mnt/c/Mods` is `C:\Mods`) must exist. Or make
   `Data/SKSE/Plugins/CHIM/Extensions/my-mod/` in your mod by hand ([layout.md](layout.md)).
3. Edit `extension.json` ([manifest.md](manifest.md)). The smallest one:

   ```json
   {
     "id": "my-mod",
     "name": "My Mod for CHIM",
     "version": "1.0.0",
     "homepage": "https://github.com/<you>/my-mod",
     "api": "^1.9.2",
     "entry": "MyMod\\MyModExtension",
     "autoload": {"psr-4": {"MyMod\\": "src/"}},
     "hooks": ["dialogue.context.sections"],
     "provides": {"context_sections": ["my_mod_state"]}
   }
   ```

   Set `api` to the lowest version whose features you use ([version numbers](#version-numbers)).
   No `permissions` are needed: plugins are trusted.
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

5. Try it without packing: `php /opt/chevo/bin/extensions.php link /mnt/c/Mods/my-mod/SKSE/Plugins/CHIM/Extensions/my-mod`
   ([dev mode](author-kit.md#dev-mode)). Open Settings > Server Plugins in chevo: the card says
   Enabled, and **Open** shows your page. Talk to an NPC.
6. Ship the mod. No checksum file is needed: CHIM hashes the folder itself, then uploads and enables
   the extension on the next connect ([sync.md](sync.md)). To list it in the plugin browser, see
   [Publish your plugin](author-kit.md#publish-your-plugin).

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
| [CHIM_API.psc](CHIM_API.psc), [CHIM_API.h](CHIM_API.h) | Reference script (built, step 3) and header (built, game API level 2) | authors, CHIM_4 |
| [ui-pages.md](ui-pages.md) | Plugin pages, custom web pages, assets, the settings form, the Server Plugins page | authors, chevo |
| [sync.md](sync.md) | Install lifecycle and wire protocol | CHIM_4, chevo |
| [versioning.md](versioning.md) | Versions, ranges, deprecation | everyone |
| [author-kit.md](author-kit.md) | Scaffold, dev mode, logs, testing, IDE support, publishing | authors |
| [cookbook/](cookbook/README.md) | Five recipes | authors |
| [porting.md](porting.md) | Old CHIM to CHIM 4 mapping, notes per add-on | authors |
| [examples/shrine-blessings/](examples/shrine-blessings/README.md) | One full two-half sample, built from the scaffold | authors |

## Rules that hold everywhere

- **Trusted code.** An extension is PHP running inside chevo with full trust, like the old
  HerikaServer `ext/` folders. Security is out of scope.
- **Mod-only install.** Users install plugins only as Skyrim mods. A plugin found in the game is
  installed and enabled automatically.
- **Full sync.** An extension that came from a mod and is no longer in the game is disabled. Its
  data is kept until the user uninstalls it with "also delete its data". The game sends `CHIM_ExtensionRemoved` so the game half
  can clean up (API 1.8.0, game API level 1).
- **Sticky off.** A sync never re-enables an extension the user disabled or chevo auto-disabled.
- **Unknown manifest fields are refused,** so typos fail loudly.
- **One id, one folder.** The folder name equals the manifest `id`.

## Replaces

This spec replaces the shared CHIM 4 + CHIM Turbo `.chimext` spec merged in CHIM_4#101. There is no
zip format, data layer, `rules.json` or Turbo pack. The calls in
[../mod-integration.md](../mod-integration.md) keep working and become aliases of `CHIM_API`
([game-api.md](game-api.md#aliases-and-deprecation)).
