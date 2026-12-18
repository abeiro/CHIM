# Plugin API changelog

The plugin API version is chim's `PluginApi::VERSION`, which `plugin.json` `"api"` ranges match.
From 2.0.0 the version changes once per planned release, never per change.

## 2.1.0

More plugin power without PHP. Plugins made for 2.0 keep working unchanged.

### Added

- `event_types.<name>.text_template`: Markdown the server writes as the event's `text` when the game
  sends none. It may use the declared fields, the declared roles and `{{player}}`; any other
  placeholder refuses the manifest. `text` stays required for a type without a template.
- `content.prompt_fragments`: up to 8 Markdown files shown as prompt sections after a core section,
  each with optional `when` rules (the content action rules, without the cooldown). At most 1,200
  characters of one plugin's fragments go into one prompt. Each fragment is listed under Plugins in
  the Prompts Manager, where the user can change or reset its wording.
- Capabilities `event_text_templates` and `prompt_fragments`.
- Plugin drafts the CHIM 4 assistant builds: `/api/v1/plugins/drafts` routes to create a content-only
  draft, write `plugin.json` and `assets/*.json|*.md`, check it, enable or disable it in place (source
  `studio`, shown as **Assistant draft**), export it as a mod-manager zip and delete it
  ([author-kit.md](author-kit.md#build-a-plugin-with-the-assistant)). Capability `plugin_drafts`.
- `drafts` is a reserved plugin id.
- `content.narrators`: ship up to 8 private narrators, `{"narrators": [{"id", "name", "personality",
  "background", "style", "voice", "profile"}]}`. Each is added to a playthrough at its next load, and the
  player can select, edit or retire it. Disabling the plugin retires them until it is enabled again;
  uninstall with delete-data retires them for good. See [layout.md](layout.md).
- Content actions: optional `on_rechat: true` also offers the action on Rechat follow-ups, with the same
  switch, rules and cooldown, run through `OnChimAction` as on a player's line. Default `false`, so
  existing actions are unchanged. See [actions.md](actions.md).
- `core()->memories()->remove($memoryId)` deletes a memory your plugin added and returns false for any
  other memory.
- Capabilities `content_narrators`, `rechat_content_actions` and `memory_remove`.
- Hooks for chim's own happenings: deferred `memory.recorded`, `diary.published`,
  `relationship.settled` and `npc.plan.finished`; filters `speech.transcript` (fix or drop a
  transcript), `dialogue.reply.checked` (read the validated reply, change only your own extra answer
  fields) and `tts.voice` (pick the reply voice). Capabilities `core_happenings` and `game_events`.
- Manifest field `game_events`: the game sends `CHIM_MemoryAdded`, `CHIM_DiaryWritten`,
  `CHIM_RelationshipSettled` and `CHIM_PlanFinished` while an enabled plugin lists them (game API
  level 3). C++ listeners of those plugins get them as `MOD_EVENT` pushes.
- `content.scripts` and `content.triggers`: ship up to 50 saved NPC scripts, `{"scripts": [{"name",
  "description", "params", "program"}]}`, and up to 20 triggers that start them, `{"triggers":
  [{"script", "event", "filter", "args", "cooldown_minutes", "once"}]}`, in the assistant's
  `npc_script_save` and `npc_trigger_add` formats. Scripts are saved as `<plugin id>.<name>`. Triggers
  are added to each playthrough when the plugin is enabled or a save loads, and count toward the trigger
  caps. The player can see and remove them; disabling the plugin hides them until it is enabled again.
  See [layout.md](layout.md). Capability `content_scripts`.
- More trigger events, for `content.triggers` and the assistant's `npc_trigger_add` alike: `event`
  (`{"type", "where", "actor"}`) fires on any context event type, core or `plugin.<id>.<name>`, with
  payload field filters; `memory`, `diary`, `relationship` and `script_finished` fire on chim's own
  happenings, so one script can start another when it ends. An argument can take a value of the
  event with a `"{{field}}"` placeholder. Capability `trigger_events`.
- `content.asks`: questions a plugin ships without PHP, each a Markdown prompt with `{{name}}`
  placeholders. A `talk` ask is answered by a chat connector (an `llm_connector` setting, or the
  Global dialogue connector); a `decide` ask by CHIM's decision model, with a fallback. 12 asks a
  minute per plugin. Capability `content_asks`.
- Papyrus `CHIM_API.CallRoute` (answer: mod event `CHIM_RouteAnswered`) and `CHIM_API.Ask` (answer:
  `CHIM_AskAnswered`), game API level 4. They share the C++ `callRoute` code and its 16-call limit.
- C++ `ChimApiV2` fields (level 4): `findNearbyActor`, `clearActorStateForAll`, the Interact action
  functions, the argument and setting readers, and `ask`.
- Game route `POST /api/v1/plugins/ask`.
- NPC script nodes for plugin-level powers, in shipped and assistant scripts alike: `decide` (a decision
  model picks an option into a variable), `ask` (a short model answer), `remember` (a memory for an NPC),
  `event` (records `npc.action`, `player.action` or a plugin event type), `narrate` (a narrator line) and
  `state` (an actor state fact). Per script: 4 model calls, 8 memories, 8 events. Capability `script_powers`.
- Draft routes `POST /api/v1/plugins/drafts/<id>/from-library` (copies the assistant's saved NPC
  scripts and triggers into the draft's `content.scripts` and `content.triggers`, with the scripts
  they need) and `/to-library` (saves a draft's scripts as the assistant's own), so "make my tavern
  brawl a plugin" is one assistant step
  ([author-kit.md](author-kit.md#build-a-plugin-with-the-assistant)).

### Fixed

- A plugin's `content.triggers` on its own event type are added in the same request that enables or
  installs it, instead of being skipped until the next save load.
- A plugin event the server refuses after `CHIM_API.SendContextEvent` returned `True` is logged as a
  warning `plugin_event_refused plugin=<id>` with the reason. `True` means sent, not stored.
- A memory an NPC script's `remember` node stores now fires `memory.recorded` (source `script`) and
  `memory` triggers. A `memory` trigger does not hear memories its own script stored.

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
