# Porting from old CHIM

Old CHIM add-ons had a Papyrus half calling `AIAgentFunctions` and a HerikaServer `ext/<name>/`
folder of magic PHP files that changed core globals. CHIM 4 replaces both:

- Papyrus calls `CHIM_API` ([game-api.md](game-api.md)). The older `CHIM_Functions` and
  `CHIMInteractExtensions` names still work as aliases.
- PHP becomes a chevo extension: one entry class that registers hooks and uses `ExtensionContext`
  ([server-api.md](server-api.md)).
- The server half ships in the mod and installs itself ([sync.md](sync.md)). Self-updaters,
  `.dwpkg` packages and "copy this into WSL" steps go away.

Expect the PHP side to be a rewrite of the glue. Domain logic (rules, data, prompt text) usually
moves across unchanged.

## Old patterns and the API 1.8 calls

API 1.8.0 to 1.8.2 closed the gaps found porting the old add-ons. The common cases:

| Old pattern | CHIM 4 (API) |
|---|---|
| Edit `FUNC_LIST` or the action enum to hide core or own actions this turn | `ContextSectionsPayload::withoutActions(['give_item_to', 'Hug'])` (1.8.0) |
| `FORCE_MOOD`, `EMOTEMOODS` to allow extra moods | `withEmotions(['flirty'])` (1.8.0) |
| `PATCH_PROMPT_ENFORCE_ACTIONS = true` | `withEnforcedActions()` (1.8.0). Turning core's setting off has no equivalent. |
| A fixed line pushed through `responselog` (`rolecommand\|…`, `DebugNotification`) | `game()->say($speaker, $text)` (1.8.0): voiced, no LLM. `notify()` for a HUD line. |
| Deleting pending `responselog` rows to stop queued speech | `game()->interrupt($target)` (1.8.0) |
| Own TTS call with a stored key | `tts()->synthesize()` (1.8.0) |
| TTS sampling settings per line | `tts.text` `withProviderParams()` (1.8.0) |
| Rewrite who answers the player | `dialogue.request.received` `withListener($rid)` (1.8.0) |
| `COOLDOWNMAP` shared by every NPC | `cooldown_seconds` with `cooldown_scope: "all"` (1.8.0) |
| An action result that arrives in stages | Later results to `extensions/action-result`, `firstResult` (1.8.0) |
| Reading `core_npc_master` profile columns | `core()->npcs()->get()` profile fields (1.8.0) |
| Polling relationship values for changes | `relationship.changed` (1.8.0) |
| Cleanup on a deleted save | `playthrough.deleted` (1.8.0) |
| Cron or `sleep` loops | Worker with `interval_seconds`; `wakeWorker()` from a route (1.8.0) |
| `require_once` of another add-on's PHP | `provides.services` with `service()` and `requires` (1.8.0) |
| Oghma CSV or SQL seeding | `content.lore` (1.8.0) |
| Biography CSV packs or profile writes | `content.bios` (1.8.1); the user's own text wins |
| Inserting into `memory_summary` | `core()->memories()->add()` (1.5); owned by the extension since 1.8.1 |
| Cleanup before the mod is removed | `CHIM_ExtensionRemoved` mod event (game API level 1) |
| Self-made scaffolds and test harnesses | `bin/extensions.php new`, `link`, `ExtensionTestCase` (1.8.2) |

## Old patterns and the API 1.12 to 1.15 calls

The 2026-12-10 port check of every old add-on found twelve more gaps. chevo API 1.12 to 1.15 and game
API level 2 close them:

| Old pattern | CHIM 4 (API) |
|---|---|
| `requestMessage` for a full answer: normal length, actions offered, Rechat | `game()->startTurn($npc, $instruction, ['as_player' => …, 'rechat' => …])` is a full turn (1.13) |
| A scene among several NPCs (Twitch director) | `game()->director($instruction, [$npcA, $npcB])` (1.13) |
| Talking to a sibling add-on only when it is installed | Manifest `suggests`; `service()` returns null when it is missing (1.14) |
| Hidden player state in `infoaction` strings, own player-state prompt text | `SetActorState` with the player, the `player_state` prompt section; `core()->recordEvent()` with `CoreService::PLAYER` (1.12) |
| Writing a readable note or BGL letter | `game()->giveLetter()` (1.12) |
| A DLL with its own HTTP client calling its own PHP | `ChimApiV1::callRoute` to the extension's routes; `ExtensionRoute::fromGame()` (1.12, level 2) |
| A cry or comment while the player fights | `RequestCommentInCombat`, or `comment()` with `['in_combat' => true]` (1.12, level 2) |
| Trying the next follower when a comment was not spoken | `CHIM_ExtensionCommentResult`, `ChimApiV1::requestCommentEx`, or `extension.comment.completed` on the server (1.12, level 2) |
| Child checks on an NPC's race | `isChild` in `core()->npcs()->get()` (1.12) |
| An API key or token in `conf_opts` | A `secret` setting, never sent to the game (1.14) |
| Reading `memory_summary` directly | `core()->memories()->list()` (1.14) |
| A forking daemon that stays connected (IRC) | A worker with `"kind": "persistent"` (1.14) |
| Acting only on lines the player heard | `dialogue.line.spoken` (1.14) |
| The town or hold around the player | `world()->location()` `town`/`holdName`, a `location` event's `place` (1.14) |
| Who is around the player outside a request | `world()->nearbyActors()` (1.14) |
| Essential checks on an NPC | `isEssential` in `core()->npcs()->get()` (1.15) |
| Drunk or muffled speech | `tts.text` `withVoiceParams(['wobble' => …, 'muffle' => …])` (1.10.1) |

Still not covered: runtime NPC spawning with a profile write, Papyrus calls for core features (halt,
soulgaze, NPC AI on or off, diary), voice packs, and the Sharmat leftovers (a TTS audio hook, the AI
package task, the relationship tier label).

## Papyrus natives

| Old call | CHIM 4 | Status |
|---|---|---|
| `AIAgentFunctions.logMessage(text, type)`, `logMessageForActor(...)` | `CHIM_API.SendContextEvent("ext.<id>.<name>", actors, roles, json)` with a declared event type. Typed fields replace `@`, `^` and `/` strings. | built |
| `logMessageForActor("command@X@…", "funcret")` (action result) | `CHIM_API.CompleteRequest(requestId, status, detail)` | built (step 3) |
| `requestMessage`, `requestMessageForActor(prompt, type, npc)` | Short line: `RequestComment` (`RequestCommentInCombat` in a fight, level 2). Full turn with your prompt: the server calls `game()->startTurn()`. | built (turn: step 3; a full turn since chevo API 1.13 and level 2) |
| `sendMessage` | `SendContextEvent`, then react on the server | built |
| `setAnimationBusy(npc)` | `SetMouthBusy`, or override `busy` | built (step 3): local wait and server told |
| `setLocked(npc)` | `BeginOverride(npc, "mute", "true", scope)` | built (step 3) |
| `setConf` / `get_conf_i` for a scene | `BeginOverride` with `listen_distance` or `comment_cooldown`. Ends on its own. | built (step 3) |
| `getAgentByName(name)` | Not needed: the server sends actors, not names | — |
| `findAllNearbyActors`, `isActorTalking` | Vanilla Papyrus; `CHIM_SpeechStarted` / `CHIM_SpeechStopped` | built |
| `AIAgentAIMind.ResetPackages(npc)`, `setDrivenByAIA` | `ReleaseActor` / `ResumeActor` | built (step 3) |
| Mod event `CHIM_CommandReceived`, `SPG_CommandReceived` | `OnChimAction` on the script named in the manifest | built (step 3) |
| Prisma consent prompt | `CHIM_API.Confirm`, or `confirmation: "prisma_action"` on the action | built (step 3) |
| Own HTTP client in a DLL (WinHTTP, INI address, polling) | C++ API `ChimApiV1`; the extension's own routes with `callRoute` (level 2) | built (game API level 1; `callRoute` level 2) |

## `ext/` hook files

| Old file | What it did | CHIM 4 |
|---|---|---|
| `globals.php` | Set globals once | `register()` and settings |
| `preprocessing.php` | Rewrite or cancel the incoming request | `game.event.received` (`withEvent`, `drop`), `dialogue.request.received` (`withText`, `skip`: built, API 1.7.0) |
| `prerequest.php`, `prepostrequest.php` | Change things before the model call | `dialogue.context.sections`, `dialogue.prompt.messages` |
| `context.php`, `context_pre.php`, `context_building.php` | Add or rewrite prompt context, narrow actions | `dialogue.context.sections` (`withExtensionSection`, `withSection`, `withNearbyActorCustomState`; `withoutActions`, `withEmotions`, `withEnforcedActions` in 1.8.0); `dialogue.prompt.messages` for full control |
| `prompts.php` (`$PROMPTS[type]`) | Prompts for own request types | `dialogue.extension_comment` `withPrompt()`, or `startTurn()` with an instruction |
| `prompts.php` (`afterfunc` cue) | Line after an action | `extension.action.completed` `followUp()` (built, API 1.6) |
| `functions.php` | Register actions, server handlers, cooldowns | `action()` with `VersionedActionProvider`, manifest `actions` (`cooldown_seconds`, `cooldown_scope`, `available_to`) |
| `json_response_custom.php` | Extra reply fields | `dialogue.response.schema` `withField()` |
| `postrequest.php` | Read the reply | `dialogue.reply.completed` (deferred). Avoid `dialogue.reply.parsed`: it turns off streaming. |
| `index.php`, `config_*.php` | Settings and admin UI | manifest `settings`; the pages as they are in a [`web`](manifest.md#web) folder with a page `url` (API 1.9.0), or Twig `pages` and routes |
| Background daemons (`pcntl_fork`, cron) | Long work | `worker()` under the supervisor; `interval_seconds` and `wakeWorker()` (1.8.0) |
| `manifest.json` | Name and version | `extension.json` ([manifest.md](manifest.md)) |

## Globals

| Old global | CHIM 4 |
|---|---|
| `HERIKA_PERS`, `HERIKA_PERSONALITY`, `contextDataFull` | `withExtensionSection()` anchored after `character` |
| `FUNC_LIST`, `FUNCTIONS`, `F_NAMES`, `F_TRANSLATIONS`, `ENABLED_FUNCTIONS` | `action()` and `provides.actions`. Hide your own action this turn: `description()` returns null. Hide core or own actions this turn: `withoutActions()` (built, API 1.8.0). |
| `FUNCSERV`, `AVOID_LLM_CALL` | `VersionedActionProvider::execute()` |
| `COOLDOWNMAP` | `cooldown_seconds`, with `cooldown_scope` `actor` or `all` (built, API 1.8.0) |
| `structuredOutputTemplate`, `HOOKS["JSON_TEMPLATE"]` | `dialogue.response.schema` |
| `FORCE_MOOD`, `EMOTEMOODS` | Allow extra moods: `withEmotions()` (built, API 1.8.0). Force one: `withForcedEmotion()` in `dialogue.context.sections` (built, API 1.10.0); lines keep streaming. |
| `TTS_FFMPEG_FILTERS` | `tts.text` `withVoiceParams()` (built, API 1.7.0; `wobble` and `muffle` in 1.10.1); provider sampling with `withProviderParams()` (built, API 1.8.0) |
| `RANDOM_NARATION = false`, request-type rewrites | `dialogue.unprompted.decide` `skip()` (built, API 1.6) |
| `$gameRequest` rewrite to take the bored turn | `dialogue.unprompted.decide` `claim()` (built, API 1.6) |
| `talkedSoFar`, `HERIKA_NAME` | `DialogueReplyCompletedEvent` fields; `core()->npcs()->get()` |
| `CHIM_CORE_CURRENT_CONNECTOR_DATA`, `new LLMConnector()`, raw API calls with a stored key | `llm()->chat()` with an `llm_connector` setting (built, API 1.5) |
| `PATCH_PROMPT_ENFORCE_ACTIONS` | Turn on for a turn: `withEnforcedActions()` (built, API 1.8.0). Turning core's setting off has no equivalent. |
| Other core switches | No equivalent. Ask for a hook if you need one. |

## Tables

| Old table | CHIM 4 |
|---|---|
| `eventlog` (read) | `core()->events()->recent()` (built, API 1.5) or `game.event.recorded` |
| `eventlog` (insert or update) | `core()->recordEvent()` (built, API 1.5); `core()->tagEvent()` (built, API 1.7.0) |
| `responselog` (push to the game) | `game()->notify()`, `comment()`, `startTurn()`, `runAction()`, `sendModEvent()` (built, API 1.6); fixed lines `say()` and `interrupt()` (built, API 1.8.0) |
| `conf_opts` | Manifest settings, `store()` |
| `core_npc_master` (plugin data, extended data) | `npcData()` / `setNpcData()` |
| `core_npc_master` (profile texts) | Read: `core()->npcs()->get()` (profile fields built, API 1.8.0). Ship: `content.bios` (built, API 1.8.1). |
| `core_npc_master` (relationships) | `core()->relationship()->adjust()` and `setType()`, toward an NPC or the player (built, API 1.5; the player and `setType()` in 1.7.2) |
| `CurrentParty`, `chim_meta.playthrough_profiles` | `core()->party()`, `core()->playthrough()` (built, API 1.5; party `order` is null so far) |
| `memory_summary` | `core()->memories()` (built, API 1.5); `memories()->list()` reads them (built, API 1.14). Memories you add are recalled only while your extension is enabled (built, API 1.8.1). Seed memories in the manifest are a later item. |
| Oghma tables | `content.lore` (built, API 1.8.0) |
| `actions_issued` | `extension.action.completed` (own actions; later results with `firstResult`, built, API 1.8.0), `core.action.completed` (core actions, built, API 1.7.2), `DialogueReplyCompletedEvent::$data` |
| `core_action`, `core_action_custom` seeding | Not needed: actions come from the manifest and `action()` |
| `core_llm_connector`, `core_api_badge` | `llm_connector` settings and `llm()` |
| `plugins.<name>_*` own tables | Own tables via migrations, `ext_<snake>_` prefix recommended. Any SQL (built, API 1.5). |
| Temp files for state | `store()`, `saveStore()` (built, API 1.5), own tables |

chevo's schema differs from HerikaServer's. Reading core tables directly works ("any SQL") but can
break on any chevo release. Prefer the `core()` helpers.

## Notes per add-on

These come from the 2026-12-09 port check of each add-on against this plan.

### Sharmat

- **Reference port:** a full Sharmat port to CHIM 4 exists privately and is the
  reference port for this spec. It is not published.
- **Size:** the largest port. The 48,000-line server half is a rewrite of its glue against chevo
  hooks and Twig pages. The 7,500-line Papyrus half needs moderate changes.
- **Game half:** replace about 200 `AIAgentFunctions` calls; turn `CommandManager` into
  `OnChimAction`; drop `getAgentByName`, the `IS_SPEAKING` mirror and the `setConf` juggling.
- **Events:** about 16 `ext_nsfw_*` types fit the 16-type cap exactly. Merge rarely used ones if
  more are needed.
- **Actions:** about 30, under the 64 cap. Use `cooldown_seconds` (and `cooldown_scope: "all"` for
  a cooldown shared by everyone), and `confirmation: "prisma_action"` for consent.
- **Narrowing actions per turn:** the `FUNC_LIST` and enum edits become `withoutActions()`. Extra
  moods become `withEmotions()`.
- **Scenes:** `ReleaseActor`, overrides `mute`, `busy` and `listen_distance`, and
  `dialogue.unprompted.decide` to stop narration and Rechat ([scene recipe](cookbook/scene-plugin.md)).
- **Speech:** `startTurn()` replaces `chatnf_sl*` and narrator lines; `followUp()` replaces the
  `afterfunc` cues. Fixed scene lines use `say()`. Deleting pending `rolecommand` rows becomes
  `interrupt()`.
- **Data:** relationship writes via `core()->relationship()->adjust()`, scene thread tags via
  `core()->tagEvent()`, profile generation via `llm()`.
- **Delete:** the self-updater (sync replaces it), temp-file state, `pcntl_fork` workers.
- **Drunk speech:** `withVoiceParams(['tempo' => …, 'wobble' => …])` (`wobble` built, API 1.10.1).
- **Delayed pushes** (`$dropAt`): `notify`/`sendModEvent` `delay_seconds`, or a worker timer.

### Promise Engine

- Server only. Logic in `lib/` survives.
- Location, death and save hooks map to `game.event.recorded` and `save.loaded`.
- Taking the bored turn: `dialogue.unprompted.decide` `claim()`.
- The agreement classifier: `llm()`.
- Party, playthrough and deaths: `core()` helpers. Roll-back on load: `saveStore()`.
- Push lines: `game()->notify()` and `startTurn()`. See [idle chatter](cookbook/idle-chatter.md).
- Essential NPCs and the town around the player: `isEssential` (1.15), `world()->location()` `town`
  (1.14).
- Its checker loop: a worker with `interval_seconds`.

### CHIM-Custom

- Delete the DLL's HTTP client, INI reading and 8-second config poll. Use the C++ API:
  `setActorState`, `sendContextEvent`, `extensionSetting`.
- Prompt injection: `dialogue.context.sections`.
- `INSERT INTO eventlog`: `core()->recordEvent()`.
- Plugin data: `npcData()`.

### CHIM-NFF

- `nff_actions.csv` becomes 11 actions in `provides.actions` and the manifest `actions`, with
  `game.script` pointing at `CHIMNFF`.
- `available_to_npc` and `available_to_followers` become `available_to`.
- `return_message` placeholders go away: build the text at run time and pass it in
  `CompleteRequest(detail)`; add `followUp()` for a spoken line.
- Drop `getAgentByName`.
- Check for clashes with CHIM 4's own follower system before shipping.

### iNeed, BES, BiSR

- Hidden state smuggled in `infoaction` strings becomes `SetActorState` (live needs) and declared
  event types (history).
- "Comment on hunger now": `RequestComment`.
- Prompt instruction with a mention chance: `dialogue.context.sections`, rolling the chance in PHP.
- BES's veto of the after-battle comment: `dialogue.unprompted.decide` `skip()` for kind
  `core_comment`.
- BiSR's autonomous actions stay in its own Papyrus logic; actions are offered only inside dialogue.
- Script overrides of the target mod are unchanged; they are not a CHIM matter.

### Twitch Bot

- The forking IRC daemon becomes a `worker()` with `"kind": "persistent"` (built, API 1.14).
- Settings become manifest settings; the token is a `secret` setting (built, API 1.14).
- Chat lines in the prompt: `dialogue.context.sections`.
- Viewer instructions and "speak as the player": `game()->startTurn($npc, $instruction, ['as_player' => $text])`,
  a full turn since API 1.13. The director command: `game()->director()` (1.13).
- Shelling out to core `service/manager.php`: gone.
- Cheat commands have no chevo equivalent.
- Encounters need a small game half: `runAction()` or `sendModEvent()`.
- Ship Composer packages in `vendor/` and map them in `autoload.psr-4`.

### MindMap

- UI only. Copy `index.html` and `api.php` into a `web` folder and add a page with `url`
  `web/index.html` (API 1.9.0). `api.php` then runs at `web/api.php` with `$context` and `$web`.
- Read memories through `core()->memories()->list()` (built, API 1.14, with `withEmbedding`) instead
  of the old memory table and hard-coded database credentials.

### Gore and Injury Framework

- Delete the DLL's HTTP calls to `decide.php`, `config.php` and `status.php`. Use the C++ API:
  `callRoute` for the status and log routes, and `requestCommentEx` to hear whether a comment was
  spoken (level 2).
- Injury's comments during a fight: `RequestCommentInCombat` (level 2); player wounds as player
  state with `SetActorState` (level 2).
- The "decide" step moves into a `dialogue.extension_comment` filter (`withPrompt` or `skip`).
- `instruction` request rewrites become `startTurn()`.
- Merging into the core death line: `core()->tagEvent()` plus a prompt section, or a declared
  event type sent next to the death.
- "Remove wounds before removing the mod": listen for `CHIM_ExtensionRemoved`.

### Content packs (bios, lore)

- Biography CSVs become `content.bios`: one entry per base NPC record, by plugin and FormID. The
  text fills only empty profile fields, so the user's text wins.
- Oghma articles become `content.lore`.
- Both need no PHP. They go away when the extension is disabled.
- Voice packs have no equivalent.

### No port needed

- `relationship_system` and `time_awareness` are in chevo already (core, and the bundled
  `time-awareness` extension).
- CHIM-MCP is replaced by chevo's built-in MCP server.
