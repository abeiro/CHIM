# Server API: hooks and services

Status: each item is marked **built (API x.y)** or **later**. "API" is chevo's
`ExtensionApi::VERSION` (1.15.0 on chevo `unstable`). The PHP namespace of everything below is
`Chevo\Managers\ExtensionManager\Api` unless stated.

chevo's own guides stay the deeper reference for built parts: `extensions/README.md` and
`extensions/CREATING_AN_EXTENSION.md` in the chevo repository (private for now; readable at
`/opt/chevo/extensions/` inside the DwemerDistro WSL distro).

## Lifecycle

| Piece | Status | Rule |
|---|---|---|
| `ExtensionInterface::register(ExtensionRegistrar $registrar)` | built (1.0) | Called once per PHP process, the first time one of the extension's hooks fires. Only declare handlers here. Do not read the database, call services or print. |
| `InstallableExtension` (`install`, `upgrade($from)`, `uninstall($deleteData)`) | built (1.0) | Optional. Runs from install, upgrade and uninstall, never during a game request. |
| Lazy loading | built (1.0) | The autoloader and entry class load only when a declared hook fires. |
| Order | built (1.0) | By priority (lower first), then load order (required extensions first), then registration order. |
| Failures | built (1.0) | Each handler runs in its own `try`/`catch`. 5 failures within 600 seconds switch the extension to `auto_disabled`. Handlers slower than 50 ms are logged. |
| Sticky auto-disable | built (step 1) | A sync never re-enables an auto-disabled extension ([sync.md](sync.md#transitions)). |
| Worker reload | built (step 1) | After an install, upgrade, enable or disable, the worker supervisor reloads its worker list. |

## Registrar

`ExtensionRegistrar`, given to `register()`:

| Method | Status | What it does |
|---|---|---|
| `context(): ExtensionContext` | built (1.0) | The extension's services ([below](#extensioncontext-services)). |
| `filter(string $hook, callable $handler, int $priority = 100)` | built (1.0) | Attach a filter. The handler returns a payload of the same class. |
| `on(string $hook, callable $handler, int $priority = 100)` | built (1.0) | Attach an event or deferred-event handler. Its return value is ignored. |
| `contextSection(ContextSectionProvider $provider, int $priority = 100)` | built (1.0) | Add a prompt section. Name listed in `provides.context_sections`. |
| `route(string $method, string $pattern, callable $handler)` | built (1.0) | Answer `/api/v1/ext/<id>/<pattern>`. Listed in `provides.routes`. |
| `action(ActionProvider $provider, int $priority = 100)` | built (1.0, versioned 1.2; without `dialogue.reply.parsed` 1.6) | Offer an action to NPCs ([actions](#actions)). |
| `worker(WorkerInterface $worker)` | built (1.0) | Add a background worker ([workers](#workers)). |
| `page(string $pageId, callable $handler)` | built (API 1.5, step 2) | Give a Twig page its variables ([ui-pages.md](ui-pages.md#server-data)). Optional. Not used by `url` pages: their PHP files get `$context` and `$web` (`ExtensionWebRequest`, API 1.9.0, [ui-pages.md](ui-pages.md#php-files)). |
| `service(string $name, object $service)` | built (API 1.8.0) | Offer an object to extensions that list this one in `requires`. Name listed in `provides.services` ([services](#services-between-extensions)). |

## Hooks

Three kinds:

- **filter**: runs while the game or the UI waits. Gets an immutable payload, returns the same
  class, changed or not.
- **event**: runs while the game waits. Return value ignored.
- **deferred**: stored and delivered later by the `extension-events` worker, at least once. Backoff
  1, 2, 4 … 60 minutes; given up after 5 failures. Never slows the game.

Every hook used must be listed in the manifest `hooks`. List only hooks you register: a listed hook
acts even with no handler. `pack` and `link` warn about both mismatches (API 1.10,
[author-kit.md](author-kit.md#hook-warnings)).

### Built hooks

| Hook | Kind | Payload (in `Api\Payload`) | Mutators and fields | Status |
|---|---|---|---|---|
| `app.boot` | event | `AppBootEvent` | `entryPoint` (`api` or `worker`). The database may not be connected. | built (1.0) |
| `api.request` | filter | `ApiRequestPayload` | `method`, `route`, `body`, `query`; `withBody()`, `respond(status, body)`, `json()`. **Advanced:** it can rewrite any core endpoint. Prefer your own [`route()`](#routes). | built (1.0) |
| `api.response` | filter | `ApiResponsePayload` | `method`, `route`, `status`, `body`; `withBody()`, `withStatus()`. Not for `dialogue/request`, `user/input`, `npc/add`. **Advanced:** it can rewrite any core answer. Prefer your own [`route()`](#routes). | built (1.0) |
| `game.event.received` | filter | `GameEventPayload` | `event`, `type()`; `withEvent()`, `drop()`. Only events posted to `/api/v1/context/event` ([core-events.md](core-events.md#which-hooks-see-which-events)). | built (1.0) |
| `game.event.recorded` | deferred | `GameEventRecordedEvent` | `eventId`, `playthroughId`, `eventType`, `gamets`, `charactersPresent`, `locationId`, `payload`; a `location` event's payload gains `place` (1.14, [below](#where-a-location-sits)). Fires when the event is stored, so an NPC line may still be skipped later: use `dialogue.line.spoken` for heard lines. | built (1.0) |
| `dialogue.request.received` | filter | `DialogueRequestPayload` | `input`, `text()`; `withInput()`, `withText()`. The result is checked again. `skip()` (1.7.0), `presentActors()` and `withListener()` (1.8.0, [below](#another-listener-for-the-players-line)). | built (1.0) |
| `dialogue.listener.resolved` | filter | `ListenerPayload` | `requestId`, `text`, `listeners`, `candidates`; `withListeners()`. **Deprecated (API 1.10), removed in API 2.** Turns off line streaming, and `text` is empty while a reply streams. Use [`withForcedListener()`](#forced-emotion-and-listener). | built (1.0); deprecated (1.10) |
| `dialogue.context.sections` | filter | `ContextSectionsPayload` | `playthroughId`, `npcCharacterId`, `gamets`, `chainId`, `sections`, `npcName`, `speakerCharacterId`, `speakerName`; `withSection()`, `withoutSection()`, `withExtensionSection(name, lines, after)`, `withNearbyActorCustomState(position, fact)`; `withoutActions()`, `withEmotions()`, `withEnforcedActions()` (1.8.0, [below](#prompt-switches-for-one-turn)); `withForcedEmotion()`, `withForcedListener()` (1.10.0, [below](#forced-emotion-and-listener)) | built (1.0) |
| `dialogue.prompt.messages` | filter | `PromptMessagesPayload` | `requestId`, `messages` (`role`, `content`); `withMessages()` | built (1.0) |
| `dialogue.response.schema` | filter | `ResponseSchemaPayload` | `fields`; `withField(name, instruction)`. Adds optional text fields. Core fields cannot change. | built (1.0) |
| `dialogue.reply.parsed` | filter | `DialogueReplyPayload` | `requestId`, `data`, `message()`; `withData()`, `withMessage()`. **Turns off line streaming** for every NPC while declared ([below](#streaming-warning)). | built (1.0) |
| `dialogue.reply.completed` | deferred | `DialogueReplyCompletedEvent` | `requestId`, `playthroughId`, `speakerCharacterId`, `npcCharacterId`, `text`, `data`, `gamets` | built (1.0) |
| `dialogue.extension_comment` | filter | `ExtensionCommentPayload` | `playthroughId`, `eventType`, `speakerCharacterId`, `speakerName`, `gamets`, `details`, `inCombat` (1.12, [below](#comments-while-fighting)); `withPrompt(instruction, situation, maxWords)` (max 60 words), `skip(reason)` | built (1.4) |
| `tts.text` | filter | `TtsTextPayload` | `text`, `voiceId`, `language`, `driver`; `withText()`; `withVoiceParams()` (1.7.0; `wobble` and `muffle` 1.10.1); `withProviderParams()` (1.8.0) | built (1.0) |
| `npc.registered` | deferred | `NpcRegisteredEvent` | `characterId`, `rid`, `active`, `managedBy`. Only new NPCs. | built (1.0) |
| `save.created`, `save.loaded` | event | `SaveEvent` | `playthroughId`, `gamets`, `playthroughSwitched`, `timelineBranchId` | built (1.0) |
| `playthrough.started` | deferred | `PlaythroughStartedEvent` | `playthroughId`, `gamets` | built (1.0) |
| `relationship.evaluation.context` | filter | `RelationshipContextPayload` | `playthroughId`, `sourceCharacterId`, `targetCharacterId`, `gamets`, `lines`; `withLine()` (8 lines, 500 characters). Runs in the relationships worker. | built (1.3) |

`withExtensionSection()` anchors: `world`, `character`, `relationships`, `inventory`, `knowledge`,
`memories`, `rumors`, `general_instructions`, `available_actions_list`, `nearby_actors`,
`nearby_creatures`, `nearby_items`, `adventuring_party`, `points_of_interest`. A section holds at
most 50 lines of at most 2,000 characters.

### Every AI turn and `turnKind`

**Built (API 1.5, step 2):** `dialogue.context.sections`, `dialogue.prompt.messages` and
`dialogue.reply.completed` fire on every AI turn. `extension_turn`, `bark` and `greeting` were added
in API 1.6 (step 3). Each of their payloads gains `turnKind()`:

| `turnKind` | Turn |
|---|---|
| `player` | The player spoke |
| `rechat` | An NPC answers another NPC in a Rechat exchange |
| `companion` | A companion comment |
| `bored` | An idle line |
| `event_comment` | A comment on a core game event |
| `quest_comment` | A comment on a quest event |
| `extension_comment` | A `dialogue.extension_comment` line |
| `extension_turn` | A turn started by `game()->startTurn()`, `claim()` or `followUp()`. Since 1.13 an NPC's `startTurn()` is a [full turn](#full-turns-and-director-scenes). |
| `narrator` | A narrator line |
| `director` | A director or trigger moment |
| `bark` | A combat bark: one short shout during a fight |
| `greeting` | An NPC greeting the player as they pass |

New kinds may be added in a minor version. Treat an unknown kind like the closest known one, or
skip it.

`dialogue.extension_comment` keeps its 60-word prompt. It also gets `turnKind()` =
`extension_comment` on the three hooks above.

### Streaming warning

Built behaviour: while any enabled extension **declares** `dialogue.reply.parsed` or
`dialogue.listener.resolved`, chevo cannot stream reply lines to the game. Every reply then waits
for the whole answer, for every extension and every NPC. Declaring is enough: the gate reads the
manifest, not the handlers.

- Use `dialogue.reply.completed` (deferred) when you only read the reply.
- Built (API 1.6): `action()` no longer needs `dialogue.reply.parsed`, because core calls action
  handlers itself. An extension with actions keeps streaming unless it declares that hook for
  another reason.

#### Keep line streaming

- Decide the reply's mood and listener **before** the LLM call, in `dialogue.context.sections`,
  with [`withForcedEmotion()` and `withForcedListener()`](#forced-emotion-and-listener) (API 1.10).
- Avoid `dialogue.reply.parsed`. Use it only when you must rewrite the reply's words after the
  model wrote them.
- Do not use `dialogue.listener.resolved`. It is deprecated.
- Read finished replies in `dialogue.reply.completed`.

### Step 3 and later hooks

| Hook | Kind | Payload | Mutators | Status |
|---|---|---|---|---|
| `dialogue.unprompted.decide` | filter | `UnpromptedDecisionPayload`: `kind`, `playthroughId`, `gamets`, `candidates` (list of `{characterId, name}`), `speakerCharacterId` (core's pick or null) | `claim(int\|string $speaker, string $instruction, int $maxWords = 40)`, `skip(string $reason)`, `withCandidates(array $characterIds)` | built (1.6) |
| `extension.action.completed` | filter | `ActionCompletedPayload`: `extensionId`, `requestId`, `action`, `actorCharacterId`, `status`, `detail` | `followUp(string $instruction, int $maxWords = 40)` | built (1.6) |
| `core.action.completed` | deferred | `CoreActionCompletedEvent`: `actionMessageId`, `playthroughId`, `characterId`, `action`, `outcome`, `reason`, `result`, `recordedAt` | none | built (1.7.2) |
| `relationship.changed` | deferred | `RelationshipChangedEvent` ([below](#new-deferred-hooks)) | `towardPlayer()` | built (1.8.0) |
| `playthrough.copied` | deferred | `PlaythroughCopiedEvent` | none | built (1.8.0) |
| `playthrough.deleted` | deferred | `PlaythroughDeletedEvent` | none | built (1.8.0) |
| `extension.comment.completed` | deferred | `ExtensionCommentCompletedEvent`: `playthroughId`, `eventType`, `speakerCharacterId`, `status`, `reason`, `requestId`, `chainId`, `inCombat`, `recordedAt` ([below](#comment-results)) | none | built (1.12) |
| `dialogue.line.spoken` | deferred | `GameEventRecordedEvent`, the stored line ([below](#dialogue-lines-that-were-heard)) | none | built (1.14) |

**`dialogue.unprompted.decide`** runs before core speaks without the player asking. `kind` is one
of `idle`, `rechat`, `narration`, `core_comment`, `director`, `bgl`, `combat_bark`, `greeting`.

- `claim()` replaces the line with a full `extension_turn` by `$speaker` with your instruction.
  `$speaker` is a character id or `GameService::NARRATOR`. Only the first claim wins; later
  handlers see `claimed()` true.
- `skip()` stops the line. Core logs the reason.
- `withCandidates()` narrows who core may pick.

**`extension.action.completed`** runs when the game reports the result of one of this extension's
actions that ran in game ([actions](#actions)). It runs in the result request, not later.
`followUp()` makes the acting NPC say one line about the result, written from your instruction.
`status` is `succeeded`, `failed`, `skipped`, `unknown` or `expired`. `firstResult` (built, 1.8.0)
is false when the action reports again ([later results](#later-results)).

**`core.action.completed`** (built, API 1.7.2) fires once when core first stores the game's
receipt for one of its own actions. A duplicate report sends nothing. Every extension that declares
the hook receives it.

- It covers every core action with a receipt (`consume`, `give_item_to`, `give_gold_to`, ...).
  Actions the game isn't asked to report, such as Rechat lines, send nothing.
- It is named apart from `extension.action.completed`, which runs only for the extension that owns
  the action.
- Fields of `CoreActionCompletedEvent`:
  - `actionMessageId`, `playthroughId`;
  - `characterId`: the NPC that acted, null for a narrator action;
  - `action`: the wire name, e.g. `consume`;
  - `outcome`: `applied`, `refused`, `cancelled`, `expired`, `failed` or `unknown`;
  - `reason`: a short code, e.g. `item_consumed`, or null;
  - `result`: the action's own published result field, e.g.
    `{"consume": {"base_rid": "0003EB15", "base_plugin": "Skyrim.esm"}}`, or `[]`;
  - `recordedAt`: when core stored the receipt, UTC ISO 8601.

### Small hook additions (built, API 1.7.0)

| Addition | What it does |
|---|---|
| `DialogueRequestPayload::skip(string $reason)` | Drops a player line before it is stored or answered. The game gets 202 `{"status": "ignored", "reason"}` and clears the chat's waiting status at once. |
| `TtsTextPayload::withVoiceParams(array $params)` | `tempo` (0.5–2.0), `pitch` (-12 to 12 semitones) and `filter` (a voice filter id) change this line's voice with ffmpeg after it is made, for every driver. A failure keeps the unchanged voice. Built (1.10.1, capability `voice_effects`): `wobble` (0–1, a slow pitch drift and volume sway, such as a drunk slur) and `muffle` (0–1, a low-pass filter from 9 kHz just above 0 down to 2.2 kHz at 1); 0 adds none. Given keys replace earlier ones; an unknown key or a value out of range throws `\InvalidArgumentException`. |

Built in API 1.8.0: `TtsTextPayload::withProviderParams(array $params)` passes `temperature`
(0–2), `top_p` (0–1) and `top_k` (1–1000) to the voice provider for this line. Only drivers that send
request options use them. A connector's own setting of the same name
wins. Other drivers ignore them. They change the driver's cache key.

### Actor state from the game (built, API 1.7.1)

`POST /api/v1/extensions/actor-state` is the server side of `CHIM_API.SetActorState` and
`ClearActorState` ([game-api.md](game-api.md)). Capability `actor_state`. No PHP is needed.

```json
{"playthrough_id": "…", "session_id": "…", "rid": "000A2C94", "key": "<extension id>.<name>", "text": "Lydia looks tired.", "ttl_seconds": 60}
```

- The actor is `rid` (what `chim.dll` sends), or `actor: {"plugin": "Skyrim.esm", "refid": "000A2C94"}`
  as GameRpc calls name actors. `plugin` `""` means `refid` is the full runtime id. Since 1.12 the
  player is accepted too ([below](#live-state-of-the-player)); before 1.12 it was refused.
- `key` is `<extension id>.<name>` (`[a-z][a-z0-9]*(-[a-z0-9]+)*\.[a-z][a-z0-9_]{0,31}`).
- `text` follows the existing `NearbyActorCustomState` rules (one line, up to 160 characters).
  `ttl_seconds` is 1–3600.
- Blank `text` removes the fact (`ClearActorState` sends `""` and `ttl_seconds` 0).
- Answers: 200 `{"type": "extensions.actor_state", "status": "recorded"}`, 400 `bad_request` or
  `bad_actor_state`, 409 `stale_session`.

How prompts see it:

- Facts live for one load session, actor and key, until they expire.
- Nearby NPCs' prompts show them as nearby actor custom state. Several keys on one actor are joined
  while the line still fits, otherwise the newest is kept. The 640-character section bound is kept.
- They are the starting `nearbyActorFacts` of `ContextSectionsPayload`, before
  `dialogue.context.sections` runs, so `withNearbyActorCustomState()` and
  `nearbyActorCustomStates()` see and may replace or remove them.

#### Live state of the player

Built (API 1.12, capability `player_state`; game API level 2). `rid` may be `"00000014"` or
`"player"`, or `actor: {"plugin": "", "refid": "00000014"}`, with the same keys, text and lifetime as
for an NPC. On the player's and NPCs' ordinary turns the player's live facts join the prompt as the
section `player_state`, after `player_identity`: a head line, then one line per fact, newest last,
within 640 characters. `dialogue.context.sections` sees it in `extensionSections()` and may replace
or drop it with `withExtensionSection('player_state', …)`.

### Prompt switches for one turn

Built (API 1.8.0). Mutators of `ContextSectionsPayload` (`dialogue.context.sections`). They act on
player and Rechat turns. The short-prompt turns ignore them.

| Mutator | What it does |
|---|---|
| `withoutActions(array $names)` | Hides actions from this turn's offered list, core or extension, by wire name (`give_item_to`, `Hug`). At most 128 names. A reply that names a hidden action runs nothing. Read back with `hiddenActions()`. |
| `withEmotions(array $words)` | Lets the reply use these emotion words too, such as `flirty`. Adds one line to the reply instructions. Each word 1–32 lowercase letters, `_` or `-`; at most 16 words. Read back with `addedEmotions()`. |
| `withEnforcedActions(bool $enforce = true)` | Asks the model to name an offered action whenever one fits. Only added when the turn offers actions. `false` undoes an earlier call; it does not turn off core's own setting. Read back with `enforcesActions()`. |

`withoutActions()` and `withEmotions()` add to earlier calls. A bad name or word, or too many, throws
`\InvalidArgumentException`. An unknown action name hides nothing.

Core rebuilds its own action list after the filter, so editing `sections['actions']` never hides a
core action. Use `withoutActions()`.

### Forced emotion and listener

Built (API 1.10.0). Mutators of `ContextSectionsPayload` (`dialogue.context.sections`). They fix
the reply's emotion and listener before the LLM call, so lines keep streaming. They replace
rewriting the reply in `dialogue.reply.parsed`.

```php
public function withForcedEmotion(string $emotion, ?string $intensity = null): self
public function withForcedListener(string $name): self
public function forcedReplyFields(): array // any of 'emotion', 'emotion_intensity', 'listener'
```

| Mutator | What it does |
|---|---|
| `withForcedEmotion($emotion, $intensity)` | Fixes the reply's `emotion`, like old CHIM's `FORCE_MOOD`. The model still writes one; core replaces it. `$emotion` is 1–32 lowercase letters, `_` or `-`, as for `withEmotions()`. The NPC's emotion list does not limit it. `$intensity` is a **word**, not a number, such as `strong` or `very strong`: 1–32 lowercase letters, spaces, `_` or `-`. Calling it without an intensity clears an earlier forced intensity. |
| `withForcedListener($name)` | Fixes who the reply is spoken to. One name, 1–80 characters, one line; it is trimmed. Core resolves it like a name the model wrote: against the player and the actors present, never the speaker. |
| `forcedReplyFields()` | Reads them back. |

- The last call wins. Filters run in priority order.
- Bad input throws `\InvalidArgumentException`.

Where they apply:

| Turn | Effect |
|---|---|
| Player and Rechat turns | Every streamed line already carries the forced `emotion`, `emotion_intensity` and `listener`. The listener picker and Rechat addresses use the forced listener. The validated reply gets them too, before `dialogue.reply.parsed`. A backup connector attempt applies them again. A listener name that matches nobody falls back as a bad model listener does. |
| Comment turns: companion, bored, event and extension comments, and extension turns | A forced listener found among the actors the game observed for that line gets the line instead of the player. A name that matches nobody keeps the player, and chevo logs `forced listener not present`. A forced emotion sets the line's mood, intensity and voice emotion. |
| Narrator, quest comment and Director turns | Ignored. |

No new path sends lines. Rechat cancel, stale-line and seal checks are unchanged.

```php
$registrar->filter('dialogue.context.sections', static function (ContextSectionsPayload $context): ContextSectionsPayload {
    if ($context->turnKind() !== 'extension_comment') {
        return $context;
    }
    return $context->withForcedEmotion('nervous', 'strong')->withForcedListener('Lydia');
});
```

### Another listener for the player's line

Built (API 1.8.0). On `dialogue.request.received`:

| Method | What it does |
|---|---|
| `presentActors(): array` | The NPCs (not creatures) the game listed as present, as `{rid, name}`. |
| `withListener(string $rid)` | Sends the player's line to another present NPC, who answers. The routing reason is `extension`. Throws `\InvalidArgumentException` when `$rid` is not in `presentActors()`. |

Data the game read for the first NPC (its inventory, its condition) is dropped by core's checks after
the filter. Actions the game offered for that NPC are not offered.

### New deferred hooks

Built (API 1.8.0).

| Hook | Payload fields | When |
|---|---|---|
| `relationship.changed` | `playthroughId`, `characterId`, `otherCharacterId` (null: the player), `kind` (`add`, `remove`, `affinity`, `type`), `beforeAffinity`, `afterAffinity`, `beforeType`, `afterType`, `reason`, `gameTime`; `towardPlayer()` | A settled change. Toward an NPC: authored and extension edits, at once. Toward the player: once the game applied its checkpoint. |
| `playthrough.copied` | `playthroughId`, `copyId`, `label`, `operation` (`created` or `restored`) | A playthrough copy was stored or restored. Copies hold core's NPC data only, so snapshot your own data under `copyId`. |
| `playthrough.deleted` | `playthroughId`, `deletedAt` | A save's playthrough was deleted. Remove your rows of it. |

### Dialogue lines that were heard

Built (API 1.14, capability `dialogue_line_spoken`). `dialogue.line.spoken` (deferred) fires once a
dialogue line was really heard: the player's own line at once, and an NPC line when the game reports
it played (`spoken`, or `interrupted` part way). A skipped or cancelled line never fires it. The
payload is `GameEventRecordedEvent`, the stored line.

`game.event.recorded` fires earlier, when the line is stored: an NPC reply is stored before the game
plays it, so a handler there may see a line that is later skipped or cut off.

Later (not in version 1): custom hooks between extensions. Use [services](#services-between-extensions)
instead.

## `ExtensionContext` services

`$registrar->context()` returns the extension's own services. Data services connect on first use,
so call them in handlers, never in `register()`.

Since API 1.10 no service needs a manifest permission. Plugins are trusted. Before 1.10, `npcData()`,
`database()`, `llm()`, `tts()` and routes each needed one ([manifest.md](manifest.md#permissions)).

### Identity, settings and logging

| Method | Status | Rule |
|---|---|---|
| `id(): string`, `version(): string` | built (1.0) | From the manifest. |
| `setting(string $name): mixed` | built (1.0) | Saved value or the declared default. Throws for an undeclared name. |
| `setting(string $name, ?int $characterId)` | built (API 1.5, step 2) | For `per_npc` settings: the NPC's override, else the global value. |
| `setting()` of a `secret` setting | built (API 1.14) | Returns the stored value in PHP. It never leaves the server in clear ([manifest.md](manifest.md#secret-settings)). |
| `log(int $level, string $message): void` | built (1.0) | `Chevo\Lib\Logger::ERROR`, `INFO` or `DEBUG`. Written under `Extension:<id>` in chevo's log. Read it in the chevo log in WSL; Server Plugins shows only the last error ([author-kit.md](author-kit.md#logs)). |

### Storage

| Store | Method | Follows saves | Status |
|---|---|---|---|
| Per-NPC data | `npcData(int $characterId): array`, `setNpcData(int $characterId, array $data): bool` | Yes: part of the NPC row, copied by save points | built (1.0). 64 KB per NPC. `setNpcData` returns false on a stale read. |
| Key/value store | `store(): ExtensionStore` with `get`, `set`, `delete`, `keys(prefix)` | No | built (1.0). Keys 1–200 characters, values up to 1 MB as JSON. |
| Save-aware store | `saveStore(): ExtensionStore` | Yes | built (API 1.5, step 2) |
| Own tables | `database(): ExtensionDatabase` | No (see below) | built (1.0) |

**Save-aware store (built, API 1.5).** Same methods as `store()`. Each write is stamped with the
playthrough and `gamets`. Loading an older save rewinds it to the newest values at or before the
loaded `gamets`. A different playthrough sees its own values. Use it for state that must match the
save, such as a quest stage or a timer.

### Own tables and migrations

`database()` (built, 1.0):

| Method | Rule |
|---|---|
| `table(string $name): string` | The full table name with the recommended prefix, for example `ext_shrine_blessings_log`. |
| `fetchAll`, `fetchOne`, `execute` | SQL with parameters. Never paste values into SQL. |
| `transactional(callable $work)` | One transaction. |
| `entityManager()` | Doctrine for classes in `provides.entities`. The schema still comes from migrations. |

Migrations:

- Files `migrations/NNNN_name.sql`, optional `NNNN_name.down.sql`, recorded in
  `core_extension_migrations` (built).
- **Built today:** only table, index and sequence statements and row changes are allowed; every name
  must start with `ext_<snake>_`; functions are refused.
- **Built (API 1.5): any SQL.** The statement allowlist and the prefix rule are removed. Functions,
  triggers, views and other schemas are allowed. The `ext_<snake>_` prefix stays the
  recommendation, so uninstall with "also delete its data" can find the tables. Objects without the prefix must be dropped
  by the extension's `.down.sql` files or `uninstall()`.
- Each migration runs in a transaction. A failure rolls it back and the extension is `failed`
  (`migration_failed`).

Tables do not follow saves. Store `playthrough_id` and `gamets` in rows that depend on the game,
and remove rows a loaded save made untrue on `save.loaded`. Or use `saveStore()`.

Reading core tables with SQL works, but core's schema may change in any chevo release. Use the
`core()` helpers below instead.

### LLM calls

Built (API 1.5).

```php
$text = $context->llm()->chat(
    [['role' => 'system', 'content' => 'Answer in one word.'], ['role' => 'user', 'content' => 'Sky colour?']],
    'summary_connector',          // a setting of type llm_connector, or null for the dialogue connector
    ['max_tokens' => 200, 'temperature' => 0.7, 'json' => false],
);
```

| Method | Rule |
|---|---|
| `chat(array $messages, ?string $connectorSetting = null, array $options = []): string` | Calls the connector the setting points at, with core's fallback order. Throws `LlmCallFailedException` when every route fails. Blocks: use it in workers, routes and deferred hooks, not in filters the game waits on. |

Options: `max_tokens`, `temperature`, `json` (ask for a JSON object). Unknown options are refused.

### TTS calls

Built (API 1.8.0). `tts()` returns a `TtsService`.

| Method | Rule |
|---|---|
| `synthesize(int\|string $speaker, string $text): ?array` | Voices one line with the speaker's own voice, connector and filter (`tts.text` runs), and returns `{file, path, bytes}`, or null when no voice could be made. `file` is the dialogue audio cache name the game fetches; `path` is where chevo keeps it. `$speaker` is a character id or `GameService::NARRATOR` (the shipped narrator's voice). `$text` 1–500 characters. Blocks. |
| `speak(int\|string $speaker, string $text, array $options = []): bool` | The same as [`game()->say()`](#fixed-lines-and-interrupts). |

### Core data: read

Built (API 1.5; the helpers marked 1.7.0 since then); `party()` returns `order` as null so far. Read-only helpers on `core()`. They are the stable way to read chevo's data.

| Helper | Returns |
|---|---|
| `core()->playthrough()` | `{id, gamets, gametm}` of the active playthrough, or null |
| `core()->party()` | The player's current party: list of `{characterId, name, rid, order}` (`order` is `follow`, `wait` or `sit`) |
| `core()->npcs()->get(int $characterId)` | `{characterId, name, rid, race, gender, isFollower, isDead, profileId, bio, isChild, isEssential}`, plus the [profile fields](#npc-profile-fields) of 1.8.0, or null. `isChild` (1.12): true when the race the game sent is a child race (its editor ID holds `Child`), false for another race, null when no race was sent. `isEssential` (1.15): whether the game marked the NPC's first registered actor essential when it last registered it (`npc.add` `is_essential`); null when the game never said (an older game, or no registration since the upgrade). |
| `core()->npcs()->byRid(string $rid)` | The same, by the game's 8-hex id |
| `core()->npcs()->byName(string $name)` | Built (1.7.0). The same, for the NPC with this name, ignoring case; the lowest character id when names repeat; or null |
| `core()->npcs()->list(string $nameContains = '', int $limit = 100, int $offset = 0)` | Built (1.7.0). Registered NPCs as `{characterId, name}`, by name. `$nameContains` ignores case; `$limit` 1–500 |
| `core()->events()->recent(array $types = [], int $limit = 20, ?int $characterId = null)` | Newest context events first, in the shape of [core-events.md](core-events.md) |
| `core()->world()->location()` | `{locationId, name, hold, interior, weather, parentName, town, holdName}` of the player, or null before the game reported a location. `parentName`, `town` and `holdName` (1.14) come from chevo's location catalog, null when unknown ([below](#where-a-location-sits)). |
| `core()->world()->nearbyActors()` | Built (1.14). Who the game last saw around the player, outside any request, or null before it sent anything ([below](#nearby-actors)). |
| `core()->narrator()->name()` | The narrator's configured name |
| `core()->player()->summary()` | Built (1.7.0). `{characterId, name, race, gender, level, equipped, naked}`. `characterId` is always the constant `'player'` (`CoreService::PLAYER`): the player is not an NPC. `equipped` is the player's visible worn and held gear for this request as `{name, slot}`; `naked` is true when the game read the gear and nothing is worn in the `body` slot. `gender`, `equipped` and `naked` come from the request and are null outside a dialogue request. |
| `core()->relationship()->get(int $characterId, int\|string $otherId)` | Built (1.7.0). How the NPC sees another NPC, or the player with `'player'`: `{affinity, type, learned, loaded, detail, customInfo}`, or null. Private notes are never read. |

#### NPC profile fields

Built (API 1.8.0). `npcs()->get()`, `byRid()` and `byName()` also return:

| Field | Meaning |
|---|---|
| `personality`, `occupation`, `skills` | The authored texts, `''` when none |
| `plugin`, `basePlugin` | The placed reference's plugin and the base record's plugin: the mod the NPC comes from |
| `tasks` | Open reminder tasks in the active playthrough |
| `relationshipToPlayer` | `{affinity, type}`, or null |

These read the prompt profile, so an enabled extension's [biographies](manifest.md#content) show
here too (1.8.1). chevo stores no relationship tier label and no in-game AI package task; both are
later items.

#### Where a location sits

Built (API 1.14, capability `location_place`). A `location` event's `game.event.recorded` payload
gains `place`: `{parent, town, hold}`, each `{locationId, name}` from chevo's location catalog or
null. `town` is the location itself or its nearest parent marked `LocTypeCity` or `LocTypeTown`.
`place` is null for other events and for a location the catalog does not know.
`core()->world()->location()` gives the same names as `parentName`, `town` and `holdName`.

#### Nearby actors

Built (API 1.14, capability `nearby_actors`). `core()->world()->nearbyActors()` reads the newest event
the game sent with the scene (a dialogue line, an overheard line, a location change or an action), so
it is as old as that event.

- `eventId`, `gamets`: the event it was read from.
- `actors`: the NPCs chevo manages that were present, `{characterId, name, rid, role}`; the player is
  left out. `role` is how the event listed them, such as `speaker`, `listener` or `present`.
- `others`: the creatures and unmanaged actors a dialogue line saw nearby, as the game listed them:
  `{rid, name, distance?, is_creature, hostile, in_combat, dead, far}` plus `busy`, `restrained`,
  `unconscious` or `sleeping` when set. Empty for other events.

### Core data: write

Built (API 1.5; `tagEvent()` and `events()->tags()` in 1.7.0; the player as `$otherId` and
`setType()` in 1.7.2).

| Helper | What it does |
|---|---|
| `core()->recordEvent(string $name, array $actors, array $roles, array $payload): int` | Records `ext.<id>.<name>` from PHP, with the same rules as the game's `SendContextEvent`. Actors are character ids, or (1.12) `CoreService::PLAYER` (`'player'`), stored as the player (rid `00000014`) as the game's own events are. Returns the event id. The event reaches every extension that declared `game.event.recorded`, the recording one included. |
| `core()->addPrivateThought(int $characterId, string $text)` | Adds a private thought the NPC sees in its own prompt. |
| `core()->memories()->add(int $characterId, string $text, ?int $gamets = null)` | Adds a long-term memory for the NPC. Since 1.8.1 it belongs to the extension ([below](#memories-added-by-an-extension)). |
| `core()->memories()->list(int $characterId, array $options = []): array` | Built (1.14). The memories the NPC can recall now, newest first ([below](#listing-memories)). |
| `core()->relationship()->adjust(int $characterId, int\|string $otherId, int $delta, string $reason): ?int` | Built (1.7.2 toward the player). `$otherId` may be `CoreService::PLAYER`. `$delta` −20 to 20; the value stays within −100 to 100. See [below](#relationship-writes). |
| `core()->relationship()->setType(int $characterId, int\|string $otherId, string $type, string $reason): ?string` | Built (1.7.2). Sets the relationship type. See [below](#relationship-writes). |
| `core()->tagEvent(int $eventId, string $tag)` | Stores a tag (1–100 characters, 32 per event) for a core event in an extension-owned record. Core's own event rows never change. Read tags with `core()->events()->tags($eventId)`. False when the event is missing or full. |

#### Relationship writes

`$reason` is 1–200 characters and is written to the extension's log.

`adjust()`:

- Toward an NPC it moves the authored baseline at once.
- Toward the player it offers the change through the save's relationship checkpoints. The game
  applies it after the next fully spoken reply, and `get()` shows it from then on. The return value
  is the value once applied.
- It returns null and changes nothing when there is no qualified relationship load, another change
  still waits for the game, or the NPC is locked against automatic changes. It also returns null
  when a character or the playthrough is missing.
- Toward the player it keeps a learned type, and drops it when affinity crosses zero (`grateful` at
  0 or below, `suspicious` at 0 or above), as dialogue evaluation does.

`setType()`:

- Toward an NPC: any `RelationshipConfig::TYPES` value, at once.
- Toward the player: `neutral`, `grateful` or `suspicious`, offered and applied like `adjust()`.
- Returns the type, or null in the same cases as `adjust()`. Any other type throws
  `\InvalidArgumentException`.

Relationship Logs show changes toward the player with source `extension`.

#### Memories added by an extension

Built (API 1.8.1). `memories()->add()` stores the extension's id with the memory
(`core_memory.extension_id`; null for core's own).

- While the extension is not enabled (disabled, removed with its mod, switched off after failures,
  or uninstalled) no NPC recalls the memory. It is kept and comes back when the extension is enabled
  again.
- The Memories page still lists it.
- Memories added before 1.8.1 get their owner from their `source_key` when the migration runs.
- Later: seed memories shipped in the manifest. Add them from PHP for now, for example on
  `npc.registered`.

#### Listing memories

Built (API 1.14, capability `memory_list`). `core()->memories()->list()` returns the memories the NPC
can recall now in the active playthrough, newest first. It uses the same rule as dialogue recall: an
extension's memory is listed only while that extension is enabled, and nothing after the
playthrough's newest game time is listed.

| Option | Default | Meaning |
|---|---|---|
| `limit` | 50 | 1 to 200 memories per page |
| `offset` | 0 | Memories to skip, for the next page |
| `fromGamets`, `toGamets` | none | Keep memories whose game time lies between them, both included |
| `onlyMine` | false | Keep only the memories this extension added |
| `withEmbedding` | false | Add `embedding`: the stored 384-number vector, or null before it is embedded |

Each memory is `{id, text, gamets, gametm, sourceType, ownerCharacterId, characterIds, locationId,
tags, emotion, importance, memoryType, extensionId}`. The list is empty without an active playthrough
or for an unknown NPC. An unknown option or a value out of range throws `\InvalidArgumentException`.

### Talk to the game

Built (API 1.6, step 3). `game()` returns a `GameService`. Character ids are chevo ids; chevo maps them to
the game's actor ids.

```php
interface GameService
{
    public const NARRATOR = 'narrator';
    public const COURIER = 'courier';  // API 1.12: giveLetter() with no NPC sender
    public const PLAYER = 'player';    // API 1.12: giveLetter()'s recipient

    // One HUD line; with ['chat' => true] also a system line in CHIM's chat. False when dropped.
    public function notify(string $text, array $options = []): bool;

    // One unprompted line, as CHIM_API.RequestComment. $eventType is ext.<id>.<name> of this extension.
    // API 1.12: ['in_combat' => true] lets the game ask for it while the player fights.
    public function comment(int $speakerCharacterId, string $eventType, array $details = [], array $options = []): bool;

    // A dialogue turn with every dialogue hook (turnKind extension_turn). $speaker is a character id or
    // self::NARRATOR. Options: 'as_player' (first spoken as the player's line) and, API 1.13, 'rechat'.
    // A string third argument is 'as_player' (API 1.6). Returns the request id.
    // Throws GameNotConnectedException when no game is connected.
    public function startTurn(int|string $speaker, string $instruction, string|array|null $options = null): string;

    // API 1.13. A Director scene among 1-6 NPCs, in speaking order. Returns the moment id, or null when
    // dropped. Throws GameNotConnectedException when no game is connected or the game did not take it.
    public function director(string $instruction, array $characterIds): ?string;

    // Runs one of this extension's actions in game (manifest actions.<Name>.game). Returns the request id.
    public function runAction(int $actorCharacterId, string $action, ?int $targetCharacterId = null,
                              float $value = 0.0, array $arguments = []): string;

    // Sends CHIM_Ext_<snake>_<name> to Papyrus and to C++ listeners. False when dropped.
    public function sendModEvent(string $name, array $json = [], float $num = 0.0, array $options = []): bool;

    // Starts or ends a scoped override in game, as CHIM_API.BeginOverride and EndOverride.
    public function beginOverride(int $characterId, string $key, string $value, string $scopeId): bool;
    public function endOverride(string $scopeId): bool;

    // API 1.8.0. Speaks one fixed line without the LLM. False when dropped.
    public function say(int|string $speaker, string $text, array $options = []): bool;

    // API 1.8.0. Stops speech now and drops waiting lines: a character id, self::NARRATOR or 'all'.
    public function interrupt(int|string $target = 'all'): bool;

    // API 1.12. A readable letter for the player, sent as ext.letter. False when dropped.
    public function giveLetter(int|string $from, string $recipient, string $title, string $body, array $options = []): bool;
}
```

| Rule | Value |
|---|---|
| Missing game | `notify`, `comment`, `sendModEvent`, `say`, `interrupt`, `giveLetter` and the override calls return false. `startTurn`, `director` and `runAction` throw `GameNotConnectedException`. |
| Queueing | Nothing is queued across loads or disconnects, so a push never reaches the wrong save. |
| Delay | `notify`, `sendModEvent`, `say` and `giveLetter` accept `['delay_seconds' => 1..3600]`. chevo holds the push and drops it on a load or disconnect. |
| Rates | `notify` 4, `comment` 4, `say` 4, `interrupt` 4, `sendModEvent` 8, `giveLetter` 2, `director` 2 per 10 seconds per extension. More return false (`director`: null). |
| Lengths | `notify` 1–160 characters. `comment` details 2 KiB. `sendModEvent` JSON 4 KiB. `startTurn` instruction 1–4,000 characters, `as_player` 1–1,000 characters (Unicode characters, not bytes; the game checks the same rule). `director` instruction 1–1,000 characters. `say` text 1–500 characters. `giveLetter` title 1–120 characters on one line, body 1–4,000. |
| Wire | RPC methods `ext.notify`, `ext.comment`, `ext.turn`, `ext.action`, `ext.mod_event`, `ext.override` (step 3), `ext.say`, `ext.interrupt` (API 1.8.0, game API level 1), and `ext.letter`, `ext.director` (API 1.12 and 1.13, game API level 2) on the notify server allowlist and in `chim.dll`'s RPC dispatcher. Shapes in [game-api.md](game-api.md#wire-messages-step-3). |

`startTurn` runs the normal dialogue pipeline, so the speaker uses its own profile, memories and
voice, and the line is stored like any reply. It follows the unprompted-speech gap rules: it waits
while the player or another NPC is speaking.

### Full turns and Director scenes

Built (API 1.13, capabilities `full_turn` and `director_scene`; game API level 2).

Since 1.13 an NPC's `startTurn()` is a **full turn**. The game asks for it with the same
`dialogue.request` it sends for a typed player line to that NPC, naming the turn, so the turn runs
the player-turn pipeline:

- a reply of the NPC's normal length, with its own model and voice;
- the actions the game offers that NPC on a player line;
- every dialogue hook with `turnKind()` `extension_turn`, including `withForcedEmotion()` and
  `withForcedListener()`; `dialogue.request.received` is not run, because nobody spoke the line;
- a Rechat exchange when the game has Rechat on, unless `'rechat' => false`;
- the same cancellation as a player line: a newer player line or a load cancels the turn and drops its
  unspoken lines.

```php
$context->game()->startTurn($lydiaId, 'Warn the player about the bandits on the road.');
$context->game()->startTurn($lydiaId, 'Answer as a loyal housecarl.', ['as_player' => 'Lydia, are you with me?', 'rechat' => false]);
```

- With `as_player` the text is recorded and shown first as the player's own line, and the NPC answers
  it; the instruction is added to the reply as a direction.
- Without it nobody spoke: no player line is stored or shown, and the NPC speaks first, following the
  instruction.
- The narrator's turn is unchanged: one narration line. `claim()` and `followUp()` turns stay short
  lines with their own word limit. Use `comment()` for a short line with no actions.
- A game older than level 2 asks for a full turn the old way and gets that short line.
- An unknown option, a non-bool `rechat` or text out of range throws `\InvalidArgumentException`
  before anything is pushed.

The game sends the turn back with `dialogue.text` equal to the push's `line` (the `as_player` text,
or `...` when there is none). The server takes the turn once, for that load and NPC, and only when the
text matches; any other text uses the turn up. `...` is never shown, voiced, stored or quoted to the
model. Wire details are in [game-api.md](game-api.md#asking-for-a-waiting-turn).

`director($instruction, $characterIds)` starts a Director scene among 1 to 6 NPCs, in speaking order:

- chevo stores it as a director moment of source `extension` and sends `ext.director`.
- The game starts it when the floor is free with the ordinary `dialogue.director.scene` request
  carrying that `moment_id`, as for an automatic scene. The Director plans it with each actor's offered
  actions.
- It needs Director Mode and a Director model, not the automatic director's switch. Without them it
  returns null and pushes nothing. With Director Mode on but no Director model, chevo warns once per
  process.
- The moment lives 120 seconds and is used once.
- An empty or too large cast, a repeated NPC or an unknown NPC throws `\InvalidArgumentException`.

### Letters

Built (API 1.12, capability `give_letter`; game API level 2).

```php
$context->game()->giveLetter($lydiaId, GameService::PLAYER, 'A sealed letter', $text);
$context->game()->giveLetter(GameService::COURIER, GameService::PLAYER, 'Notice from the Jarl', $text, ['delay_seconds' => 30]);
```

- `$from` is the NPC who wrote it, or `GameService::COURIER` for no NPC sender. `$recipient` is
  `GameService::PLAYER`, the only recipient.
- The game gives the player the same readable note Background Life letters use. It finds a letter's
  text by its title, so chevo adds ` 2`, ` 3`… to a title that a Background Life letter of the
  playthrough, or an extension letter of the last two days, already has. Make titles distinctive.
- `delivery`: `courier` (default) hands the note to the game's courier. `hand` has a nearby NPC sender
  give it to the player directly; the game falls back to the courier when the NPC is not near.
  `COURIER` with `hand` is refused.
- Returns false when no game is loaded, the NPC is unknown to the game, or the game did not take it.
- NPCs do not remember it. Record it with `core()->recordEvent()` when they should.

### Comments while fighting

Built (API 1.12, capability `comment_in_combat`; game API level 2).
`game()->comment($npcId, $event, $details, ['in_combat' => true])` sends `"in_combat": true` with
`ext.comment`, so the game asks for the line while the player fights. The game's own
`CHIM_API.RequestCommentInCombat` does the same. The game then sends `"in_combat": true` on its
`dialogue.extension_comment` request, and `ExtensionCommentPayload::$inCombat` says so, so the prompt
can keep it to a short cry. A value that is not a bool is refused.

### Comment results

Built (API 1.12, capability `comment_result`; game API level 2). For every comment it asked for
(`RequestComment`, `RequestCommentInCombat`, `requestCommentEx` or `ext.comment`), the game reports
once how it ended, with `POST /api/v1/extensions/comment-result`. chevo then queues
`extension.comment.completed` for the extension that owns the event type only.

| Field | Meaning |
|---|---|
| `status` | `spoken` (the line played), `skipped` (the game or chevo wrote none: a busy floor, a cooldown, combat without `in_combat`, a `skip()`), `failed` (a written line never played) |
| `reason` | Optional, lowercase `a-z0-9_`, at most 40 characters, such as chevo's skip reason or the game's own |
| `requestId` | The `ext.comment` push's request id, or null for a comment the game started; that push's stored row moves to `succeeded`, `skipped` or `failed` |
| `chainId` | The `dialogue.extension_comment` chain id, or null when none was sent |
| `inCombat` | Whether the comment was asked for in combat |

Nothing deduplicates: the game reports each comment once.

### Fixed lines and interrupts

Built (API 1.8.0; game side level 1).

`say(int|string $speaker, string $text, array $options = [])`:

- `$speaker` is a character id or `GameService::NARRATOR`. `$text` is 1–500 characters.
- chevo voices it with the speaker's own voice, connector and filter (`tts.text` runs). The narrator
  uses the shipped narrator's voice. A failed voice sends the text only.
- Options: `voice` (false sends text only), `delay_seconds` (1–3600).
- The line is not written to the history. Use `core()->recordEvent()` when NPCs should remember it.
- Synthesis blocks, so call it outside filters the game waits on.
- Throws `\InvalidArgumentException` for a bad speaker, text or option.

`interrupt(int|string $target = 'all')` stops speech now and drops waiting lines: one NPC,
`GameService::NARRATOR`, or `'all'`. Throws `\InvalidArgumentException` for a bad target.

Wire shapes, with the usual `playthrough_id`, `session_id`, `extension_id` and `request_id`:

```json
{"method": "ext.say", "params": {"speaker": {"actor": {"plugin": "Skyrim.esm", "refid": "000A2C94"}, "character_id": 12}, "text": "Mmm.", "audio_file": "3f2a….wav"}}
{"method": "ext.say", "params": {"speaker": {"narrator": true}, "text": "The wind howls.", "audio_file": ""}}
{"method": "ext.interrupt", "params": {"target": {"all": true}}}
{"method": "ext.interrupt", "params": {"target": {"narrator": true}}}
```

`audio_file` is fetched like a dialogue result's `speech.audio_file`; `""` means text only. What the
game does with each push is in [game-api.md](game-api.md#server-to-game).

### Actions

**Built (1.2): server actions.** An action NPCs may pick in dialogue:

- `ActionProvider`: `name()`, `description(ContextSectionsPayload)` (return null to hide it this
  turn) and `chosen(DialogueReplyPayload)`.
- `VersionedActionProvider` adds `declaration(): ActionContract` and
  `execute(ActionCall): ActionOutcome`. Arguments `target` and `item` are checked before
  `execute()`. `ActionMetadataOptIn` makes the label, description and up to 8 typed values
  editable by the user.
- `ActionOutcome::accepted(?string $message, array $data)` may replace the spoken line. It cannot
  reach the game.
- The extension must declare `dialogue.context.sections` and list the wire name in
  `provides.actions`, or (API 1.10) give it a key in the manifest `actions` object. Before API 1.6
  it also needed `dialogue.reply.parsed`. The server id is
  `<id>/<WireName>`.

**Built (API 1.6, step 3): actions that run in game.** Add the manifest
[`actions`](manifest.md#actions) entry:

1. The NPC picks the action. Core checks `available_to`, `cooldown_seconds` and `cooldown_scope`
   (API 1.8.0: per acting NPC, or across every NPC) before offering it.
2. With `confirmation: "prisma_action"`, the player sees Allow and Cancel. Cancel ends it with
   status `skipped`.
3. chevo runs `execute()`. Its `ActionOutcome` may carry `ActionOutcome::accepted(..., data)`; the
   data goes to the game as the action's arguments.
4. With `game.script`, `chim.dll` calls that script's `OnChimAction`
   ([game-api.md](game-api.md#actions-run-in-game)). The script answers with
   `CHIM_API.CompleteRequest`, or the request expires after 15 seconds.
5. chevo fires `extension.action.completed`. A `followUp()` there makes the NPC speak once.

`game()->runAction()` starts step 4 directly, without dialogue.

#### Later results

Built (API 1.8.0). An action may report more than one result: `POST /api/v1/extensions/action-result`
again with the same `request_id`, within 600 seconds of sending.

- Each result runs `extension.action.completed` again, with `firstResult` false for later ones.
- The answer carries `first_result`.
- In game, `CompleteRequest` reports a request once. The game API has no call for a later result
  yet, so a later result comes from your own code posting to the endpoint.

### Overrides

Built (API 1.6, step 3). Scoped changes to how core treats one NPC, for scenes:

| Key | Value | Effect |
|---|---|---|
| `mute` | `"true"` | The NPC says nothing: no replies, comments or barks. Core skips it as a speaker. |
| `busy` | `"true"` | Same as busy mouth, and the server is told, so it does not pick the NPC. |
| `listen_distance` | game units, `"64"` to `"4096"` | Replaces `[Context] ListenDistance` around this NPC. |
| `comment_cooldown` | seconds, `"0"` to `"3600"` | Replaces the comment cooldown for this NPC. |

- Start with `game()->beginOverride()` or `CHIM_API.BeginOverride`. End with the same `scopeId`.
- Every override ends on `EndOverride`, a game load or a cell change. A scene that ends badly can
  never leave the user's settings changed.

### Routes

Built (1.0). `route('GET', 'blessings/{id}', $handler)` answers `/api/v1/ext/<id>/blessings/12`.
The handler gets `ExtensionRoute` (`method`, `path`, `parameters`, `body`, `query`, `json()`) and
returns `Payload\ApiResponse(status, body)`. Routes use chevo's local API, which has no
authentication.

#### Routes from the extension's own plugin

Built (API 1.12, capability `game_route_bridge`; game API level 2). An extension's own SKSE plugin
calls its routes through CHIM's connection with `ChimApiV1::callRoute`
([game-api.md](game-api.md#route-calls-level-2)). `chim.dll` posts `POST /api/v1/extensions/route`:

```json
{"playthrough_id": "…", "session_id": "…", "extension_id": "my-plugin",
 "method": "POST", "path": "cases/12", "query": {"page": "2"}, "body": {"verdict": "guilty"}}
```

- `method` is `GET`, `POST`, `PUT`, `PATCH` or `DELETE`. `path` is what follows `/api/v1/ext/<id>/`
  (at most 512 bytes, no `?`). `query` is an object of strings (optional).
- `body` (optional): a JSON string reaches the route as written; any other JSON value reaches it
  encoded as JSON, so `json()` reads it. The whole request is at most 64 KiB.
- The route runs as for `/api/v1/ext/<id>/`, after `app.boot`. `ExtensionRoute::$game` is
  `{playthrough_id, session_id}` and `fromGame()` is true; a direct HTTP call has `game` null.
- Answers: `200 {"type": "extensions.route", "status": <the route's status>, "body": <the route's body>}`;
  `404 {"error": "not_found"}` when the extension is not enabled or has no matching route;
  `409 {"error": "stale_session"}` for another load; `400 {"error": "bad_request"}`;
  `500 {"error": "internal_error"}`. An empty PHP array body arrives as `[]`, not `{}`.

### Workers

Built (1.0). A class implementing `Chevo\Workers\WorkerInterface` (`name()`, `description()`,
`pendingUnits()`, `run(WorkerLimits): WorkerReport`), listed in `provides.workers` or (API 1.10)
as a key of the manifest `workers` object. The supervisor
runs it as `php bin/worker.php <id>:<name>`. Its exceptions count as extension failures.

- Built (step 1): the supervisor picks up new and removed workers without a restart.
- Built (API 1.8.0): interval workers. `"workers": {"<name>": {"interval_seconds": 5..86400}}` in
  the manifest ([manifest.md](manifest.md#workers)) runs that worker on the interval, whatever its
  last run found. Others keep the supervisor's usual wait.
- Built (API 1.8.0): `context()->wakeWorker(string $name): bool` asks the supervisor to run one of
  the extension's workers soon, for example after a route stored new work. It writes a file under
  `cache/worker-wake/`. False when the signal could not be written; the worker then runs on its
  usual plan. Throws `\InvalidArgumentException` for a worker not in `provides.workers`.
- After deploying chevo 1.8, run `php bin/extensions.php rebuild` once so the compiled registry
  carries `requires` and the worker intervals.

#### Persistent workers

Built (API 1.14, capability `persistent_workers`). `"workers": {"irc": {"kind": "persistent"}}` in the
manifest ([manifest.md](manifest.md#workers)).

- The supervisor runs it as one long `php bin/worker.php <id>:<name> --persistent` process. `run()`
  gets `WorkerLimits` with no unit or time limit: loop until `$limits->stopRequested()` is true, then
  return. A blocking read should time out every few seconds so the loop sees it.
- When it exits for any reason it starts again after 5 seconds, doubling with each exit that came
  within a minute of its start, up to 5 minutes.
- Switching the extension off, uninstalling or upgrading it, or changing its settings builds a new
  registry. The supervisor then sends SIGTERM to every persistent worker, kills one still running
  5 seconds later, and starts the ones still enabled again with fresh code and settings.
- Its error output goes to `log/persistent-<id>-<name>.log`, emptied at each start. The supervisor
  heartbeat (`cache/worker-supervisor.json`) lists it under `persistent` with its pid, restarts and
  last exit.
- `wakeWorker()` does nothing useful for it; it is already running.

### Services between extensions

Built (API 1.8.0).

- List service names in `provides.services` (lowercase snake_case, `^[a-z][a-z0-9_]{0,63}$`).
- Offer one in `register()`: `$registrar->service('scenes', $object)`.
- Another extension gets it in a handler: `$context->service('my-scenes', 'scenes')`. That extension
  must be in its `requires`, or (API 1.14) its `suggests`, so it loads first when present. Null when
  it is missing, not enabled, outside the suggested range, or offers no such service: always check
  for null with `suggests`. Throws `\InvalidArgumentException` when the id is in neither.
- Keep the object's methods small and stable: it is that extension's public API.

## Errors and exceptions

| Exception | When |
|---|---|
| `\InvalidArgumentException` | Bad argument: undeclared setting, too-long text, unknown section anchor, a worker not in `provides.workers`, a service id in neither `requires` nor `suggests`, a bad `startTurn()` option or `director()` cast, a bad `memories()->list()` option. |
| `\LogicException` | Before API 1.10: a missing permission, for example `tts()` without `tts.call`. Since 1.10 permissions are ignored. |
| `GameNotConnectedException` (built, API 1.6) | `startTurn`, `runAction` or (1.13) `director` with no game connected. |
| `LlmCallFailedException` (built, API 1.5) | Every connector route failed. |

A throw inside a handler counts as one failure of the extension ([lifecycle](#lifecycle)).

## Content shipped as files

Built (API 1.8.0 lore, 1.8.1 biographies). `content.lore` and `content.bios` in the manifest ship
Oghma articles and NPC biographies without PHP. Rules are in [manifest.md](manifest.md#content).

## Testing

Built (API 1.8.2). `Chevo\Testing\ExtensionTestCase` runs an extension's handlers in PHPUnit without
a database. See [author-kit.md](author-kit.md).
