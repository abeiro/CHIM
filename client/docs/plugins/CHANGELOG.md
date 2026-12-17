# Plugin API changelog

The plugin API version is chim's `PluginApi::VERSION`, which `plugin.json` `"api"` ranges match.
From 2.0.0 the version changes once per planned release, never per change.

## 2.1.0

Game API 2, level 3. Additive: plugins made for 2.0 keep working.

### Added

- `content.asks`: questions a plugin ships without PHP, each a Markdown prompt with `{{name}}`
  placeholders. A `talk` ask is answered by a chat connector (an `llm_connector` setting, or the
  Global dialogue connector); a `decide` ask by CHIM's decision model, with a fallback. 12 asks a
  minute per plugin.
- Papyrus `CHIM_API.CallRoute` (answer: mod event `CHIM_RouteAnswered`) and `CHIM_API.Ask` (answer:
  `CHIM_AskAnswered`). They share the C++ `callRoute` code and its 16-call limit.
- C++ `ChimApiV2` fields: `findNearbyActor`, `clearActorStateForAll`, the Interact action functions,
  the argument and setting readers, and `ask`.
- Game route `POST /api/v1/plugins/ask`.

## 2.0.0

The first release of plugin API 2, with game API 2 level 0. It replaces plugin API 1.x ("extensions",
1.0 to 1.15) with one way per job. A plugin made for 1.x must be ported; chim refuses it with reason
`built_for_older_plugin_api`.

### Renamed

| 1.x | 2.0 |
|---|---|
| "Extension" | "Plugin", everywhere: classes, routes, hooks, tables, CLI, Papyrus and docs |
| `extension.json`, `Data/SKSE/Plugins/CHIM/Extensions/<id>/` | `plugin.json`, `Data/CHIM/Plugins/<id>/` |
| `Chim\Managers\ExtensionManager\Api\Extension*` | `Chim\Managers\PluginManager\Api\Plugin*` |
| Server namespace `Chevo\…`, URL `/chevo/` | `Chim\…`, `/chim/` (the `Chim\` prefix stays reserved for the server) |
| `bin/extensions.php`, `ExtensionTestCase` | `bin/plugins.php`, `PluginTestCase` |
| Own tables `ext_<snake>_*` | `plugin_<snake>_*` (chim renames installed tables) |
| Event types `ext.<id>.<name>` | `plugin.<id>.<name>` |
| Routes `/api/v1/ext/<id>/…`, pages `/ui/ext/<id>/…` | `/api/v1/plugin/<id>/…`, `/ui/plugin/<id>/…` |
| `requires.plugins` | `requires.game_files` |
| `context()->store()` | `context()->globalStore()` |
| Hook `extension.action.completed` | `plugin.action.completed` |
| Papyrus `GetExtensionStatus`, `GetExtensionVersion`, `IsExtensionEnabled`, `GetExtensionSetting` | `GetPluginStatus`, `GetPluginVersion`, `IsPluginEnabled`, `GetPluginSetting` |
| Papyrus `RegisterAction`, `UnregisterAction`, `IsActionPending`, `CompleteAction`, event `OnCHIMInteractAction` | `RegisterInteractAction`, `UnregisterInteractAction`, `IsInteractActionPending`, `CompleteInteractAction`, `OnChimInteractAction` |
| Mod events `CHIM_ExtensionsReady`, `CHIM_ExtensionRemoved`, `CHIM_Ext_<snake>_<name>` | `CHIM_PluginsReady`, `CHIM_PluginRemoved`, `CHIM_Plugin_<snake>_<name>` |
| C++ `ChimApiV1` (message `CHIA`) | `ChimApiV2` (message `CHI2`) |
| `CHIM_Functions.getPluginVersion()` | `getChimVersion()` |

### Replaced

| 1.x | 2.0 |
|---|---|
| `game()->comment()`, `UnpromptedDecisionPayload::claim()` | `game()->startTurn(…, ['length' => 'short'])` |
| `startTurn($npc, $text, 'player line')` | `startTurn($npc, $text, ['as_player' => 'player line'])` |
| Papyrus `RequestComment`, `RequestCommentInCombat`; C++ `requestComment(Ex)`; hook `dialogue.extension_comment` | `CHIM_API.RequestTurn` / C++ `requestTurn`, answered in `plugin.turn.requested` |
| `extension.comment.completed`, `CHIM_ExtensionCommentResult` | `plugin.turn.completed`, `CHIM_PluginTurnResult` |
| `contextSection(ContextSectionProvider)`, `provides.context_sections` | `promptSection()` |
| `withForcedListener('Name')` | `withForcedListener($characterId)` |
| `ActionProvider::chosen()`, `VersionedActionProvider` | One `ActionProvider` with `declaration()` and `execute()` |
| `pages[]`, Twig `ui/` pages, `registrar->page()`, frame `nav`, `web` field | One `page` served from `web/`, frame `shell` or `none` |
| `provides`, `permissions` | Gone; names come from `actions`, `workers` and `event_types` |
| Required `include_<event>` setting | Added by chim |

### Removed

- Hooks `api.request`, `api.response`, `dialogue.reply.parsed`, `dialogue.listener.resolved`,
  `app.boot`, `npc.registered`, `relationship.changed` and `relationship.evaluation.context`. No hook
  turns line streaming off any more. 19 hooks remain.
- `per_npc` settings, `setting($name, $characterId)` and the `npc-settings` route.
- `provides.entities` and `database()->entityManager()`.
- `RegisterDialogueAction` and `OnCHIMDialogueAction`; the `CHIMInteractExtensions` script; the
  `CHIM_Functions` aliases `sendContextEvent`, `requestExtensionComment`, `setMouthBusy`, `isMouthBusy`.

### Added

- `requires.game_api_level`, checked by the game.
- `saveStore()` reads return the default before a save is loaded.
- `plugin.turn.completed` for every turn, and `turnId` on `dialogue.reply.completed`.
- The game reports turns it ended itself, so `plugin.turn.completed` arrives at once.
- Game state files moved out of MO2's overwrite folder into the SKSE log folder.
