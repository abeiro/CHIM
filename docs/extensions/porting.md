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

## Papyrus natives

| Old call | CHIM 4 | Status |
|---|---|---|
| `AIAgentFunctions.logMessage(text, type)`, `logMessageForActor(...)` | `CHIM_API.SendContextEvent("ext.<id>.<name>", actors, roles, json)` with a declared event type. Typed fields replace `@`, `^` and `/` strings. | built |
| `logMessageForActor("command@X@…", "funcret")` (action result) | `CHIM_API.CompleteRequest(requestId, status, detail)` | built (step 3) |
| `requestMessage`, `requestMessageForActor(prompt, type, npc)` | Short line: `RequestComment`. Full turn with your prompt: the server calls `game()->startTurn()`. | built (turn: step 3) |
| `sendMessage` | `SendContextEvent`, then react on the server | built |
| `setAnimationBusy(npc)` | `SetMouthBusy`, or override `busy` | built (step 3): local wait and server told |
| `setLocked(npc)` | `BeginOverride(npc, "mute", "true", scope)` | built (step 3) |
| `setConf` / `get_conf_i` for a scene | `BeginOverride` with `listen_distance` or `comment_cooldown`. Ends on its own. | built (step 3) |
| `getAgentByName(name)` | Not needed: the server sends actors, not names | — |
| `findAllNearbyActors`, `isActorTalking` | Vanilla Papyrus; `CHIM_SpeechStarted` / `CHIM_SpeechStopped` | built |
| `AIAgentAIMind.ResetPackages(npc)`, `setDrivenByAIA` | `ReleaseActor` / `ResumeActor` | built (step 3) |
| Mod event `CHIM_CommandReceived`, `SPG_CommandReceived` | `OnChimAction` on the script named in the manifest | built (step 3) |
| Prisma consent prompt | `CHIM_API.Confirm`, or `confirmation: "prisma_action"` on the action | built (step 3) |
| Own HTTP client in a DLL (WinHTTP, INI address, polling) | C++ API `ChimApiV1` | built (game API level 1) |

## `ext/` hook files

| Old file | What it did | CHIM 4 |
|---|---|---|
| `globals.php` | Set globals once | `register()` and settings |
| `preprocessing.php` | Rewrite or cancel the incoming request | `game.event.received` (`withEvent`, `drop`), `dialogue.request.received` (`withText`, `skip`: built, API 1.7.0) |
| `prerequest.php`, `prepostrequest.php` | Change things before the model call | `dialogue.context.sections`, `dialogue.prompt.messages` |
| `context.php`, `context_pre.php`, `context_building.php` | Add or rewrite prompt context | `dialogue.context.sections` (`withExtensionSection`, `withSection`, `withNearbyActorCustomState`); `dialogue.prompt.messages` for full control |
| `prompts.php` (`$PROMPTS[type]`) | Prompts for own request types | `dialogue.extension_comment` `withPrompt()`, or `startTurn()` with an instruction |
| `prompts.php` (`afterfunc` cue) | Line after an action | `extension.action.completed` `followUp()` (built, API 1.6) |
| `functions.php` | Register actions, server handlers, cooldowns | `action()` with `VersionedActionProvider`, manifest `actions` (`cooldown_seconds`, `available_to`) |
| `json_response_custom.php` | Extra reply fields | `dialogue.response.schema` `withField()` |
| `postrequest.php` | Read the reply | `dialogue.reply.completed` (deferred). Avoid `dialogue.reply.parsed`: it turns off streaming. |
| `index.php`, `config_*.php` | Settings and admin UI | manifest `settings`, `pages`, routes |
| Background daemons (`pcntl_fork`, cron) | Long work | `worker()` under the supervisor |
| `manifest.json` | Name and version | `extension.json` ([manifest.md](manifest.md)) |

## Globals

| Old global | CHIM 4 |
|---|---|
| `HERIKA_PERS`, `HERIKA_PERSONALITY`, `contextDataFull` | `withExtensionSection()` anchored after `character` |
| `FUNC_LIST`, `FUNCTIONS`, `F_NAMES`, `F_TRANSLATIONS`, `ENABLED_FUNCTIONS` | `action()` and `provides.actions`. Hide your own action this turn: `description()` returns null. Hiding core actions is a later item. |
| `FUNCSERV`, `AVOID_LLM_CALL` | `VersionedActionProvider::execute()` |
| `COOLDOWNMAP` | `cooldown_seconds` |
| `structuredOutputTemplate`, `HOOKS["JSON_TEMPLATE"]` | `dialogue.response.schema` |
| `FORCE_MOOD`, `EMOTEMOODS` | `dialogue.reply.parsed` `withData()` (turns off streaming), or a prompt section asking for the mood |
| `TTS_FFMPEG_FILTERS` | `tts.text` `withVoiceParams()` (built, API 1.7.0) |
| `RANDOM_NARATION = false`, request-type rewrites | `dialogue.unprompted.decide` `skip()` (built, API 1.6) |
| `$gameRequest` rewrite to take the bored turn | `dialogue.unprompted.decide` `claim()` (built, API 1.6) |
| `talkedSoFar`, `HERIKA_NAME` | `DialogueReplyCompletedEvent` fields; `core()->npcs()->get()` |
| `CHIM_CORE_CURRENT_CONNECTOR_DATA`, `new LLMConnector()`, raw API calls with a stored key | `llm()->chat()` with an `llm_connector` setting (built, API 1.5) |
| `PATCH_PROMPT_ENFORCE_ACTIONS` and other core switches | No equivalent. Ask for a hook if you need one. |

## Tables

| Old table | CHIM 4 |
|---|---|
| `eventlog` (read) | `core()->events()->recent()` (built, API 1.5) or `game.event.recorded` |
| `eventlog` (insert or update) | `core()->recordEvent()` (built, API 1.5); `core()->tagEvent()` (built, API 1.7.0) |
| `responselog` (push to the game) | `game()->notify()`, `comment()`, `startTurn()`, `runAction()`, `sendModEvent()` (built, API 1.6) |
| `conf_opts` | Manifest settings, `store()` |
| `core_npc_master` (plugin data, extended data) | `npcData()` / `setNpcData()` |
| `core_npc_master` (relationships) | `core()->relationship()->adjust()` and `setType()`, toward an NPC or the player (built, API 1.5; the player and `setType()` in 1.7.2) |
| `CurrentParty`, `chim_meta.playthrough_profiles` | `core()->party()`, `core()->playthrough()` (built, API 1.5; party `order` is null so far) |
| `memory_summary` | `core()->memories()` (built, API 1.5) |
| `actions_issued` | `extension.action.completed` (own actions), `core.action.completed` (core actions, built, API 1.7.2), `DialogueReplyCompletedEvent::$data` |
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
- **Actions:** about 30, under the 64 cap. Use `cooldown_seconds`, and `confirmation:
  "prisma_action"` for consent.
- **Scenes:** `ReleaseActor`, overrides `mute`, `busy` and `listen_distance`, and
  `dialogue.unprompted.decide` to stop narration and Rechat ([scene recipe](cookbook/scene-plugin.md)).
- **Speech:** `startTurn()` replaces `chatnf_sl*` and narrator lines; `followUp()` replaces the
  `afterfunc` cues.
- **Data:** relationship writes via `core()->relationship()->adjust()`, scene thread tags via
  `core()->tagEvent()`, profile generation via `llm()`.
- **Delete:** the self-updater (sync replaces it), temp-file state, `pcntl_fork` workers.
- **Drunk speech:** `withVoiceParams(['tempo' => …])`.
- **Delayed pushes** (`$dropAt`): `notify`/`sendModEvent` `delay_seconds`, or a worker timer.

### Promise Engine

- Server only. Logic in `lib/` survives.
- Location, death and save hooks map to `game.event.recorded` and `save.loaded`.
- Taking the bored turn: `dialogue.unprompted.decide` `claim()`.
- The agreement classifier: `llm()`.
- Party, playthrough and deaths: `core()` helpers. Roll-back on load: `saveStore()`.
- Push lines: `game()->notify()` and `startTurn()`. See [idle chatter](cookbook/idle-chatter.md).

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

- The forking IRC daemon becomes a `worker()`.
- Settings, including the token, become manifest settings.
- Chat lines in the prompt: `dialogue.context.sections`.
- Viewer instructions and "speak as the player": `game()->startTurn($npc, $instruction, $asPlayer)`.
- Shelling out to core `service/manager.php`: gone.
- Cheat commands have no chevo equivalent.
- Encounters need a small game half: `runAction()` or `sendModEvent()`.
- Ship Composer packages in `vendor/` and map them in `autoload.psr-4`.

### MindMap

- UI only. Move `index.html` into a page template and `api.php` into a route.
- Read memories through `core()->memories()` instead of the old memory table and hard-coded
  database credentials.

### Gore and Injury Framework

- Delete the DLL's HTTP calls to `decide.php`, `config.php` and `status.php`. Use the C++ API.
- The "decide" step moves into a `dialogue.extension_comment` filter (`withPrompt` or `skip`).
- `instruction` request rewrites become `startTurn()`.
- Merging into the core death line: `core()->tagEvent()` plus a prompt section, or a declared
  event type sent next to the death.
- "Remove wounds before removing the mod": listen for `CHIM_ExtensionRemoved`.

### No port needed

- `relationship_system` and `time_awareness` are in chevo already (core, and the bundled
  `time-awareness` extension).
- CHIM-MCP is replaced by chevo's built-in MCP server.
