# Versioning and deprecation

## What carries a version

| Thing | Form | Where | Status |
|---|---|---|---|
| An extension | SemVer `X.Y.Z[-pre]` | manifest `version`, the only version record | built |
| chevo extension API | SemVer | `ExtensionApi::VERSION`, checked against the manifest `api` range | built (1.15.0) |
| Game API | major + level, written `1.<level>` | script name `CHIM_API` (major 1), `CHIM_API.GetApiLevel()` | built (1.2) |
| C++ interface | struct version | `ChimApiV1`, later `ChimApiV2` | built (game API level 2) |
| Sync protocol | integer | `sync` field (1) | built (step 1) |
| `CHIMInteractExtensions` | integer | `GetApiVersion()` (1) | built |

The three an author meets (plugin `version`, chevo extension API, game API level) are explained in
one table in [README.md](README.md#version-numbers).

The manifest has no format number of its own. New fields arrive with a chevo API minor version, and
an extension that uses them raises its `api` range.

## chevo API versions

| Version | Adds | Status |
|---|---|---|
| 1.1.0 | `event_types` | built |
| 1.2.0 | Versioned server actions | built |
| 1.3.0 | `relationship.evaluation.context` | built |
| 1.4.0 | `dialogue.extension_comment` | built |
| 1.4.x | Step 1 adds sync, `requires.plugins`/`skse` and the worker reload. It shipped together with 1.5.0. | built |
| 1.5.0 | Step 2: every-turn hooks with `turnKind`, `core()`, `llm()`, `saveStore()`, `pages` and `page()`, `per_npc`, any SQL, `$schema`; refuses the unused manifest keys | built |
| 1.6.0 | Step 3: `game()`, `actions` in the manifest, `extension.action.completed`, `dialogue.unprompted.decide`, overrides | built |
| 1.7.0 | The step 2 items 1.5.0 left out (`core()->player()->summary()`, `tagEvent()` with `events()->tags()`, `withVoiceParams()`, `DialogueRequestPayload::skip()`), and for ports: `core()->relationship()->get()`, `core()->npcs()->list()` and `byName()`, `summary()` `equipped` and `naked` | built |
| 1.7.1 | The game's actor state facts (`SetActorState`, `POST extensions/actor-state`). Capability: `actor_state` | built |
| 1.7.2 | `relationship()->adjust()`/`setType()` toward the player, `core.action.completed`. Capabilities: `relationship_player_write`, `core_action_completed` | built |
| 1.8.0 | The port gaps: `withoutActions()`, `withEmotions()`, `withEnforcedActions()`, `withListener()`, `game()->say()` and `interrupt()` (`ext.say`, `ext.interrupt`), `tts()`, NPC profile fields, later action results, `cooldown_scope`, `withProviderParams()`, `relationship.changed`, `playthrough.copied`, `playthrough.deleted`, interval workers with `wakeWorker()`, services, `content.lore`, the sync answer's `removed` | built |
| 1.8.1 | `content.bios`; memories owned by the extension that adds them, recalled only while it is enabled | built |
| 1.8.2 | The author kit: `new`, dev-mode `link` and `unlink` (source `dev`, capability `dev_links`), `ExtensionTestCase` | built |
| 1.9.0 | Custom web pages: the manifest `web` folder served at `/ui/ext/<id>/web/`, page `url` and `frame` (`none`, `nav`, `shell`), reserved page ids `web` and `assets`, `ExtensionWebRequest`, `window.chimExtension`, the `new --with web` part. Capability: `web_pages` | built |
| 1.9.1 | Manifest `image` (a picture on Server Plugins, served at `/api/v1/extensions/<id>/image`) | built |
| 1.9.2 | Game problems with plugin folders saved for Server Plugins (`POST extensions/sync/problem`); refused folders remembered by hash, not uploaded every launch; a refused downgrade keeps the newer copy running; the settings form for plugin pages (`components/extension-settings.twig`, `assets/extension-settings.js`); `pack` runs `php -l`; `help`; scaffold `homepage`/`image` stubs, `build.ps1 -Compile`/`-Zip`. Capability: `extension_problems` | built |
| 1.10.0 | `withForcedEmotion()` and `withForcedListener()` on `dialogue.context.sections`, also for comment and extension turns ([server-api.md](server-api.md#forced-emotion-and-listener)); `provides` lists of event types, actions and workers taken from their objects when left out; `permissions` optional and ignored; `provides.response_fields` ignored; `pack`/`link` hook warnings; `dialogue.listener.resolved` deprecated; the scaffold writes one page. Capabilities: `forced_reply_fields`, `derived_provides`, `optional_permissions`, `hook_check` | built |
| 1.10.1 | The `wobble` and `muffle` voice parameters of `TtsTextPayload::withVoiceParams()`, built into the ffmpeg chain for every TTS driver ([server-api.md](server-api.md#small-hook-additions-built-api-170)). Capability: `voice_effects` | built |
| 1.11.0 | No such release: the version went from 1.10.1 to 1.12.0 | — |
| 1.12.0 | The game bridges old CHIM plugins needed: `game()->giveLetter()` (`ext.letter`); routes called from an extension's own SKSE plugin (`POST extensions/route`, `ExtensionRoute::fromGame()`); the player's live state (`player_state` prompt section) and `core()->recordEvent()` with the player; comments while the player fights (`in_combat`); `extension.comment.completed` with each comment's result (`POST extensions/comment-result`); `isChild` in `npcs()->get()`. Capabilities: `give_letter`, `game_route_bridge`, `player_state`, `comment_in_combat`, `comment_result`, `npc_is_child` | built |
| 1.13.0 | `game()->startTurn()` for an NPC is a full turn on the player-turn pipeline (normal length, offered actions, every dialogue hook, Rechat unless `'rechat' => false`; options `as_player` and `rechat`); `game()->director()`, a Director scene among up to six NPCs ([server-api.md](server-api.md#full-turns-and-director-scenes)). Capabilities: `full_turn`, `director_scene` | built |
| 1.14.0 | What old CHIM plugins read: manifest `suggests`, the `secret` setting type, `core()->memories()->list()`, persistent workers (worker `kind`), the deferred `dialogue.line.spoken` hook, a location's town and hold (`world()->location()` and the `place` of a `location` event) and `world()->nearbyActors()`. Older servers refuse `suggests`, the `secret` type and the worker `kind`. Capabilities: `suggests`, `secret_settings`, `memory_list`, `persistent_workers`, `dialogue_line_spoken`, `location_place`, `nearby_actors` | built |
| 1.15.0 | `isEssential` in `core()->npcs()->get()`, from the `is_essential` flag the game sends in `npc.add`. Capability: `npc_is_essential` | built |

Refusing `llm_drivers`, `tts_drivers`, `prompt_templates`, `editable_entities` and `per_profile` in
1.5.0 is a deliberate exception to "minor versions only add": those keys never did anything. A
manifest that has them gets a clear error naming the key.

## Game API levels

| Level | Adds | Status |
|---|---|---|
| 1.0 | Step 3: `CHIM_API`, its mod events and the step 3 pushes | built |
| 1.1 | `GetHostilesNearPlayer`, `IsInputCaptured`, `CHIM_LineSpoken`, `CHIM_MenuOpened`, `CHIM_MenuClosed`, `CHIM_ExtensionRemoved`, the C++ API `ChimApiV1`, and handling of the chevo API 1.8 pushes `ext.say` and `ext.interrupt` | built |
| 1.2 | The game halves of chevo API 1.12 to 1.15: `RequestCommentInCombat`, comment results (`CHIM_ExtensionCommentResult`, `extensions/comment-result`), the player in `SetActorState`, `ChimApiV1::requestCommentEx` and `callRoute`, the pushes `ext.letter` and `ext.director`, full `ext.turn` turns, `in_combat` on `ext.comment`, and `is_essential` in `npc.add`. `ext.turn` `as_player` and `line` are checked as 1,000 characters, the server's rule (they were 1,024 bytes before) | built |

## Ranges

Built: chevo's `VersionConstraint`.

| Form | Meaning |
|---|---|
| `*` | Any version |
| `1.2.3` or `=1.2.3` | Exactly |
| `>=1.2`, `>1.2`, `<=1.2`, `<1.2` | Comparisons |
| `^1.2` | `>=1.2.0 <2.0.0`. `^0.3` is `<0.4.0`. |
| `~1.2.3` | `>=1.2.3 <1.3.0` |
| `A B` or `A, B` | Both |
| `A \|\| B` | Either |

- Missing parts count as 0, so `1.3` is `1.3.0`.
- Pre-release suffixes compare as PHP's `version_compare()` does. Use only `-alpha.N`, `-beta.N`
  and `-rc.N`.
- A range is at most 200 characters.

## Rules

**chevo API.** A minor version only adds hooks, fields or services. A break needs a new major. An
extension whose `api` range excludes the running version is `incompatible` and not loaded.

**Game API.**

- The major is in the script name. A breaking change means a new script `CHIM_API2` and a new
  `ChimApiV2`. The old ones keep working for at least two CHIM releases after that.
- The level goes up by 1 in each release that adds functions or mod events. Within a major, nothing
  is removed and no signature or meaning changes.
- `chim.dll` reports only a level it implements fully.

**Extensions.** A new version may change anything, as long as its migrations and `upgrade()` move
the data. A version lower than the installed one is a downgrade ([sync.md](sync.md#transitions)).

## Deprecation

- `dialogue.listener.resolved` is deprecated since chevo API 1.10 and removed in API 2. It still
  runs; chevo logs one warning when it builds the registry. Use `withForcedListener()`
  ([server-api.md](server-api.md#forced-emotion-and-listener)).
- `permissions` and `provides.response_fields` are accepted and ignored since API 1.10.
- Old Papyrus calls stay as aliases of `CHIM_API` ([game-api.md](game-api.md#aliases-and-deprecation)).
  Each logs one warning per load, naming the new call.
- An alias is removed no sooner than game API 2. The removal release is written in the alias table
  before it happens.
- Extensions copied into chevo's `extensions/` by hand (`manual`) and bundled ones keep working.
  They are not synced.
- Old CHIM `Data/CHIM/server-plugins/*.dwpkg` packages and old `ext/` folders are not read by
  CHIM 4. Port them ([porting.md](porting.md)).

## Where the spec lives

This folder is the source of truth for the plugin format. chevo's `extensions/README.md` and
`extensions/CREATING_AN_EXTENSION.md` stay the detailed reference for built server parts. Both
repositories are private for now; anyone with DwemerDistro can read chevo's copies at
`/opt/chevo/extensions/` inside its WSL distro. When a
change ships, its PR updates both places and changes the matching "later" marks here to "built".
