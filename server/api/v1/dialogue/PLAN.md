# Dialogue API Plan

## 1. Purpose

The dialogue API receives a player dialogue request from the Skyrim DLL,
generates one or more NPC responses through the configured LLM and TTS
drivers, and publishes each completed response through `MessageHandler`.

The HTTP request from the DLL must remain short. The DLL sends the input,
receives an acknowledgement containing the generated request identifier, and
then receives WebSocket notifications for individual completed message IDs.
The DLL retrieves each completed message explicitly through the API.

The dialogue flow is:

```text
POST /api/v1/dialogue/request
    |
    +-- persist DialogueRequest
    +-- MessageHandler::createRequest()
    +-- cancel older dialogue work in the same scope
    +-- enqueue one or more pending message records
    +-- start LLM generation
    |
    +-- generate TTS directly through TTSWrapper
    +-- complete one dialogue message with text and audio metadata
    +-- notify notify-server with its message ID
```

Ordinary dialogue and automatic Rechat capture the responding NPC's
[reply preferences](../../../managers/ConfigManager/README.md#dialogue)
for each turn. The instructions apply to the spoken JSON message field.

The dialogue API does not expose provider-specific behavior. It uses
`LLMWrapper`, `TTSWrapper`, `MessageHandler`, and application-facing system
entities.

## 2. Scope

This component includes:

- the `POST /api/v1/dialogue/request` route;
- validation and normalization of the DLL request;
- persistence of the original request;
- translation points for runtime IDs (`rid`) to stable `character_id` values;
- cancellation of older dialogue work;
- LLM dialogue generation using `LLMWrapper`;
- TTS generation using `TTSWrapper`, without `MessageHandler`;
- construction of `dialogue.result` payloads;
- publication and notification of completed message records;
- tests for the request, orchestration, cancellation, and output contracts.

This component does not include:

- WebSocket transport implementation;
- direct access to Doctrine repositories or DAOs;
- provider-specific HTTP calls;
- background-worker scheduling;
- final runtime-ID to `character_id` lookup logic, which is a separate
  integration concern and must be added without changing the DLL contract.

## 3. Relevant Existing Components

The implementation must follow these project decisions:

- `api/index.php` remains the API v1 router and the application entry point is
  [index.php](/var/www/html/chim/index.php).
- Database access is initialized through `Database::boot()`.
- Top-level API code uses system entities and never calls DAOs directly.
- The two-layer entity convention is documented in
  [core/dbmanager/PLAN.MD](/var/www/html/chim/core/dbmanager/PLAN.MD).
- `MessageHandler` generates `request_id` values and owns queue state.
- `LLMWrapper` is the only public entry point for LLM connectors.
- `TTSWrapper` is the only public entry point for TTS connectors.
- The queue contract is documented in
  [MessageHandler/PLAN.md](/var/www/html/chim/managers/MessageHandler/PLAN.md).
- The end-to-end reference is
  [llm-dialogue-queue-example.php](/var/www/html/chim/tests/llm-dialogue-queue-example.php).

New PHP files must use `declare(strict_types=1);`, PSR-12 formatting, explicit
visibility and types, and English file/method comments as required by
[coding-standards.txt](/var/www/html/chim/coding-standards.txt).

## 4. Request Contract

The route accepts `POST` JSON at:

```text
/api/v1/dialogue/request
```

The request type must be `dialogue.request`. The initial input shape is:

```json
{
  "type": "dialogue.request",
  "playthrough_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
  "session_id": "9c41d7a2-5e83-4b6f-8a10-7d2e4f9b3c58",
  "gamets": 1681783040,
  "gametm": 2967478298665300,
  "chain_id": "chain_01JXYZ",
  "location": {
    "name": "The Bannered Mare",
    "location_rid": "0001605E",
    "cell_rid": "AB0002F2",
    "interior": true,
    "hold": "Whiterun Hold",
    "weather": "rain",
    "passages": ["Exit to Skyrim"]
  },
  "actors": {
    "present": [
      {
        "rid": "FF000014",
        "name": "Tonhir the Merchant",
        "distance": 93.06,
        "is_creature": false,
        "managed": true
      },
      {
        "rid": "00000014",
        "name": "Varek",
        "distance": 0,
        "is_creature": false,
        "managed": false
      }
    ],
    "companions": [
      {
        "rid": "FF000014",
        "name": "Tonhir the Merchant"
      }
    ],
    "nearby": [
      {
        "rid": "0003B547",
        "name": "Giant",
        "distance": 3120.46,
        "is_creature": true,
        "dead": false,
        "hostile": true,
        "in_combat": false,
        "far": true
      }
    ]
  },
  "crosshair_target": {
    "rid": "FF001234",
    "name": "Iron Sword",
    "form_type": "WEAP",
    "distance": 65.4
  },
  "dialogue": {
    "speaker_rid": "00000014",
    "speaker_name": "Varek",
    "text": "Look at this",
    "mood": "happy",
    "emotion": null,
    "input_mode": "standard"
  },
  "routing": {
    "target_mode": "direct",
    "listener_rid": "FF000014",
    "listener_name": "Tonhir the Merchant",
    "audience_radius_units": 2368,
    "source": "plugin_player_routing_v2",
    "reason": "nearest"
  },
  "listener_inventory": {
    "owner_rid": "FF000014",
    "items": [
      { "name": "Iron Sword", "count": 1, "equipped": true },
      { "name": "Bread", "count": 2, "equipped": false }
    ],
    "gold": 120,
    "truncated": false
  },
  "condition_snapshot": {
    "session_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
    "gamets": 2018472960,
    "gametm": 1234567890123,
    "player": {
      "owner_rid": "00000014",
      "health": { "current": 42.5, "max": 150.0 },
      "stamina": { "current": 100.0, "max": 100.0 }
    },
    "listener": {
      "owner_rid": "FF000014",
      "health": { "current": 80.0, "max": 80.0 },
      "stamina": { "current": 12.0, "max": 60.0 },
      "magicka": { "current": 50.0, "max": 50.0 }
    }
  },
  "options": {}
}
```

Validation rules:

- The body must be valid JSON and an object.
- `type` must equal `dialogue.request`.
- `playthrough_id` names the playthrough the line was spoken in and
  `session_id` the load the DLL is playing: a random UUID the DLL creates for
  every load and new game (see `managers/SaveState/README.md`, "Session
  ID"). A session is per load, not the playthrough's identity. Both are
  required and are never filled in from what the server follows now:
  - missing, an explicit `null` or a value that is not an 8-4-4-4-12 hex
    UUID: `400`;
  - the UUIDs are trimmed and lowercased, the form the DLL compares, before
    they are checked, stored and echoed;
  - `load_generation` or `client_load_id` (the retired load fence of an
    older DLL): `400` naming the field.
  The playthrough must be the active one (section 12), otherwise
  `409 {"error": "inactive_playthrough"}`. The server stores `session_id`
  only inside the request and echoes it on every result (section 10).
- `gamets` and `gametm` are required non-negative integers set by the DLL,
  not server timestamps:
  - `gamets` is Skyrim's `GameDaysPassed` × 10,000,000 as an integer (the
    old CHIM scale), not seconds. `gamets` × 0.0000024 gives game hours.
  - `gametm` is the PC's monotonic clock (`std::chrono::high_resolution_clock`)
    in nanoseconds since boot. It is not game time: it only orders events
    within one `gamets` and resets on reboot.
- `chain_id` must be a non-empty bounded string. It is generated by the DLL;
  the server never creates or changes it. The DLL makes a new `chain_id` for
  every player line, so it ties one exchange (the player line, its reply and
  its rechats) together, not a whole conversation; do not group a
  conversation by it.
- `dialogue.text` must be a non-empty bounded string.
- `dialogue.speech_mode` (optional) is how loudly the player spoke the line:
  `whisper`, `close` (a low voice the group around the player hears),
  `normal` or `shout`. `dialogue.player_mood` (optional) is the
  player's mood: `neutral` or one of the memory emotions (`happy`, `sad`,
  `angry`, `fearful`, `surprised`, `disgusted`, `calm`, `amused`, `proud`,
  `grateful`, `hopeful`, `worried`, `ashamed`, `affectionate`, `curious`).
  Values are compared exactly; any other value, an explicit `null` included,
  is `400`. `normal` and `neutral` count as absent.
  `dialogue.player_mood_custom` (optional) is a mood the player typed: a
  string of 1 to 80 characters after trimming outer spaces, valid UTF-8, on
  one line and without control characters. Anything else, an explicit `null`
  included, is `400`, and so is a request that also carries
  `dialogue.player_mood`. `dialogue.compliance` (optional) is the chat's
  Cheat Mode: `obey` only, and only on a line with `input_mode` `standard` or
  `voice`; any other value or input mode is `400`. The text is then the
  player's direction for the NPC ("Alva feels hot"), not something the player
  says: no `player_line` result is queued, so it gets no subtitle and no
  voice, and no history event is recorded, so no later prompt or memory has
  it. It stays only in the stored request. This turn's prompt gives it as a
  direction the NPC acts out as their own idea, with no refusal, bargaining
  or price, using an offered action when one does it
  (`managers/PromptManager/README.md`). The game sends it only after health reports
  `server.capabilities.player_compliance`. A Cheat Mode line always offers
  actions. With
  `dialogue.action_resolution` `two_step`, only the first call carries the
  rule and the resolver maps the intent as usual. Cheat Mode stays inside
  the roleplay: it is never offered a console command (see "Console
  commands"). A whispered, close or shouted
  line and a mood are named after the quoted line of the ordinary turn
  (`managers/PromptManager/README.md`, "The line the turn answers"); scene
  turns and Rechat do not use them. They are kept only in the stored request
  (`request_payload`), not in the player line's history event. How far the
  line is heard is decided by the game.
- `dialogue.auto_chat` (optional) asks for [Auto Chat](#auto-chat): the JSON
  literal `true` on a `standard` or `voice` player line to another actor.
  Any other value, or the field on any other line, is `400`.
- `dialogue.speaker_rid` and `routing.listener_rid` must be valid runtime ID
  strings when the selected routing mode requires them.
- Numeric fields must be finite and within configured limits.
- `actors.present`, `actors.companions`, and `location.passages` must be
  arrays when present.
- `actors.nearby` (optional) lists the other loaded actors near the player
  that the plugin does not manage or that are too far to listen: creatures,
  enemies and bodies, within the DLL's `[Context] NearbyDistance`.
  `NearbyCreatures` keeps the entries with a valid rid and a name, not the
  player, nearest first and at most 12; anything else is skipped, never an
  error. They have no `character_id`, so they never enter
  `characters_present`.
- `location` must be an object when present. Its `name`, `location_rid`,
  `cell_rid`, `interior`, `hold` and `weather` are optional, are checked by
  `LocationObservation` before and after plugins change the request (400
  when invalid, including `null`), and are stored in their canonical form.
  The rids are runtime FormIDs of the session, never a location identity.
- `listener_inventory` is optional: what the routing listener carried when
  the DLL sent the line, read once by `ActorInventory` for every typed and
  push-to-talk player line. Missing means unknown, never empty. When present
  it is checked by `InventoryObservation` before and after plugins change
  the request (400 when invalid, including `null`):
  - `owner_rid` is a FormID; `items` is a list of at most 64
    `{name, count, equipped}` objects; `name` is trimmed, non-empty, at most
    160 UTF-8 bytes and free of control characters; `count` is an integer
    from 1 to 2147483647; `equipped` and `truncated` are booleans; `gold` is
    an integer from 0 to 2147483647, or `null` (unknown) only when
    `truncated` is true.
  - The canonical snapshot is at most 16384 bytes of compact JSON with
    unescaped Unicode, slashes and line terminators.
  - `truncated` is true when the game had more stacks than its 500-stack
    reader limit (then gold and equipped items may be missing) or when the
    DLL left items out to stay within 64 items or 16384 bytes. Items the game
    does not list, such as unresolved leveled lists and non-playable gear,
    are never included, so an empty list means "nothing the game could
    list".
  - Ownership, compared in canonical `RuntimeId` form: before plugins,
    `owner_rid` must equal `routing.listener_rid`, the speaker must be the
    player and the listener must not be (otherwise 400). The owner, speaker
    and listener are frozen then. After `dialogue.request.received`, a
    snapshot a plugin added, or one whose owner, speaker or listener
    changed, is dropped with an INFO log, never relabelled.
  - Unknown keys are dropped: the stored request keeps only the canonical
    snapshot. It is not an inventory store: nothing else reads it, and the
    request row and each queued message copy it under the normal request
    retention, so one request keeps at most (2 + reply lines) × 16 KiB of it.
  - The prompt uses it only when the listener resolves to a character
    (section 8).
- `condition_snapshot` is optional: the player's health and stamina and the
  routing listener's health, stamina and magicka, read once by the DLL's
  `ActorCondition` for every typed and push-to-talk player line. Missing,
  like any missing actor or value inside it, means unknown, never healthy or
  zero. When present it is checked by `ConditionObservation` before and
  after plugins change the request (400 when invalid, including `null`):
  - `session_id` is a UUID (trimmed, lowercased); `gamets` and `gametm` are
    non-negative integers. `player` (`health`, `stamina`) and `listener`
    (`health`, `stamina`, `magicka`) are optional objects, each with an
    `owner_rid` FormID. Each value is an object with `current`, a finite JSON
    number, and `max`, a finite JSON number above zero. Numbers sent as text,
    booleans, `null`, a missing half or a list are refused. A negative
    `current`, or one above `max`, is kept as sent.
  - The DLL leaves out an actor that is missing, deleted, disabled, dead or
    not loaded, any value whose numbers are not finite or whose maximum is
    not above zero, and every value when the read does not run on the
    engine's main thread. It sends no snapshot when nothing is known. The
    maximum is the permanent value plus the temporary modifier; it has not
    yet been compared with the HUD in game.
  - The canonical snapshot is at most 1024 bytes of compact JSON.
  - Ownership and origin, compared in canonical form: before plugins the
    speaker must be the player and the listener must not be,
    `player.owner_rid` must equal the speaker, `listener.owner_rid`
    `routing.listener_rid`, and `session_id`, `gamets` and `gametm` those of
    the request (otherwise 400). These are frozen then. After
    `dialogue.request.received`, a snapshot a plugin added, or one whose
    actors, speaker, listener, session or times changed, or which gained or
    lost an actor, is dropped with an INFO log, never relabelled.
  - Unknown keys are dropped: the stored request keeps only the canonical
    snapshot, under the normal request retention like `listener_inventory`,
    so one request keeps at most (2 + reply lines) × 1 KiB of it. It is not
    stored as NPC state and adds no event.
  - The prompt uses it only for a line from the player to a resolved
    physical NPC with a character ID, placed or runtime (FF) (section 8).
- Unknown fields may be preserved in the stored request payload, but reserved
  server fields must not be accepted as caller-controlled values.
- The input size and nesting depth must be bounded before decoding into
  application objects.
- Trailing commas and other non-JSON syntax must be rejected rather than
  silently repaired.

The API should preserve the original request JSON for diagnostics and replay,
subject to configured size and retention limits. Secrets must not be accepted
in the request payload.


### Listener spells

New clients may attach `listener_spells` to direct typed or voice dialogue
from the player. It carries `owner_rid`, `session_id`, `gamets`, `gametm`,
`complete`, and a list of `spells` with runtime `rid`, `name`, and optional
source `plugin`. The listener must resolve to the admitted NPC, distinct
from the admitted player. Missing data is unknown. An incomplete capture
cannot establish that the NPC lacks an absent spell.

The endpoint removes this field before request hooks and storage. A hook
that changes the speaker, listener, session, times, input mode or target
mode cannot carry the observation to its new route. After the normal prompt
is rendered, the endpoint adds one JSON reference for this turn. The
reference stays out of provider payload diagnostics; `core_llm_request_log` keeps it. Ordinary dialogue
output and its existing history behavior are unaffected.

The wire limit is 128 spells and 24 KiB. The prompt keeps up to 32 spells
and 6,000 characters including framing. Whole names mentioned in the
player's line sort ahead of the deterministic remainder. Truncation
clears the completeness flag. Equal names with different runtime IDs
are marked ambiguous. Optional [descriptions](../../../resources/spell-descriptions/README.md)
use a matching origin and active manifest prefix only.

Deploy the server first and roll back the client first. An older server
can persist an unknown top-level field. An older client omits the observation.


## 5. Runtime IDs and Character IDs

The DLL does not know database `character_id` values. It sends runtime IDs
(`rid`) that can change between playthroughs or game sessions.

The request entity and application model must therefore support both values:

- `speaker_rid` and future `speaker_character_id`;
- `listener_rid` and future `listener_character_id`;
- actor and target `rid` values, with corresponding stable IDs when resolved;
- `cell_rid` and any future stable cell identifier.

The initial implementation must store the supplied runtime IDs exactly and
leave stable ID columns nullable until the translation service is available.
The translation boundary must be explicit, for example:

```text
DLL rid -> runtime/session lookup -> stable character_id
```

The API must not pretend that a runtime ID is a stable database ID. If a
required lookup cannot be resolved, the request must return a clear validation
or domain error rather than silently using the wrong character.

## 6. Dialogue Request Entity

Create a Doctrine-mapped entity using the existing two-layer convention:

```text
core/entities/base/AbstractDialogueRequest.php
core/entities/system/DialogueRequest.php
core/dbmanager/dao/DialogueRequestDAO.php
```

The entity should store the request envelope and the fields needed for
querying and cancellation. The exact column set must be reviewed against the
database prototype, but should include:

| Field | Purpose |
|---|---|
| `id` | Internal request row identifier |
| `request_id` | ID generated by `MessageHandler` |
| `request_created_at` | Timestamp assigned by `MessageHandler` |
| `request_type` | `dialogue.request` |
| `gamets` | `GameDaysPassed` × 10,000,000 as an integer (not seconds) |
| `gametm` | PC monotonic clock (`high_resolution_clock`) in ns since boot, from the DLL; orders events within one `gamets` |
| `chain_id` | Exchange chain generated by the DLL (new for every player line) |
| `speaker_rid` | Runtime ID supplied by the DLL |
| `speaker_character_id` | Nullable stable character ID |
| `listener_rid` | Runtime ID supplied by the DLL |
| `listener_character_id` | Nullable stable character ID |
| `input_mode` | Dialogue input mode |
| `routing` | JSONB routing data |
| `location` | JSONB location data |
| `actors` | JSONB actor context |
| `crosshair_target` | JSONB target context |
| `options` | JSONB caller options after validation |
| `request_payload` | Original validated JSON request |
| `created_at` | Server persistence time |
| `completed_at` | Time the dialogue orchestration completed |
| `cancelled_at` | Cancellation time, if cancelled |
| `status` | Request orchestration state |

The response queue remains in `core_message_queue`; dialogue requests and
outgoing response messages must not be combined into one table.

The system entity exposes domain operations such as:

- creating a request from validated input;
- finding a request by `request_id`;
- marking the request completed or cancelled;
- resolving or attaching stable character IDs when that feature is available.

Application code must not call `DialogueRequestDAO` directly.

## 7. MessageHandler Usage

When the API accepts a new player input:

```php
$request = $messages->createRequest('player', $playerLine);
$messages->cancelOlderRequests($request);

$dialogueMessage = $messages->enqueue($request, 'dialogue');
```

The `player` scope belongs to this endpoint only. `POST /api/v1/user/input`
uses its own `user_input` scope, so neither endpoint cancels the other's
undelivered messages; a save load cancels both scopes.

`MessageHandler` generates the request ID and request timestamp. Every
response for this input uses the same request context while retaining a
different message ID.

The initial implementation should create only the dialogue message record
before starting provider work. TTS is an internal provider operation and must
not create a `MessageHandler` record.

When the LLM and TTS results are ready:

```php
$audio = $tts->process($job);
$messages->complete($dialogueMessage->id, $dialoguePayloadWithAudio);
```

`complete()` persists the final JSON payload, including the text and audio
metadata, and notifies `notify-server` after the transaction commits. TTS
completion itself is not a queue event.

If one LLM response is split into multiple independently deliverable speech
segments, create a new `MessageHandler` request context for each response
unless the queue API explicitly supports a child response operation. Each
segment receives a different message ID. The original request ID must remain
available as `origin_request_id` for correlation.

## 8. LLM Generation

The messages come from `buildPromptMessages()`: `ContextManager::buildContext()`
for the listener NPC in the request's original `playthrough_id` (history
limits from `ConfigManager`; location, nearby actors, companions and
crosshair target from the request, and `listener_inventory` when the listener
resolved to a character), rendered by `PromptManager`. `condition_snapshot`
reaches the context only through `promptCondition()`: the speaker must be the
player, the listener a resolved physical NPC with a character ID (placed or
runtime FF, never the player or unresolved), and the snapshot must still name
both and the request's session and times. The NPC's condition then replaces
the stored one in its profile copy (empty when unknown, always replaced) and
the player's becomes `<player_condition>`; see
`managers/PromptManager/README.md`. The short
fallback prompt of `buildLlmMessages()` remains for a missing playthrough,
which an admitted request no longer has.

An ordinary player line or a Rechat follow-up of a conversation
(`conversation_id`) to the admitted, resolved NPC may get one scene tone cue
(`SceneClassifier`, on by default; see
`managers/DecisionManager/README.md#scene-classification`). The classifier
reads the player's current line and at most 8 delivered lines of the same
conversation taken from the context `buildPromptMessages()` already loaded
(300 characters a line, 3 KB in all), within 1000 ms and with no lock held.
It runs after the reply and its action are published and keeps the genre on
the reply's event (`scene_genre`); the next turn of the conversation uses it.
Only a Multichat follow-up asks before its reply, because the same decision
picks its timing. A server-written
cue for an allowlisted genre is inserted as one user message before the
answer format, after the prompt plugin hook; any failure or stale turn
only leaves it out. Observations, books, action readings and companion
comments never get one, and nothing changes in the request, the result or
the stored events.

Use `LLMWrapper`, never a concrete driver:

1. Load the configured connector through `LLMWrapper::fromConnectorId()`.
2. Build an `LLMRequest` with the dialogue context and
   `DialogueResponseParser`.
3. Use streaming `run()` when progressive dialogue fragments are useful.
4. Ensure the system prompt explicitly requests every required response
   property, including `gesture`.
5. Treat the parser's validated result as the only source for the final
   payload.
6. On provider, timeout, or response-validation failure, cancel the affected
   queue messages and record a safe diagnostic.

The LLM response must provide at least:

```json
{
  "character": "Xana",
  "listener": "Varek",
  "emotion": "happy",
  "emotion_intensity": "moderate",
  "message": "I thought you would never ask.",
  "gesture": "",
  "action": "talk",
  "lang": "en"
}
```

The dialogue parser remains responsible for field types, required values,
allow-lists, JSON schema generation, and final validation. The API must not
reimplement those checks.

## 9. TTS Generation

Use `TTSWrapper`, never a concrete provider driver:

1. Read the validated dialogue text, mood, emotion, language, and voice
   identity.
2. Build a `TTSRequest` with a safe cache key.
3. Call `open()` to start synthesis without waiting.
4. Complete any other required context preparation.
5. Call `process()` once; it is a blocking completion operation.
6. Always call `close()` in a `finally` path.
7. Add only validated audio metadata to the final dialogue payload.

### Next line voiced ahead

The lines of one NPC reply are published one at a time, in order, as before.
While a line's audio is waited for, the next line's TTS job is already open
(`NpcDialogueAudio::start()`, collected with `PendingNpcAudio::finish()`), so
both generate together and the next line is ready sooner. The rules:

- At most two TTS jobs per reply: the line being waited for and one ahead.
- The first line of a reply is voiced alone, because the player waits for it.
- While the reply streams, the line after the first waits until the next line
  arrives (or the reply ends), so its voice and the next one generate together.
- A job started ahead is used only for the same words and the same voice fields
  (`character`, `emotion`, `emotion_intensity`, `lang`); otherwise it is closed
  and the line is voiced again. The opening sound tag stays with its line.
- Lines with inline narration parts are still voiced one part at a time.
- Cancellation is unchanged: each line still checks its message before it is
  voiced and `complete()` refuses a cancelled message, so a dropped reply
  publishes nothing. A job started ahead for a dropped line is closed (its
  temporary file is removed); at most one TTS request is wasted.

The voice depends on who speaks the line:

- NPC reply: the voice stored for the responding NPC's character (the
  resolved `routing.listener`; `voice_id` from `npc.add`, column
  `core_npc.voiceid`), then `options.voice_id` from the request, then the
  legacy CHIM race and gender voice (`NpcVoiceFallback`, see the TTS plan)
  when the line's connector really speaks it, then `''` (the provider
  default). The race and gender are the resolver's details of the exact actor
  link the listener resolved to. The fallback is tried only when the stored
  voice was read and is absent and `options.voice_id` is missing or blank; a
  failed lookup of the stored voice (logged) skips it, as the NPC may have a
  saved voice. This order is `NpcVoiceFallback::choose()`. Whether the
  connector speaks the fallback is checked in `synthesizeDialogue()` against
  the reply's connector, without contacting the provider, inside
  `audioOrNull()`, so a failure still sends the line as text and cancellation
  is unchanged. It is checked once per reply, by the first line that gets that
  far; the later lines reuse the outcome. The chosen voice is in the cache key
  like any other.
- Player line: the `player.voice_id` setting when nonempty, then the voice
  stored for the speaker's character, then the provider default.
  `options.voice_id` may carry the NPC's voice and is ignored for the player.
  Both player speech routes use the global `player.tts_connector_id` setting.
  See [player settings](../../../managers/ConfigManager/README.md#player).

The voice name is part of the TTS cache key, so audio cached for one voice
is never reused for another. A future utility will upload voice samples for
cloning; it is not implemented.

An NPC reply can also have a voice filter (`drivers/tts/Audio/VoiceFilter.php`,
see the TTS plan). It is read once per reply, before the first line is
synthesized, from the same character as the stored voice and the profile's
connector: the `voicefilter` column of the responding NPC, through
`Npc::findVoiceFilter()`, normalized (trimmed, lowercased); legacy
`metadata.tts_filter_preset` is never read. A NULL or unknown value, an unresolved listener or
a lookup failure (logged) means `none`. Every line of the reply uses that
filter: after `process()` returns completed audio and the job is closed, the
filtered copy is made in the same audio cache the TTS wrapper uses, and the
payload names it (its own `audio_file`, path and size) before the message is
completed. `none` delivers the provider's audio as before. When the filter fails,
the failure is logged (request, filter ID, error class and a message shortened
to one line of at most 300 characters) and the line is delivered with the
unfiltered audio, never without audio. The player's own line uses the global
`player.tts_filter_preset` setting instead, read through
`ConfigManager::getPlayerTtsFilterPreset()` after its synthesis completes, on
both player speech routes; `none` (the default) or a read failure delivers the
dry audio, and a failed filter delivers the dry audio too (see
[player settings](../../../managers/ConfigManager/README.md#player)).
Filtering happens before `complete()`, so a line cancelled or superseded
meanwhile is still dropped there as before.

Automatic actor voice effects (`managers/CharacterManager/ActorVoiceState.php`)
replace the saved filter for one reply when a validated fresh state of the
answering NPC calls for another filter. The game can send the answering
NPC's state as `listener_voice_state` on an ordinary direct `standard` or
`voice` line from the player, or as `responder_voice_state` on each
`dialogue.rechat`:

```json
{"owner_rid": "0001A2B3", "session_id": "…", "chain_id": "…", "gamets": 123, "gametm": 456,
 "form": "werewolf", "in_combat": false, "sneaking": false, "resting": false}
```

`form` (`normal`, `werewolf` or `vampire_lord`) is optional; the three flags
are required booleans. The router holds `listener_voice_state` apart before
the API request filter, like `listener_skills`, and it is kept only while the
line's direct player-to-listener routing, its `playthrough_id`, and its
`session_id`, `chain_id`, `gamets` and `gametm` survive the
`dialogue.request.received` filter unchanged; a line a plugin leaves
malformed only drops the state. `responder_voice_state` stays in the private
Rechat body and counts only for the responder the server approves for that
follow-up, with that follow-up's session, chain and game times and the
`playthrough_id` captured from its body. The state repeats only the session,
chain and game times; the playthrough is bound by the server, not compared
with the state. Filter selection does not read
`npc.voice.automatic_actor_effects`. A validated fresh state owned by the
NPC that actually answers always selects, as HerikaServer `47eaae9`
`resolveActorTtsFilterPreset()`: `werewolf` or `vampire_lord` for that form;
else the saved filter when resting (asleep, unconscious or dead); else
`combat`; else `sneaking`; else the saved filter. A missing, malformed,
unknown or mismatched state, or an older game, keeps the saved filter (dry
when that saved filter is `none`) and is never a request error. The state is
never stored with the request, written to the NPC or reused for another
request; the filtered cache key already includes the filter used. Companion
comments and book reading keep the saved filter on their own paths. The
current-form prompt stays separate and still follows
`context.include.transformation_state`; a failed read of that setting is
logged on its own and leaves the form out of the prompt.

The final dialogue payload includes provider-independent cache information,
for example:

```json
{
  "cache_key": "01020304005050afffbbtt.wav",
  "audio_path": "/application/cache/audio/01020304005050afffbbtt.wav",
  "audio_bytes": 123456,
  "from_cache": false
}
```

The response must not expose provider API keys, temporary files, or
unvalidated filesystem paths. The cache key must follow the TTS cache rules.
No TTS queue record is created.

## 10. Result Payload

Each completed dialogue message uses this envelope:

```json
{
  "type": "dialogue.result",
  "origin_request_id": "request-01JXYZ",
  "chain_id": "chain_01JXYZ",
  "session_id": "9c41d7a2-5e83-4b6f-8a10-7d2e4f9b3c58",
  "result": {
    "kind": "npc_reply",
    "speaker_rid": "FF000014",
    "speech": {
      "text": "I thought you would never ask.",
      "subtitle": "I thought you would never ask.",
      "audio_file": "01020304005050afffbbtt.wav",
      "mood": "happy",
      "emotion_intensity": "medium",
      "expression": {
        "name": "DialogueHappy",
        "emotion": "happy",
        "intensity": 0.66,
        "strength": 0.8,
        "clear_on_end": true
      },
      "lang": "en",
      "gesture": "greeting_idle_binding",
      "listener_rid": "00000014"
    }
  }
}
```

`emotion_intensity` and `lang` are the model's own answer fields, empty when
it gave none. The DLL does not need them; they are stored with the reply's
`dialogue` event so a later prompt can show the NPC that answer again.

`speech.expression` is the mood resolved by the server
(`Chim\Managers\CharacterManager\SpeechExpression`) for the NPC's face. It is
sent with every `npc_reply` and with a plugin-forced emotion on a companion
comment, and is `null` when the mood names no known emotion (the face is left
as it is). `mood` and `emotion_intensity` keep the model's own words, so an
older plugin, which maps `mood` with its own table, works unchanged.

The plugin sets `name` at `strength` and, if `clear_on_end` is true, releases
the face `[LipSync] ExpressionHoldSeconds` (default 5) after the line ends,
unless the NPC's next line changes it first. With DCMF Emotions on it sends DCMF the canonical
`emotion`, with `intensity` as the strength (a mood with no `expression` keeps
the model's own word), so the shipped DCMF config
(`client/Data/SKSE/Plugins/DCMF/CHIM/config.json`) covers every synonym. DCMF lines set no game expression,
so none is released: DCMF lets the face go on the closing `neutral`.

| Field | Meaning |
| --- | --- |
| `name` | Game expression to set: one of `DialogueHappy`, `DialogueSad`, `DialogueAnger`, `DialogueFear`, `DialogueSurprise`, `DialoguePuzzled`, `DialogueDisgusted`, `MoodNeutral`, or an exact game expression name the model wrote (`MoodSad`, `CombatShout`...). These are the names in the plugin's `EXPRESSIONS` table (`SpeakerManager.cpp`). |
| `emotion` | Canonical emotion: `happy`, `sad`, `angry`, `fearful`, `surprised`, `puzzled`, `disgusted` or `neutral`. A plugin that hands emotions to another mod (DCMF) can send this word instead of the raw mood. |
| `intensity` | Strength of the emotion from 0 to 1, on the plugin's DCMF scale: weak 0.33, medium 0.66, strong 1.0. Numbers the model writes (`0.8`, `8/10`, `80%`) are kept; an empty or unknown value counts as medium. |
| `strength` | Value for the game's expression override, `0.4 + 0.6 × intensity` (weak 0.6, medium 0.8, strong 1.0), replacing the fixed 0.9. |
| `clear_on_end` | True when the expression belongs to this line only and the face should be released (`ClearExpressionOverride`) when the line ends. Always true today. |

The mood is read in lower case: the whole mood first, then its first known
word, so `slightly annoyed` is angry. A strength word before the mood
(`slightly`, `very`) counts when `emotion_intensity` is empty. Some moods cap
the intensity so they only smirk or frown: `sarcastic` and `wry` are happy at
most weak, `smug` and `teasing` happy at most medium, `annoyed` angry at most
medium. Words the TTS delivery table (`drivers/tts/DeliveryCues.php`) knows
resolve the same way (`calm` is neutral).

Every player request (not a scene turn) also creates a separate
`dialogue.result` message for the player's input. It uses the player's
speaker reference and the request's `gamets` and `gametm`, so the DLL can
display the player's subtitle before the NPC response. When `player.tts` is
enabled it also carries synthesized audio metadata and the DLL plays it. With
`player.tts` off, or when the synthesis fails, the line is delivered as text
(`audio` null) and the DLL shows it for its reading time. The player's voice
generates while the NPC reply is prepared: the line is published as soon as
its voice is ready (checked while the model is awaited) and at the latest
right before the NPC's first line, so the DLL always receives it first.

Rules:

- `result.kind` tells the two results of one request apart without comparing
  rids: `npc_reply` for the NPC's generated reply and `player_line` for the
  player's own line (always sent, voiced only when `player.tts` is enabled).
  In a `player_line`, `result.speaker*` is the player and `result.listener*`
  the NPC, i.e. the request's own direction.
- `origin_request_id` identifies the original player request.
- The queue response envelope supplies `request_id` and delivery status outside
  the payload.
- For the first result, `origin_request_id` is also the queue request ID.
- A later split segment may have a new `request_id` while retaining the same
  `origin_request_id`.
- `session_id` is copied unchanged from the validated request into the top
  level of every `dialogue.result`, next to `chain_id`: the NPC lines, every
  split segment and the player line. `POST /api/v1/user/input`, which voices
  a player line on its own, requires a `session_id` too and echoes it the
  same way. The DLL drops a result whose `session_id` is not its current
  session, so a line of a load it no longer plays is never spoken, shown or
  reported. The server never relabels a result with the current session.
- `chain_id` is generated by the DLL and copied unchanged from the validated
  request into the top level of `dialogue.result`. A future implementation
  will also carry it on rechat events, so the DLL can tie them to the
  exchange (a new `chain_id` starts with every player line).
- `result.speaker_rid`, `result.speaker` and `result.speaker_character_id`
  describe the responding NPC, i.e. the request's `routing.listener`.
- `result.listener`, `result.speech.listener_rid`,
  `result.speech.listener_character_id` and `result.speech.listener_name`
  describe who the line is spoken to: the player (the request's
  `dialogue.speaker`) unless the LLM's `listener` field names other actors.
  When it names two or more, the reply is split into one `npc_reply` message
  per sentence group, rotating through the listeners, with named listeners and
  the NPC's nicknames for the player (profile and NPC
  `metadata.player_aliases`) overriding the rotation
  ([ListenerManager](../../../managers/ListenerManager/README.md)).
  A long reply is cut into several messages while the LLM is still writing it
  ([ReplyChunker](../../../managers/ListenerManager/README.md#long-replies)).
  `result.segment` (`{"index": 0, "count": 1}`) gives each line's position;
  `count` is `null` for a line sent before the reply was finished. The last
  lines of a streamed reply wait for the validated reply and carry the real
  count, so exactly one line has `index + 1 == count` and it is the final one.
- Queue state is returned by the message-delivery envelope, not duplicated in
  the payload.
- `speech.text` is the validated LLM message.
- `speech.subtitle` initially equals `speech.text`; subtitle processing may
  evolve separately.
- `speech.audio_file` is a cache key, not an arbitrary path.
- `gesture` must use the dialogue gesture contract and may be empty when the
  parser allows an empty gesture.
- `action` is included only when the validated response contains an action.
- Action targets must retain runtime IDs until stable ID translation exists.

The `dialogue.result` message is completed once the text is ready and its audio
was generated or failed. The DLL receives one complete message. A TTS failure
does not cancel the message: it is delivered as text only, with an empty
`speech.audio_file` and a null `audio`, and the DLL times the line by its length.

With two-step action resolution (`dialogue.action_resolution: two_step` and a
game that sends `"dialogue_actions": 1`), no `dialogue.result` line carries
`companion_order` or `trade_offer`. The lines stream at once; after the last one
the resolved action is published as its own `dialogue.action` message, bound
to the same `chain_id`, NPC and character. A `trade_offer` is included there only
when the original line sent `"confirmed_trading_two_step": 1`. `"confirmed_trading"`
stays the single-step reply offer and never fills that message. A second LLM call
resolves the reply's free-text intent, and only when the intent is not just talk.
The call stops if a newer line superseded the request, and a cancel or a failed
reply cancels the reserved action message before it is published. See
[Two-step actions](../../../managers/ActionsManager/README.md#two-step-actions).
An `inspect` action is followed by the game's `dialogue/observe` request with
`input_mode: "action_result"` and the `action_message_id` it answers.
That observation is unchanged by action receipts below.

### Inspect surroundings

A game that can look around from the NPC sends integer `inspect_surroundings: 1`
on the original direct player line, next to `dialogue_actions: 1`. The health
field is `server.capabilities.inspect_surroundings`, and it is the JSON literal
`true`. `api/index.php` binds that flag with `InspectSurroundingsAction::origin()`
before any plugin runs and removes it from the body. After
`dialogue.request.received`, the binding is kept only while that origin is
unchanged. Any other value is ignored. An older game omits the flag, so the
action is never listed. Targeted `inspect` is a different action and is unchanged.

The action is offered on that still-bound line in single-step and two-step
resolution. It takes no target and no model-supplied field: a second-call
`target`, `item` or non-zero `amount` drops it, and so does a single-step
`mode`, `action_target`, `action_item` or amount. The spoken reply does not
carry the field. The published message is:

```json
{
  "type": "dialogue.action",
  "origin_request_id": "…", "chain_id": "…", "session_id": "…",
  "result": {
    "kind": "npc_action", "action": "inspect_surroundings",
    "owner_rid": "the NPC's rid", "character_id": 42,
    "inspect_surroundings": true
  }
}
```

`inspect_surroundings` on the result is the JSON boolean `true`. When the
original line still holds `action_receipts: 1`, the message also has top-level
integer `action_receipt: 1`. That receipt is not required before the
observation, and accepting one does not order or start the follow-up. The game
may post either first. The receipt still does not replay the action or write
context or memory.

The game reports what it saw with the existing `dialogue/observe` request,
`input_mode: "action_result"` and `action_message_id`. The server accepts it
only when that message is this action, still within 120 seconds, for the same
`session_id`, `chain_id`, `routing.listener_rid` and `playthrough_id`, and the
observation is at most 4 KiB. A second report of the same message is refused,
including one that arrives while the first is being stored. The follow-up uses
the existing observation reply path. Its instruction is the donor follow-up
sentence, and the only evidence is the game report in `action_observation`.
The follow-up offers no action. It does not write context or memory beyond the
observation reply the server already records.

### Check inventory

A game that can read the answering NPC's inventory sends integer `check_inventory: 1`
on the original direct player line, next to `dialogue_actions: 1`. The health
field is `server.capabilities.check_inventory`, and it is the JSON literal
`true`. `api/index.php` binds that flag with `CheckInventoryAction::origin()`
before any plugin runs and removes it from the body. After
`dialogue.request.received`, the binding is kept only while that origin is
unchanged. Any other value is ignored. An older game omits the flag, so the
action is never listed. Targeted `inspect` and `inspect_surroundings` are unchanged.

Donor `CheckInventory` is the function. `ListInventory` is only its alias in
`getFunctionNameAliases()` and is not a second server action. Native
`CHIM/Plugin/Commands.cpp` `CheckInventory` (the answering NPC's `GetInventory`,
lines 2484-2514) reads that NPC's inventory fresh, writes each count and name,
and appends `(currently equipped)` when the item is worn. It does not read the
optional parameter, so an item name is ignored. This action does not transfer,
drop, equip or trade.

The action is offered on that still-bound line in single-step and two-step
resolution. It takes no target and no model-supplied field: a second-call
`target`, `item` or non-zero `amount` drops it, and so does a single-step
`mode`, `action_target`, `action_item` or amount. The spoken reply does not
carry the field. The published message is:

```json
{
  "type": "dialogue.action",
  "origin_request_id": "…", "chain_id": "…", "session_id": "…",
  "result": {
    "kind": "npc_action", "action": "check_inventory",
    "owner_rid": "the NPC's rid", "character_id": 42,
    "check_inventory": true
  }
}
```

`check_inventory` on the result is the JSON boolean `true`. When the
original line still holds `action_receipts: 1`, the message also has top-level
integer `action_receipt: 1`. That receipt is not required before the
observation, and accepting one does not order or start the follow-up. The game
may post either first. The receipt still does not replay the action or write
context or memory.

The game reports the inventory with the existing `dialogue/observe` request,
`input_mode: "action_result"` and `action_message_id`. The server accepts it
only when that message is this action, still within 120 seconds, for the same
`session_id`, `chain_id`, `routing.listener_rid` and `playthrough_id`, and the
observation is at most 4 KiB, on the active load. A second report of the same
message is refused. The follow-up uses the existing observation reply path.
Its instruction is the donor sentence, "Reply with one short in-character line
about the inventory result below. Do not ask follow-up questions." The only
evidence is the game report in `action_observation`. The follow-up offers no
action.

### End conversation

When health advertises `server.capabilities.end_conversation` as JSON literal
`true`, a game that supports this action can include integer
`end_conversation: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC. The action is
available in single-step and two-step resolution. A supplied argument drops the
choice. Rechat turns and Director do not offer it.

The server publishes the action after all reply segments, using the reserved
message and the same chain, origin request, and session fields as other
`dialogue.action` results. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "end_conversation",
  "owner_rid": "0001A694",
  "character_id": 42,
  "end_conversation": true,
  "closing_message_id": 123
}
```

The game correlates the exact positive closing message ID to completed playback
by that NPC on the same request, chain and load. An interrupted or skipped line
does not start the hold. The close can report a negotiated action receipt. It
does not trigger an observation or replay. The native cooldown is per NPC and
load-scoped. The action does not reset packages owned by other features.

### Sheathe weapon

When health advertises `server.capabilities.sheathe_weapon` as JSON literal
`true`, a game that supports this action can include integer
`sheathe_weapon: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC, and only
when the flag is the integer `1`. The action is available in single-step and
two-step resolution. A supplied target, item or amount drops the choice.
Rechat continuations, Director and ambient turns do not offer it.

The donor seed at HerikaServer `015c076e` offers `SheatheWeapon` to followers
only, with a blank target, and only while a fresh read shows a drawn weapon
and the actor is not dead, unconscious or sleeping. It has no follow-up
prompt. This server does not read weapon, consciousness or follower state.
The native peer sends the flag for a follower who can sheathe now and checks
that actor again before the engine change. The server does not unequip the
weapon and does not publish a closing message id.

The server publishes the action after the reply lines, using the reserved
`dialogue.action` message and the same chain, origin request, and session
fields as other actions. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "sheathe_weapon",
  "owner_rid": "0001A694",
  "character_id": 42,
  "sheathe_weapon": true
}
```

`sheathe_weapon` on the result is the JSON boolean `true`. When the original
line still holds `action_receipts: 1`, the message also has top-level integer
`action_receipt: 1`. A malformed body, a rewritten line, a repeated different
receipt, or a receipt after the load has moved on is refused. The same
receipt again changes nothing. There is no observation.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.sheathe_weapon`, so a newer game does
not send the flag to it.

### Come closer

When health advertises `server.capabilities.come_closer` as JSON literal
`true`, a game that supports this action can include integer
`come_closer: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC, and only
when the flag is the integer `1`. The action is available in single-step and
two-step resolution. A supplied target, item or amount drops the choice.
Rechat continuations, Director and ambient turns do not offer it. Until the game sends the
flag, the action is absent from the prompt.

The HerikaServer seed offers `ComeCloser` to ordinary NPCs and followers, not
the narrator, with empty parameters, an empty return message and
`cooldown_seconds` 120. The builtin cooldown map pins the same 120 and the
catalog can drop the action while that in-game hold is running. Custom action
metadata can replace the number. The seed has no activity requirement and no
follow-up prompt. `functions.php` says the NPC approaches the player; its
blank-target property is not under `parameters`. Rechat, when actions are
allowed, and instruction mode remove the function. A later updater writes
`dialogue_timing` `before`; the seed row does not. Papyrus walks toward the
reference it is given, and package `0x000268B0` is the near-player walk.

This server applies that cooldown. In-game seconds are `floor(gamets × 0.00864)`,
the donor `convert_gamets2seconds()` conversion, on the current `gamets`
(GameDaysPassed × 10,000,000). The wait is per character and playthrough (`core_come_closer_issued`), from the gamets of the line whose
`dialogue.action` is published. The receipt has no effect on the cooldown. A save
or load deletes later issues of that playthrough and keeps the row at the
restored gamets. The role split, dialogue timing and package are not applied.
The native peer sends the flag and walks toward the player. The server does
not publish a target, a cooldown or a closing message id. The result boolean
tells the client to use the player as the approach target.

The server publishes the action after the reply lines, using the reserved
`dialogue.action` message and the same chain, origin request, and session
fields as other actions. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "come_closer",
  "owner_rid": "0001A694",
  "character_id": 42,
  "come_closer": true
}
```

`come_closer` on the result is the JSON boolean `true`. When the original
line still holds `action_receipts: 1`, the message also has top-level integer
`action_receipt: 1`. A malformed body, a rewritten line, a repeated different
receipt, or a receipt after the load has moved on is refused. The same
receipt again changes nothing. There is no observation.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.come_closer`, so a newer game does
not send the flag to it. The donor package is not reproduced here. The hold
is. While it is running, both resolution modes leave the action out of the
prompt, and a publication that loses the race cancels only its reserved
`dialogue.action`.

### Use Soul Gaze

When health advertises `server.capabilities.use_soulgaze` as JSON literal
`true`, a game that supports this action can include integer
`use_soulgaze: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC, and only
when the flag is the integer `1`. The action is available in single-step and
two-step resolution. A supplied target, item or amount drops the choice.
Rechat continuations, Director and ambient turns do not offer it. Until the game sends the
flag, the action is absent from the prompt.

The listener's vision connector is the same profile rule as key-press Soul
Gaze. `actions.use_soulgaze.authorized` is off until it is turned on. While
that switch is off, or the listener has no connector, the action is not
listed and the vision provider is not called.

The hold uses the same gamets conversion as come closer,
`floor(gamets × 0.00864)`, for 300 in-game seconds. Rows live in
`core_come_closer_issued` with `action` `use_soulgaze`. Another action's row does not hold this one. The
wait is per character and playthrough, from the gamets of the line whose
`dialogue.action` is published. The receipt has no effect on the cooldown. A
save or load deletes later issues of that playthrough and keeps the row at
the restored gamets. A publication that loses the race, or that finds the
switch off inside the dialogue lock, cancels only its reserved
`dialogue.action`.

The server publishes the action after the reply lines. The result has this
shape.

```json
{
  "kind": "npc_action",
  "action": "use_soulgaze",
  "owner_rid": "0001A694",
  "character_id": 42,
  "use_soulgaze": true
}
```

`use_soulgaze` on the result is the JSON boolean `true`. When the original
line still holds `action_receipts: 1`, the message also has top-level integer
`action_receipt: 1`. The result carries no target, cooldown field, or closing message id.

The game then posts one JPEG to `POST /api/v1/vision/describe` with
`X-Chim-Vision-Mode: soulgaze_action`, `X-Chim-Action-Message-Id`,
`X-Chim-Session-Id`, `X-Chim-Chain-Id`, and the existing playthrough and
listener headers. The server claims that exact delivered queue message once
(`core_use_soulgaze_claim`) only after the
origin, the active load and the switch are accepted, then calls the same
selector and provider as key-press Soul Gaze. A stale load after the provider
returns is not sent back. A second claim is refused. The key-press path (no
mode) and the background path stay as they are. The describe answer is
`{"type":"vision.description","text":...}` and does not enqueue dialogue itself. The client can submit that exact description once as a bound action observation. Chim checks the description digest, listener, active load and chain before admitting the NPC response.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.use_soulgaze`, so a newer game does
not send the flag to it.

### Remove gear

A direct player line with `dialogue_actions: 1` and `remove_gear: 1` can offer removal outside combat.
The game requires `server.capabilities.remove_gear` to be JSON `true`. The server freezes a separate
copy of the listener inventory before hooks. Only unique worn armor and clothing with `wear_slots`
qualify. Equip can be offered alongside it for unworn items. Two-step replies name worn pieces.
Single-step replies use their offered base IDs.

`dialogue.action` returns `result.action = "remove_gear"` and `result.remove_gear` with
`base_rid`, `base_plugin` and optional `also` for up to nine more pieces. The first piece owns
the receipt. `applied` with `gear_removed` means it was present and unworn after the call.
The NPC may put it back on later. There is no original CHIM dialogue action to port.
HerikaServer has only the raw `UnequipItem` script command.

### Equip gear

When health advertises `server.capabilities.equip_gear` as JSON literal
`true`, a game that supports this action can include integer
`equip_gear: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request, its playthrough, and the
answering NPC, and only when the flag is the integer `1`. The action is
available in single-step and two-step resolution when that NPC's fenced
`listener_inventory` still has a unique typed base form. A name, a malformed
id, an ambiguous form, a target or an amount drops the choice. A player
line that opens Rechat (`rechat_mode`) still offers it, since the game keeps
the flag there and equipping does not end the exchange. A Rechat follow-up,
Director and ambient turns do not offer it.

The donor command `EquipGear` at HerikaServer `015c076e` equips one piece of
gear or cloth. The item is an exact inventory base FormID, the target is
empty, and `EquipItem` is called on the answering NPC with prevent removal
true. This server does not create an item and does not call the engine.
The published form is taken from the original inventory after the plugin
fence: an added or edited row keeps no `base_rid`. `base_rid` in the result
is eight uppercase hex digits. `base_plugin` is that row's registered wire
identity. The model may write `0x` plus eight hex digits, or eight hex
digits alone. A shorter donor example such as `0x12345` is not accepted.

The server publishes the action after the reply lines, using the reserved
`dialogue.action` message and the same chain, origin request, and session
fields as other actions. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "equip_gear",
  "owner_rid": "0001A694",
  "character_id": 42,
  "equip_gear": {"base_rid": "00012EB6", "base_plugin": "skyrim.esm"}
}
```

A clothing or armor row of `listener_inventory` may carry `wear_slots`, the 32-bit
mask of the body slots it covers. It is read only beside a kept `base_rid`, is not
stored, and tells the server that this game can put on a whole outfit. The result then
may add `also`, a list of one to nine more `{base_rid, base_plugin}` pieces that share
no slot with each other or with the first. A game that sends no `wear_slots` never
receives `also`.

Book `action_item` and sale fields are unchanged. Existing actor ids on the
message are unchanged. When the original line still holds `action_receipts: 1`,
the message also has top-level integer `action_receipt: 1`. The native peer
revalidates the same actor and claims that receipt only after the first piece is
equipped. It does not create an item. There is no observation.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.equip_gear`, so a newer game does
not send the flag to it.

### Toast

When health advertises `server.capabilities.toast` as JSON literal `true`,
a game that supports this action can include integer `toast: 1` alongside
`dialogue_actions: 1` on a direct player line. The server binds both to the
original request and answering NPC, and only when the flag is the integer
`1`. The action is available in single-step and two-step resolution. A
supplied target, item or amount drops the choice. Rechat continuations, Director and
ambient turns do not offer it. Until the game sends the flag, the action is
absent from the prompt.

The donor seed at HerikaServer `015c076e` names the command `Toast` and the
display name `Make_A_Toast`. It offers the command to ordinary NPCs and
followers, not the narrator, tells the model to keep the target blank, and
sets `cooldown_seconds` to 60. The builtin cooldown map pins the same 60.
The seed activity requirement excludes sitting. This server does not read
posture or consciousness. The native peer sends the flag when the actor is
standing and awake, and checks that again before the idle. The idle forms
and the donor return message are not applied here.

This server applies that cooldown with the same in-game conversion as Come
Closer: `floor(gamets × 0.00864)`. The wait is per character, playthrough
and action. Each action has its own hold in `core_come_closer_issued`. A save or load deletes later issues of that
playthrough, for both actions, and keeps the row at the restored gamets.
A receipt does not start the hold. This slice does not mark `action_receipt`
and does not treat delivery as animation completion.

The server publishes the action after the reply lines. The result has this
shape.

```json
{
  "kind": "npc_action",
  "action": "toast",
  "owner_rid": "0001A694",
  "character_id": 42,
  "toast": true
}
```

`toast` on the result is the JSON boolean `true`. The message has no
`action_receipt`, target, cooldown, closing message id or completion field.
An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.toast`, so a newer game does not
send the flag to it. While the toast hold is running, both resolution modes
leave the action out of the prompt, and a publication that loses the race
cancels only its reserved `dialogue.action`.

### Forgive crime

When health advertises `server.capabilities.forgive_crime` as JSON literal
`true`, a game that supports this action can include integer
`forgive_crime: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC, and only
when the flag is the integer `1`. The action is available in single-step and
two-step resolution only while that same original line still holds the fenced
`guard_bounty` for the same actor, chain and load, the known total is a
positive integer, and the active load order owns the observation's
faction. A supplied target, item, amount or mode drops the choice. Rechat,
Director and background turns do not offer it. The prompt does not contain
the faction id.

The donor seed at HerikaServer `015c076e` (`data/core_action_seed.sql` line
33) offers `ForgiveCrime` to a guard only, with a blank target. Native CHIM
`3764eea9` `Commands.cpp` 2347-2372 finds that guard's crime faction and calls
`AIAgentAIMind.ForgiveCrime` (`AIAgentAIMind.psc` 3356), which sets both the
violent and nonviolent crime gold of that faction to zero. This server does
not add a bounty, arrest the player, confiscate items, or take a payment. It
does not choose a different jurisdiction.

The server publishes the action after the reply lines, using the reserved
`dialogue.action` message and the same chain, origin request, and session
fields as other actions. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "forgive_crime",
  "owner_rid": "0001A694",
  "character_id": 42,
  "forgive_crime": {
    "faction_rid": "00086EEE",
    "faction_plugin": "Skyrim.esm"
  }
}
```

`faction_rid` is the observation's runtime id folded to eight uppercase
digits. `faction_plugin` is that observation's original wire plugin text.
The result has no gold amount, crime mode, target, or closing message id.
When the original line still holds `action_receipts: 1`, the message also
has top-level integer `action_receipt: 1`.

The native peer applies that faction only for the same guard on the same
load. It uses synchronous TESFaction setters to set both crime-gold
components to zero, then reads those components again and keeps the change
only when both are zero. It does not take a payment and it does not arrest.
A zero or unknown bounty, a rewritten line, or a faction the manifest does
not own publishes nothing. A receipt uses the ordinary action-receipt rules
below: a report that does not match the stored message, or that arrives after
the load has moved on, is refused; pending, cancelled and expired messages
are late; the same receipt again changes nothing. There is no observation.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.forgive_crime`, so a newer game does
not send the flag to it.

### Open inventory

When health advertises `server.capabilities.open_inventory` as JSON literal
`true`, a game that supports this action can include integer
`open_inventory: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC, and only
when the flag is the integer `1`. The action is available in single-step and
two-step resolution. A supplied target, item or nonzero amount drops the
choice. Rechat continuations, Director and ambient turns do not offer it. Existing sales
and item transfers are unchanged.

The donor command is `OpenInventory` (seed action `Trade_Items`). This server
does not choose ContainerMenu or BarterMenu, read distance, or move an item.
The native peer sends the flag and opens the menu. The server does not publish
a closing message id.

The server publishes the action after the reply lines, using the reserved
`dialogue.action` message and the same chain, origin request, and session
fields as other actions. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "open_inventory",
  "owner_rid": "0001A694",
  "character_id": 42,
  "open_inventory": true
}
```

`open_inventory` on the result is the JSON boolean `true`. When the original
line still holds `action_receipts`, the message also has top-level
`action_receipt: 1`. A receipt uses the ordinary outcomes. The native peer
may set `reason` to `menu_opened`, `menu_not_observed`, `throttled` or
`pending`. There is no observation.

Either menu, once published, holds `open_inventory` and `accept_gift` for that
NPC: 1200 in-game seconds by default (60 real seconds of play at timescale 20).
Neither is offered while it runs, and publication checks it again.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.open_inventory`, so a newer game does
not send the flag to it.

### Accept gift

When health advertises `server.capabilities.accept_gift` as JSON literal
`true`, a game that supports this action can include integer
`accept_gift: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC, and only
when the flag is the integer `1`. The action is available in single-step and
two-step resolution. A supplied target, item or nonzero amount drops the
choice. Rechat continuations, Director and ambient turns do not offer it. It is not
`open_inventory`.

The donor command is `OpenInventory2` (seed action `Accept_Gift`). This server
does not open GiftMenu or take an item. The native peer sends the flag and
opens the menu. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "accept_gift",
  "owner_rid": "0001A694",
  "character_id": 42,
  "accept_gift": true
}
```

`accept_gift` on the result is the JSON boolean `true`. When the original
line still holds `action_receipts`, the message also has top-level
`action_receipt: 1`. Receipt reasons match open inventory:
`menu_opened`, `menu_not_observed`, `throttled` and `pending`. The hold is the
one open inventory describes.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.accept_gift`, so a newer game does
not send the flag to it.

### Add bounty

When health advertises `server.capabilities.add_bounty` as JSON literal
`true`, a game that supports this action can include integer
`add_bounty: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC, and only
when the flag is the integer `1`. The flag is independent of `forgive_crime`.
The action is available in single-step and two-step resolution only while that
same original line still holds the fenced `guard_bounty` for the same actor,
chain and load, the known total is an integer, including zero, and the active
load order owns the observation's faction. Rechat continuations, Director and background
turns do not offer it. The prompt does not contain the faction id.

The model names the crime in `action_target` on a single-step reply and in
`target` on the two-step resolver. Custom gold uses `action_item` and `item`.
The shared single-step schema types those fields as strings. The shared
resolver schema types `target` and `item` as strings and `amount` as an
integer. The selection then requires one transport literal and, for custom, a
canonical int32. A nonzero `amount` is not gold and drops the choice.

`crime_type` is `assault`, `murder`, `theft`, `pickpocketing`, `trespassing`,
`jailbreak` or `custom`. The prices are 40 violent, 1000 violent, and 100, 25,
5 and 100 nonviolent. Custom is nonviolent. A missing or canonical nonpositive
custom amount becomes 40. A partial numeric string is refused. An empty or
unrecognized crime is refused and is not turned into a bounty. Explicit
`assault` is 40 violent gold.

The donor seed at HerikaServer `015c076e` (`data/core_action_seed.sql` line
18) requires `target` and describes `item` as the custom amount. Native CHIM
`3764eea9` `Commands.cpp` 642-676 prices the crime, and 2241-2282 uses the
guard's own crime faction. `AIAgentAIMind.psc` 3219-3266 adds the gold. The
donor turns an empty target into Assault and any other word into 40 nonviolent
gold, and `atoi` keeps a leading integer from a partial numeric string. This
server refuses those. It does not pay a bounty or arrest the player. The
existing action metadata editor is not used: it can change a description
without changing these prices, and it has no crime enum.

The server publishes the action after the reply lines, using the reserved
`dialogue.action` message and the same chain, origin request, and session
fields as other actions. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "add_bounty",
  "owner_rid": "0001A694",
  "character_id": 42,
  "add_bounty": {
    "faction_rid": "00086EEE",
    "faction_plugin": "Skyrim.esm",
    "crime_type": "assault",
    "amount": 40,
    "violent": true
  }
}
```

`faction_rid` is the observation's runtime id folded to eight uppercase
digits. `faction_plugin` is that observation's original wire plugin text.
The result has no separate target, item, mode, or closing message id.
When the original line still holds `action_receipts: 1`, the message also
has top-level integer `action_receipt: 1`.

The native peer adds that gold on the game thread for the published faction
and no other crime. Before it writes, it preflights the selected pool and the
sum in wide arithmetic. It reports `applied` only when the violent delta and
the nonviolent delta are the published amount on the selected pool and zero
on the other. It does not write a compensating correction and it does not
retry. A zero bounty may be increased. An unknown bounty, a rewritten line,
or a faction the manifest does not own publishes nothing. Cancel, supersession,
reconnect and a new load use the ordinary dialogue-action fence. A receipt
that does not match the stored message, or that arrives after the load has
moved on, is refused.

| Reason | Meaning |
| --- | --- |
| `binding_mismatch` | The action does not match the captured offer. |
| `actors_unavailable` | The guard or player is unavailable on the game thread. |
| `actor_not_eligible` | The live jurisdiction, total or preflight pools do not match. |
| `superseded` | Cancellation, a newer line or a connection change invalidated the offer. |
| `helper_unavailable` | The game could not queue the mutation on its game thread. |
| `bounty_added` | The requested pool changed by the exact amount and the other pool did not change. |
| `bounty_overflow` | The selected pool or the combined total would exceed int32. |
| `not_observed` | Readable post-write deltas differed from the expected change. |
| `unobservable` | The exact faction or its pools could not be confirmed after the write. |

An uncertain result causes no compensating write or retry.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.add_bounty`, so a newer game does
not send the flag to it.

### Pay bounty

When health advertises `server.capabilities.pay_bounty` as JSON literal
`true`, a game that supports this action can include integer
`pay_bounty: 1` alongside `dialogue_actions: 1` on a direct player line.
The server binds both to the original request and answering NPC. The action
is available in single-step and two-step resolution. A supplied argument
drops the choice. Rechat turns and Director do not offer it. An older game
sends no flag, so the action is never listed.

The faction and the amount come from that line's fenced guard bounty when
the known total is positive and the active manifest owns the faction. The
amount is that total. The server does not read the player's Gold001. The
seed follow-up line is not spoken by this action, and this is not a sale.

The server publishes the action after the reply lines, using the reserved
`dialogue.action` message and the same chain, origin request, and session
fields as other actions. The closing id is chosen by the same last published
NPC reply that End Conversation uses. When that id is missing, the reserved
action is cancelled and nothing is sent. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "pay_bounty",
  "owner_rid": "0001A694",
  "character_id": 42,
  "pay_bounty": {
    "faction_rid": "00086EEE",
    "faction_plugin": "Skyrim.esm",
    "amount": 40
  },
  "closing_message_id": 123
}
```

`closing_message_id` is beside `pay_bounty`, not inside it. The native peer
waits for completed playback of that line, or for 12 seconds, and does not
pay when playback, the chain, or the load was explicitly cancelled or is
stale. On the game thread it checks the same guard, the exact faction, the
same load, connection and player, the same positive debt, current Gold001 at
least equal to the quote, and no int32 overflow. It then calls
`PlayerPayCrimeGold(true, false)` once. It reports `applied` only when both
debt pools read zero and the player's gold fell by the quote. Confiscation
is requested by that call. A partial or unread result is not retried and is
not corrected.

| Reason | Meaning |
| --- | --- |
| `binding_mismatch` | The action does not match the captured quote. |
| `actors_unavailable` | The guard or player is unavailable on the game thread. |
| `actor_not_eligible` | The current jurisdiction, debt, or Gold001 balance cannot support the quote. |
| `superseded` | The chain or connection moved on before payment. |
| `cancelled` | The player interrupted speech after the offer. |
| `helper_unavailable` | The game could not queue the payment on its game thread. |
| `bounty_paid` | Both debt pools read zero and the player's gold fell by the bound quote. |
| `not_observed` | The call ran and the pools or the gold change do not match the quote. |
| `unobservable` | Gold001 or the debt pools could not be read. |

When the original line still holds `action_receipts: 1`, the message also
has top-level integer `action_receipt: 1`.

An older server does not advertise `server.capabilities.pay_bounty`, so a
newer game does not send the flag to it.

### Arrest Player

When health advertises `server.capabilities.arrest_player` as JSON literal true,
the game can send integer `arrest_player: 1` alongside `dialogue_actions: 1`
on a direct player line. Both resolution modes require a current managed guard
observation with a known bounty, including zero, and a crime faction owned by the
active load order. Rechat is excluded. The model supplies no target, item
or amount.

The separate `dialogue.action` result uses `action: "arrest_player"` and
`arrest_player: {faction_rid, faction_plugin}`. Its sibling
`closing_message_id` identifies the exact last published NPC reply. A response
without that reply does not publish the action. The client waits for the reply or
the donor's 12-second ceiling before offering Submit and Resist. Dismiss,
cancellation and stale loads leave the player unchanged.

Clients that negotiated action receipts can report the outcome.

### Training

When health advertises `server.capabilities.training` as JSON literal
`true`, a game that supports this action can include integer
`training: 1` alongside `dialogue_actions: 1` on a direct player line.
The game sends that integer only after it has verified this managed trainer.
The server binds both to the original request and answering NPC, and only
when the flag is the integer `1`. The action is available in single-step and
two-step resolution. A supplied target, skill, item or nonzero amount drops
the choice. Rechat continuations, Director and ambient turns do not offer it. It is not
`open_inventory` or `accept_gift`.

The donor command is `Training` at HerikaServer `2bdde717`
(`data/core_action_seed.sql` line 65). `lib/core/action_catalog.php` lines
1189 and 1854 require a class that teaches a skill. `functions/functions.php`
lines 3164-3175 dispatch `ShowTrainingMenu`. Native CHIM `3764eea9`
`Plugin/Papyrus.cpp` 1329-1357 and `Commands.cpp` 2092-2135 bind that trainer
and call `Game.ShowTrainingMenu`. This server does not read the class, a
distance or a cooldown. The result has this shape.

```json
{
  "kind": "npc_action",
  "action": "training",
  "owner_rid": "0001A694",
  "character_id": 42,
  "training": true
}
```

`training` on the result is the JSON boolean `true`. There is no other action
field, no skill and no fee. The message stays bound to the same actor,
character, chain and load as the other actions. When the original line still
holds `action_receipts`, the message also has top-level `action_receipt: 1`.
A receipt uses the ordinary outcomes. The native peer may set `reason` to
`menu_opened`, `menu_not_observed`, `binding_mismatch`, `actors_unavailable`,
`superseded`, `pending`, `menu_busy`, `helper_unavailable` or `actor_lost`.
`menu_opened` requires a fresh `TrainingMenu` for the captured trainer, read
on the game thread. A new load discards the pending receipt. The game owns
the skill change and the fee.

An older game sends no flag, so the action is never listed. An older server
does not advertise `server.capabilities.training`, so a newer game does
not send the flag to it.

### Consume

A game that receives the JSON boolean `server.capabilities.consume: true` may send integer
`consume: 1` and `dialogue_actions: 1` on a direct player line, also one that opens a Rechat.
The listener inventory can include the optional `consume_kind` hint on a row with a base identity.
The allowed values are `food`, `drink`, and `potion`. The server uses the original, load-bound
inventory. A request plugin cannot add or restore that hint.

Any listener inventory row may also carry an optional `item_kind`, `book` or `note`, kept with
the bytes left after identities and Consume hints. It is plain item data: it is stored with the
request and the prompt writes it after the name, for example `- The Dreamstride (book)`. Any
other value is dropped.

Both resolution modes require one exact offered base FormID. The result is a separate
`dialogue.action` with `result.action` set to `consume` and `result.consume` containing exactly
`base_rid` and `base_plugin`. The game rechecks the live stack and calls DrinkPotion once.
A marked receipt reports `applied` with `item_consumed` only after engine acceptance and an exact
one-item inventory decrement. Potion effects are unobserved.

### Give gold to

A game that receives the JSON boolean `server.capabilities.give_gold_to: true` may send integer
`give_gold_to: 1` and `dialogue_actions: 1` on a direct player line, also one that opens a Rechat.
The server freezes the listener inventory gold and the native `give_gold_recipients` snapshot. Each row contains `rid`, `name`, `player` and giver-relative `distance`. The candidates are the player and each
living non-creature NPC within 2048 units. A missing distance is not in range. The giver is not a
recipient. Zero or unknown gold offers nothing.

The model supplies one target and one positive amount. Both resolution modes keep the raw argument
check. A decimal string in the donor item field is accepted when it is the only amount. A second amount or target, a non-integer, an overflow, an implicit target, a self-transfer,
or a FormID that was not exposed publishes nothing. A positive request is clamped to the fenced gold.
The result is a separate `dialogue.action` with `result.action` set to `give_gold_to` and
`result.give_gold_to` containing exactly `recipient_rid` and `amount`.

On the game thread the native peer checks the captured giver and recipient, the active generation,
chain and load, supported actor state, distance, and plain Gold001 counted from inventory. Within
512 units an NPC recipient may transfer once without a prompt. A farther NPC reuses the existing
owner-arbitrated movement package, with a bounded wait, fresh reach and ownership checks, and
cleanup, and does not replace another active movement order. A player gift or a distant NPC gift after arrival uses the game's
Yes/No message box, including its focus, busy, epoch and token checks. Approval uses the captured
amount. One transfer must show the giver decreased and the receiver increased by that amount. A
partial or unreadable result is `unknown` and is not retried or compensated. Feedback follows proof.
Accept Gift is not this action.

A marked receipt may use `gold_transferred`, `binding_mismatch`, `item_absent`,
`actors_unavailable`, `actor_not_eligible`, `helper_unavailable`, `superseded`, `cancelled`,
`expired`, `out_of_reach`, `not_observed`, or `unobservable`.

The pinned HerikaServer `2bdde717` spans and the pinned CHIM `3764eea9` spans were not inflated in
this checkout. The local seed row, the local gold cap, the 2048-unit search, the 512-unit handoff,
and the gold confirmation call were read from the current donor trees. Not verified with a live
model or in game.

### Give item to

A game that receives the JSON boolean `server.capabilities.give_item_to: true` may send integer
`give_item_to: 1` and `dialogue_actions: 1` on a direct player line, also one that opens a Rechat.
`give_item_recipients` uses the same row schema as `give_gold_recipients`: `rid`, `name`, `player`
and giver-relative `distance`. `give_item_stacks` is a list of exact `{base_rid, name, count}` rows
from the native transferable inventory. A count is a positive int32. Gold001 is never a stack.
Both sidecars are removed before plugins run and before the line is stored.

The model supplies one unique exposed recipient and one exact base FormID or one unique exact name.
An omitted amount is one. A positive request is clamped to the frozen count. Both resolution modes
keep the same check. The result is a separate `dialogue.action` with `result.action` set to
`give_item_to` and `result.give_item_to` containing exactly `recipient_rid`, `base_rid` and `amount`.
The exact frozen choices are sent only to the provider, after the prompt hook, while the load is
still current. The existing metadata editor is unchanged.

A marked receipt may use `item_transferred`, `binding_mismatch`, `item_absent`,
`actors_unavailable`, `actor_not_eligible`, `helper_unavailable`, `superseded`, `cancelled`,
`expired`, `out_of_reach`, `not_observed`, or `unobservable`.

Not verified with a live model or in game.

### Combat actions

A game that receives the JSON boolean `server.capabilities.combat_actions: true` may send integer
`attack: 1`, `brawl: 1` and `surrender: 1`, each on its own, beside `dialogue_actions: 1` and
`action_receipts: 1` on a direct player line. `attack` also needs `combat_targets`, a list of at
most 32 exact `{rid, name, player, distance}` rows within 1024 units of the answering NPC. Each
flag binds only as the integer 1 and only to that original line; all four keys are removed before
plugins run and before the line is stored. Each action is also behind its own metadata switch,
off by default, read again just before publication.

Only resolver lines offer them. The closed choice lists one attack option per frozen target and one
bare option each for brawl and surrender. The result is one `dialogue.action` with `result.action`
set to the action name and `result.<action>` containing exactly `target_rid`. Brawl and surrender
always publish `00000014`. The message is receipt-marked. The game confirms each one with the
player first; a cancel posts a `cancelled` receipt and creates no reply. Each action is an
`ActionDefinitions` entry, so the receipt allowlist includes it.

### Follow actor

A game that receives the JSON boolean `server.capabilities.follow_actor: true` may send integer
`follow_actor: 1` and `dialogue_actions: 1` on a direct player line, also one that opens a Rechat.
`follow_actor_targets` is a list of exact `{rid, name, player, distance}` rows. Distance is a
finite number from 0 through 1024, measured from the giver. The game checks that both actors
share an attached interior cell or exterior worldspace. The player can be selected by name,
runtime ID, player, or me. The client uses the existing Follow Player package for that target
and reports the Targeted Follow outcome.

Both sidecars are removed before plugins run and before the line is stored. The model names
one exact exposed actor. Both resolution modes keep the same check. An item or a
nonzero amount drops the action. The result is one `dialogue.action` with `result.action` set to
`follow_actor` and `result.follow_actor` containing exactly `target_rid`. A marked receipt uses
the standard outcome report. The 60-second in-game hold is independent of `follow_player`. Rechat, a stale
line, a cancel, and an ambient turn publish nothing.

Not verified with a live model or in game.

### Cast known spell

A game that receives the JSON literal `server.capabilities.cast_spell: true` is talking to a
server that strips `cast_spell`, `cast_spell_executor`, and `cast_spell_offer` from an original
dialogue line. That capability does not mean the client can cast. `cast_known_spell` is listed
only when the same direct line also sends integer `cast_spell_executor: 1`, integer
`cast_spell: 1`, integer `dialogue_actions: 1`, and integer `action_receipts: 1`, and the frozen
offer still has a fire-and-forget spell. Rechat continuations and Director do not list it.

The answering NPC is the listener resolved for that line. A single-step reply names the player
with the word `player`, or names one exact offered actor. The word `me` does not select the
player. On the player's line, `me` does after `on`, `at`, `onto`, `upon`, `against`, `toward`, or `towards`. `for me` and `tell me` do not.

Publication is one `dialogue.action` with `result.cast_known_spell` set to the complete
selection `{spell_rid, target_kind, target_rid?, anchor_kind?}`. An empty, extra, or incomplete
field is not sent. Other actions keep their own publication rule. The message is marked
`action_receipt: 1`. The report repeats that selection. `applied` is `cast_witnessed` for a
spell on the caster and `effect_witnessed` for a spell on an actor. A location cast cannot be
`applied`. `failed` with `dispatch_not_run` means the helper never ran. `unknown` with
`dispatch_confirmed` means the cast was dispatched and that witness did not prove it.
`cancelled` with `superseded` means the token was dropped before Spell.Cast was accepted.
`expired` with `lifetime` means the observation window closed without that proof. A load is
discarded and is not a receipt.

Not verified with a live model or in game.

### Take gold from the player

The client negotiates integer `take_gold_from_player: 1` beside `dialogue_actions: 1` on the
original direct player line. The server holds the flag outside the body before plugins run.
The managed NPC receiving gold is the one bound to that line. The action is disabled by default
and the catalog editor can set the maximum amount. A zero cap, disabled policy or failed policy
read prevents a proposal. The server checks activation and the cap again before publication.

Single-step selection uses `gold_amount`. Two-step resolution supplies only an integer amount.
A named target or item invalidates the choice. The first NPC reply or the corresponding two-step
`dialogue.action` carries `gold_request` with exactly these fields:

```json
{"chain_id":"...","owner_rid":"0001A694","character_id":42,"amount":25}
```

The client binds confirmation to that reply and attempts the transfer only after player approval.
This uses the confirmed trading proposal path and reports the outcome to the player in the client.


### Rent Room

The client negotiates integer `rent_room: 1` beside `dialogue_actions: 1` on a direct player
line after qualifying the responding innkeeper and the exact bed attached to that NPC's
rental script. The server keeps the flag outside the stored request and plugin input.
The action takes no model arguments. The server freezes the editable `cost_gold` for the turn,
10 gold by default, and rechecks the policy before dispatch. A changed fee, disabled action,
or unreadable policy prevents publication.

Both resolution modes send one `dialogue.action` with `result.action = "rent_room"` and a
`room_offer` for the originating reply:

```json
{"chain_id":"...","owner_rid":"0001A694","character_id":42,"cost_gold":10}
```

The client asks the player after the bound reply is accepted for playback. It reports
success only after verifying the bed grant and exact gold transfer separately. A negotiated
action receipt reports the terminal result. Neither publication nor playback is a rental.

### Hire Carriage

The original direct player line negotiates integer `hire_carriage: 1` alongside `dialogue_actions: 1`
and lists the destinations the client resolved from the live carriage quest in `carriage_destinations`.
The server accepts only a nonempty subset of the stock names and removes both carriage fields before
storing the request or passing it to a plugin. The original listener must match the editable driver
roster. The action takes one destination from that set. The model supplies no fare.

Both resolution modes send one `dialogue.action`. Its `result.carriage_offer` contains `chain_id`,
`owner_rid`, `character_id`, `cost_gold`, and the canonical `destination`. `result.closing_message_id`
binds the last spoken line to the quote. A fee, roster, or eligibility change before dispatch drops the
quote. The default fare is 20 gold. The client requires confirmation and independent arrival evidence
before attempting one exact payment. A negotiated receipt distinguishes terminal results from a quote.

### Action receipts

A game that can report what it did with a `dialogue.action` sends integer
`action_receipts: 1` on the original direct player line, next to
`dialogue_actions: 1`. `api/index.php` binds that flag with
`ActionReceipt::origin()` (the same line a `dialogue.action` can belong to)
and removes it before any plugin sees the body. After
`dialogue.request.received`, the binding is kept only while that origin is
unchanged. Any other value, or the flag on a Rechat, observation, bark or
comment, is ignored. The health field is
`server.capabilities.action_receipts`. An older server has no such field, so
the game omits `action_receipts` and does not look for `action_receipt`. An
older game omits the flag, and then no `dialogue.action` is marked.

Only a core `inspect`, `inspect_surroundings`, `check_inventory`, `end_conversation`, `sheathe_weapon`, `come_closer`, `equip_gear`, `remove_gear`, `forgive_crime`, `open_inventory`, `accept_gift`, `add_bounty`, `pay_bounty`, `training`, `arrest_player`, `consume`, `give_gold_to`, `give_item_to`, `use_soulgaze` or companion order (`follow_player`,
`wait_here`, `end_order`, `take_seat`, `go_to_sleep`) published from that still-bound line gets
top-level integer `action_receipt: 1`. A trade offer, a Director Follow, Wait, Release
or Sit order, a single-step reply field and any other action do not. A Director
`go_to_sleep` from a request that sent integer `sleep_orders: 1` and `action_receipts: 1`
does, on that one message. The mark is not a proof and does not
change the rest of the payload. The game reports a marked message and ignores
one without the integer.

`POST /api/v1/dialogue/action-receipt` takes one JSON object, at most 2,048
bytes, and no other fields:

| Field | Rule |
| --- | --- |
| `action_message_id` | the queue id, a JSON integer of 1 or more |
| `origin_request_id`, `chain_id`, `session_id`, `playthrough_id` | the UUIDs copied from that message and its request |
| `owner_rid` | the NPC runtime id on the message |
| `character_id` | the JSON integer character id on the message |
| `action` | `result.action`: `inspect`, `inspect_surroundings`, `check_inventory`, `end_conversation`, `sheathe_weapon`, `come_closer`, `equip_gear`, `remove_gear`, `forgive_crime`, `open_inventory`, `accept_gift`, `add_bounty`, `pay_bounty`, `training`, `arrest_player`, `consume`, `give_gold_to`, `give_item_to`, `use_soulgaze`, `follow_player`, `wait_here`, `end_order`, `take_seat`, `go_to_sleep` or `cast_known_spell` |
| `outcome` | `applied`, `refused`, `cancelled`, `expired`, `failed` or `unknown` |
| `reason` | optional; a code of 1 to 32 characters, `[a-z][a-z0-9_]*`, never a sentence |

The report is checked against the stored message while the named playthrough
is active, under the same serialized dialogue lock as admission, and only
while `session_id` is still that playthrough's current load. The message must
be `delivered`, or `completed` and not yet expired: a fetch reads the
`completed` payload and marks it `delivered` as that response is prepared.
Pending, cancelled, expired, and a `completed` message already past its
expiry are late. The server stores one `core_action_receipt` row. `ActionDefinitions::receiptActions()` lists supported actions.
The same report again is `200` with
`"status": "duplicate"` and writes nothing. A different report for that
message, or a report that does not match the stored message, is `409`
`action_receipt_mismatch`. A late or stale-load report is `409`
`action_receipt_late`. An inactive playthrough is `409`
`inactive_playthrough`. A malformed body is `400`.

The receipt does not replay the action, cancel or complete the queue row,
open a follow-up, or write context or memory. The inspect observation above
still uses `dialogue/observe` and does not read this table. Deleting a
finished queue message deletes its receipt with it, so receipt retention is
the queue's `message_retention_days` (7 by default). Saves and loads do not
copy or rewind receipts.
A book summary is a `dialogue/observe` request with `input_mode: "book_summary"`
and `book_summary.rid`; the server reads the book from `core_book` (see
[BookManager](../../../managers/BookManager/README.md#book-summary)).

## 10a. Dialogue Context Events

The request records both lines in `core_context_event` through
`DialogueEventRecorder` (see
[ContextManager/README.md](/var/www/html/chim/managers/ContextManager/README.md#dialogue-request-lines)),
in the request's original `playthrough_id`, the one admitted in section 12.
It is never replaced by the playthrough active later, but these writes run
after the `202` and do not check that load again:

- After the `202` acknowledgement, the player's line (`dialogue.text`,
  speaker `dialogue.speaker`, listener `routing.listener`) is stored as a
  `dialogue` event and immediately marked `spoken` with
  `speech_confirmation: confirmed` and `reason: player_input`. The player
  already said it, so it is not speculative like generated speech.
- Before `complete()` notifies the DLL, the NPC reply (`speech.text`,
  `mood`, `emotion_intensity`, `lang`, `gesture`; speaker `routing.listener`, listener the player) is
  stored as a `pending` `dialogue` event with `request_id` =
  `origin_request_id` and `context_metadata.message_id` = the queue message
  ID, so the event exists before any playback report can arrive. If
  `complete()` fails (message cancelled or superseded), the event is
  cancelled (`message_not_completed`) and the existing failure handling
  cancels the message and the request.
- Both use the request's `chain_id`, `gamets`, and `gametm`; other
  `actors.present` actors get role `present` and `actors.companions` become
  the party. The player line also keeps `NearbyCreatures` as
  `payload.nearby` when there are any.
- `ContextManager::findDialogueEventByMessageId()` finds the reply by message
  ID; `POST /api/v1/dialogue/spoken` (section 10b) confirms or cancels it.
- Recording failures are logged under `DialogueApi` and never cancel the
  dialogue.
- `cancelOlderRequests()` returns the IDs of the older messages it cancelled
  (only pending or completed ones: the DLL never received them). After the
  `202`, the request cancels their still-pending reply events with
  `ContextManager::cancelDialogueForMessages()` (metadata `reason:
  superseded`). Delivered replies are not cancelled: they may be playing, so
  they wait for `dialogue/spoken`. A reply cancelled before `complete()` fails
  to complete, so its own request also cancels its event; closing an event
  twice changes nothing.

## 10b. Playback Report: `POST /api/v1/dialogue/spoken`

The DLL reports what happened to a delivered NPC reply. The logic lives in
[`DialogueSpokenHandler`](/var/www/html/chim/managers/ContextManager/DialogueSpokenHandler.php);
the endpoint only reads the body (at most 16 KiB) and answers.

```json
{
  "type": "dialogue.spoken",
  "playthrough_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
  "message_id": 62,
  "request_id": "<origin_request_id>",
  "chain_id": "<chain_id>",
  "status": "spoken",
  "gamets": 123456789,
  "gametm": 987654321
}
```

Validation (`400 {"error": ...}` otherwise): `type` is `dialogue.spoken`;
`playthrough_id` is a UUID; `message_id` is a positive integer; `status` is
`spoken`, `interrupted` or `skipped`; `gamets` and `gametm` are non-negative
integers; `request_id` and `chain_id` are optional strings of at most 128
characters. `chain_id` is accepted for tracing only and never used to find
lines.

An older client may still send an optional `timing` object. It is not
validated and it is not stored. A missing object, a non-object, or any
contents leave the playback receipt unchanged: `spoken`, `interrupted` and
`skipped` still settle the line. `diagnostics.reply_trace.enabled` stays
retired and is not read. Historical timing columns remain on
`core_dialogue_request` and `core_message_queue`; nothing writes them.
Finished queue rows are still deleted by message retention
(`message_retention_days`). Dialogue request rows are not cleared for timing.
`core_llm_request_log.first_token_ms` is the LLM request log's own figure
and is unchanged.

| Case | Answer |
|---|---|
| `playthrough_id` is not the active playthrough | `409 {"reason": "inactive_playthrough"}` |
| No reply recorded for `message_id`, it belongs to another playthrough, or `request_id` is given and is not the event's `request_id` (`origin_request_id`) | `404 {"error": ...}` |
| `spoken` | `markDialogueSpoken(Confirmed, reason "played")` |
| `interrupted` | `markDialogueSpoken(Confirmed, reason "interrupted")` |
| `skipped` | `cancelDialogue()`, metadata `reason: skipped` |
| Line no longer pending (spoken, assumed by a rechat, or cancelled) | `200`, `applied: false`, nothing changes |
| Unexpected failure | `503` |

Decisions:

- An interrupted line stays in the context as spoken: the player heard part
  of it, so later replies must be able to refer to it.
- A `request_id` mismatch is a `404`, not a `400`: the body is well formed,
  but it describes no line the server knows (for example a stale report), and
  retrying it cannot help.
- The report's game time is kept in `context_metadata` as `playback_gamets`
  and `playback_gametm` (no schema change), for all three statuses.

Success answer:

```json
{"type": "dialogue.spoken.recorded", "event_id": 812, "dialogue_status": "spoken", "applied": true}
```

`dialogue_status` is the status the line has after the report (`spoken` or
`cancelled`); `applied` tells whether this report changed it.

## 10c. Player Cancel: `POST /api/v1/dialogue/cancel`

The DLL (or the chat UI) cancels the player's dialogue that has not reached
the game yet, for example when the player closes the dialogue or presses a
cancel key. It works like the cancellation a new player line causes
(section 13). The logic lives in
[`DialogueCancelHandler`](/var/www/html/chim/managers/ContextManager/DialogueCancelHandler.php);
the endpoint only reads the body (at most 16 KiB) and answers.

```json
{
  "type": "dialogue.cancel",
  "playthrough_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
  "request_id": "<origin_request_id>",
  "chain_id": "<chain_id>",
  "gamets": 123456789,
  "gametm": 987654321,
  "reason": "player_cancel"
}
```

Validation (`400 {"error": ...}` otherwise): `type` is `dialogue.cancel`;
`playthrough_id` is a UUID; `gamets` and `gametm` are non-negative integers;
`request_id` and `chain_id` are optional strings of at most 128 characters;
`reason` is optional (default `player_cancel`) and must match
`^[a-z][a-z0-9_]{0,63}$`.

What is cancelled:

| Fields sent | Messages cancelled |
|---|---|
| neither `request_id` nor `chain_id` | every pending or completed-but-undelivered message in the scopes `player` (`/dialogue/request`) and `user_input` (`/user/input`) |
| `request_id` | the messages of that request (NPC reply and player speech) |
| `chain_id` | the messages of the requests stored with that `chain_id` in `core_dialogue_request` (only `/dialogue/request` lines are stored there) |
| both | that request, only if it belongs to the chain; otherwise nothing |

For the cancelled messages:

- The queue messages become `cancelled` through
  `MessageHandler::cancelInScopes()`, which returns their IDs. Delivered,
  cancelled and expired messages are never touched.
- Their still-pending NPC reply events are cancelled with
  `ContextManager::cancelDialogueForMessages($ids, $reason, ...)`; the
  metadata gets `reason` and `cancel_gamets` / `cancel_gametm`. Lines
  already spoken stay as they are. A failure here is only logged: the
  messages are already cancelled.
- The selected `core_dialogue_request` rows that are still `pending` become
  `cancelled` (`DialogueRequest::markCancelled()`, or `cancelPending()` when
  nothing was named). A request that already has its reply stays
  `completed`, as when a newer line cancels its undelivered message.

A reply still being generated (LLM or TTS running) is not interrupted, but it
can no longer reach the DLL: `complete()` refuses a cancelled message with a
`MessageStateException`. `processDialogue()` then cancels the reply event it
had just recorded (closing an already cancelled event changes nothing), marks
the request cancelled, and logs `reply dropped` at INFO level.

| Case | Answer |
|---|---|
| `playthrough_id` is not the active playthrough | `409 {"reason": "inactive_playthrough"}`, nothing cancelled |
| Nothing to cancel (unknown request, delivered messages only) | `200`, `cancelled: 0` |
| Unexpected failure | `503` |

Success answer:

```json
{"type": "dialogue.cancelled", "cancelled": 2, "message_ids": [61, 62], "replies_cancelled": 1}
```

`replies_cancelled` counts the NPC reply events that were still pending.

## 11. Notifications

After each message is completed, `MessageHandler` notifies the internal
`notify-server` endpoint with the message ID. The notification represents
availability, not the complete payload:

```json
{
  "type": "dialogue.ready",
  "message_id": 101,
  "request_id": "request-01JXYZ",
  "message_type": "dialogue"
}
```

`notify-server` forwards the explicit message ID to the WebSocket client. The
DLL then retrieves:

```text
GET /api/v1/messages/101
```

The dialogue API must not send the full result through the notification
server, and the notification server must not query the database directly.

## 12. HTTP Behavior

### `POST /api/v1/dialogue/request`

Success:

- validate the request with its `playthrough_id` and `session_id` (section
  4) and freeze their canonical values, run the `DIALOGUE_REQUEST_RECEIVED`
  hook outside any lock, then validate again and require the same canonical
  values: a hook may not change or remove them (`400`);
- create the MessageHandler request context;
- in one transaction holding the active playthrough row shared
  (`Playthrough::withActivePlaythrough()` with the frozen `playthrough_id`):
  check that it is the active playthrough, cancel older player lines,
  resolve the actors, persist the request (with its `session_id`) and
  enqueue its pending message items. Nothing is written before that check,
  and no plugin, provider or notification runs inside. A failure rolls
  all of it back (`503`). A save or load waits for the transaction, and a
  load that commits after it cancels these messages like any pending
  dialogue;
- commit, then return a minimal `202 Accepted` acknowledgement;
- begin dialogue orchestration with the frozen `playthrough_id`.

Only admission checks the playthrough. Context, prompt and memory reads, the
player and reply context events, the result and its notification all run
after the `202` and use the frozen `playthrough_id` without checking it
again; the server keeps no load fence. Stale results after a load are
dropped by the DLL through the echoed `session_id`.

The DLL does not track dialogue requests or use the initial HTTP response to
retrieve messages. It receives the relevant message ID later through the
WebSocket notification, so the acknowledgement should not expose request
IDs, message IDs, or queue details:

```json
{
  "type": "dialogue.accepted",
  "status": "accepted",
  "responder_rid": "FF000014"
}
```

`responder_rid` names the NPC that will answer, the line's `routing.listener`
after plugins and admission. It is present only for a typed or spoken
player line addressed to another actor (not a scene turn or an observation).
The DLL uses it to turn that NPC's head to the player at once, so the NPC does
not look away while the player's subtitle shows and the reply is generated.
Older clients ignore it.

A direct player request may opt in with `filler_voices: true`. When enabled,
the acknowledgement may include `filler_clips`, up to six `{file, text}`
pairs for the resolved responder. Each file is an already published WAV
under `cache/audio`. An absent or empty list means silence. After a successful
turn, the server can fill up to six missing clips while dialogue is idle.
Ready clips rotate across all enabled lines in TTS Studio. Shipped lines
can be disabled or restored. Custom lines can also be edited or deleted. This uses the
configured voice provider and may incur synthesis charges.

The plugin may play one short hesitation after 2–3 seconds of silence. A
new turn, normal speech, combat, microphone capture or a changed connection
retires it. These clips have no dialogue message, subtitle or spoken receipt.

The endpoint must not pretend that a response is ready when generation is
still pending.

Error responses:

- `400` for malformed JSON or invalid request fields;
- `401`/`403` when client authentication or authorization fails;
- `409` when the request conflicts with current conversation state;
- for this route, that is `409 {"error": "inactive_playthrough"}` when its
  `playthrough_id` is not the active playthrough; nothing is changed. The
  `spoken` and `cancel` routes keep their own
  `409 {"reason": "inactive_playthrough"}` (sections 10b and 10c);
- `413` when the request exceeds size limits;
- `422` for valid JSON that fails the dialogue contract;
- `503` when required database or provider configuration is unavailable.

Provider errors after acceptance must be represented by queue cancellation
and logging. They should not cause the DLL's original HTTP request to remain
open while the provider retries indefinitely.

## 13. Cancellation and Freshness

New player input invalidates older dialogue generation in the same conversation
or client scope. It must not automatically invalidate unrelated events such as
level-up or world-event dialogue unless the event explicitly uses the same
invalidation policy.

The flow is:

1. `MessageHandler::createRequest()` creates the new request ID.
2. Older pending dialogue work in the same scope is cancelled.
3. The new request and its queue messages are created.
4. Provider generation begins.
5. Completion checks that the message has not been cancelled before publishing.

Cancellation must affect `pending` work and completed-but-undelivered results.
Delivered messages cannot be withdrawn. The implementation must avoid a race
where an old provider result completes a message after a newer request has
cancelled it.

The player can also cancel without sending a new line, through
`POST /api/v1/dialogue/cancel` (section 10c).

## 14. Error Handling and Logging

Every failure path must be explicit:

- invalid input produces a documented HTTP error;
- missing character translation produces a domain error or a clearly marked
  unresolved field;
- LLM failures cancel affected queue items;
- Voice is optional for both batch and streamed replies. A synthesis failure sends the line as text and does not cancel the reply.
- notification failures do not delete completed queue messages;
- unexpected exceptions are logged and converted to a safe HTTP response.

Use `Logger` with stable classifiers such as `DialogueApi`,
`DialogueRequest`, `DialogueLLM`, `DialogueTTS`, and `DialogueNotification`.
Do not log the full player request, generated speech, credentials, or
provider response when those values may contain sensitive content.

### Stage timing per turn

Every admitted player line and Rechat follow-up writes one `DialogueTiming` info line when its turn ends
(`Chim\Lib\DialogueStageTiming`). It holds no text, only times:

```text
[DialogueTiming] ... turn {"request_id":"<server request id>","outcome":"completed","started_at":"...Z",
  "line1_message_id":5,"stages_ms":{"received":0.5,"admitted":13.8,...,"end":1139.9},
  "minime_ms":{"memory":71.3,"embed":10.8}} [request_id=<game request id>]
```

Each stage is milliseconds since PHP started the HTTP request, sorted by time; a stage the turn never reached is
absent. Stages: `received`, `admitted`, `player_speech` (player line recorded and voiced), `minime`, `game_reads`
(journal, faction, nearby items), `quest_facts`, `context_built` (prompt and hooks), `llm_sent`,
`llm_first_update`, `llm_first_text` (first words of `message`), `line1_chunked`, `line1_tts_start` (first plain NPC voice attempt),
`line1_tts` (audio processing finished), `line1_published`,
`game_fetched` (only when the game already fetched line 1), `llm_done`, `reply_completed`, `scene_classified` (asked after the reply) and `end` (after the
memory recall). `minime_ms` is MiniMe's own call time, also when the call was sent early (prefetched). What each
memory search of the turn found, and why not, is in `core_memory_recall_audit` (see `managers/MemoryManager/README.md`). `request_id` in the JSON is the server's ID used by
`core_dialogue_request`, `core_message_queue` and `core_llm_request_log.correlation_id`. For a late fetch, read
`core_message_queue.delivered_at` of `line1_message_id`.

Eligible relationship turns can publish before `llm_done`.
Each line carries the message IDs through that line. Only the validated last line sets `stream_final` to true.
Spoken reports may arrive in any order. Relationship evidence requires every prefix, the final ID list and
matching parties, input, grant and baseline. Batch replies still repeat the full list without a stream marker.
Speech uses the streamed emotion and intensity, including plugin overrides. A gesture arriving after the
first line is omitted. Speech tags and marked directions use the same cleanup as batch playback.
Turning streaming off holds dialogue for validation. It cannot retract audio that already played.
A cancelled turn can have a start without a published line.

## 15. Implementation Order

1. Finalize the `DialogueRequest` entity columns, JSONB fields, indexes, and
   migration.
2. Add the entity, system class, DAO bridge, and `Database` registration.
3. Implement strict request decoding and validation.
4. Add the API v1 route and the `202` acknowledgement response.
5. Integrate `MessageHandler` request creation, cancellation, and enqueue.
6. Integrate LLM generation through `LLMWrapper`.
7. Build and complete the validated `dialogue.result` message.
8. Integrate TTS through `TTSWrapper` and complete the dialogue message with
   audio metadata.
9. Add explicit message-ID notification and retrieval integration.
10. Add runtime-ID translation hooks without changing the DLL input contract.
11. Add unit, integration, and end-to-end tests.

## 16. Test Plan

Tests must cover:

- valid request decoding;
- malformed JSON and trailing commas;
- missing or invalid required fields;
- payload size and nesting limits;
- preservation of the original request payload;
- MessageHandler-generated request IDs;
- multiple message IDs sharing one request ID;
- older request cancellation;
- unrelated event requests remaining valid;
- LLM parser rejection and provider failure;
- TTS failure delivering the text without audio;
- complete payload construction;
- notification containing the exact message ID;
- `GET /api/v1/messages/{id}` returning only completed payloads;
- duplicate retrieval and already delivered messages;
- runtime IDs remaining intact when stable IDs are unresolved;
- a complete `POST -> enqueue -> complete -> notify -> GET` flow.

The existing
[llm-dialogue-queue-example.php](/var/www/html/chim/tests/llm-dialogue-queue-example.php)
is the behavioral reference for the first integration test. Tests should use
fake LLM/TTS transports and notification clients rather than making provider
or WebSocket calls.

## 17. Acceptance Criteria

- The route accepts the documented DLL request and returns `202` quickly.
- The original request is persisted through the entity architecture.
- `request_id` is generated by `MessageHandler`, never by the DLL.
- Older player dialogue work is cancelled only within the intended scope.
- LLM generation uses `LLMWrapper` and validates the dialogue response parser.
- TTS generation uses `TTSWrapper` and closes jobs on every path.
- Text and audio are delivered together in one completed dialogue message; a
  TTS failure delivers the same message with text only.
- TTS does not use `MessageHandler` or create queue records.
- Multiple responses share the correct origin request while retaining unique IDs.
- Notifications contain explicit message IDs.
- The DLL retrieves messages with `GET /api/v1/messages/{id}`.
- Pending work never exposes a partial payload.
- Runtime IDs are preserved and stable-ID translation has a clear plugin point.
- No API, driver, or test code accesses a DAO directly.

## 18. Working test
php tests/dialogue-request-example.php --api=http://localhost:8100/chim/api/v1

## Bounded Rechat

GET dialogue/settings returns the validated client snapshot. The game refreshes
it after connection and while playing. The server freezes the turn budget
and selection policy at admission.

A dialogue.background request supplies a new chain, conversation ID, clock,
session, member identities and opener. Admission verifies active registrations,
a live game connection and nearby actors. A cast scope never takes the player
slot. Each generated reply uses the ordinary speech and receipt path without
a player utterance, action offers or narrator guests. Socket changes retire
the work. A turn may refresh the cast but cannot change an earlier receipt.

The decision model reserves the sealed reply, chooses genre, timing and speaker or end in
one call outside the transaction, then revalidates and stores the decision.
System selects a random legacy ordering once per chain. Both consume only
delivered, witnessed speech. See [Conversations](../../../../client/docs/design/multi-conversation.md).

**Actions on the line that opens a Rechat.** The player's own line offers the same actions whether
or not it carries `rechat_mode`: the NPC who answers it first may take any action the game offered
on that line. Only a Rechat continuation (`dialogue.rechat`, `rechat_child_mode`, `rechat_root`) is
not the player's line and offers only what its own section says. When the published action ends the
talk, opens a menu, moves the player, settles a payment or arrest, or waits for its own observation
follow-up (`end_conversation`, `open_inventory`, `accept_gift`, `training`, `rent_room`,
`hire_carriage`, `hire_ferry`, `pay_bounty`, `arrest_player`, `use_soulgaze`, `inspect`,
`inspect_surroundings`, `check_inventory`, `take_gold_from_player`), that reply opens no Rechat
(`rechatClosingAction()`); any other action leaves it as it is. So that a streamed first line
cannot open the Rechat first, such a line waits for the whole reply when the model names one of
these actions, and in two-step resolution whenever it names any intent; a reply with no action
streams as before.

An ordinary player request can opt in with `rechat_mode` (`tight`,
`conversational`, `group` or `random`; anything else is `400`) and `rechat_audience`, a list of up to eight distinct
`{rid, character_id}` pairs. The admitted NPC must be an active registered
member. Root replies stay ordinary dialogue and eligible voiced segments
include `result.rechat` with the exact playback address, optional explicitly
invited target and ordinal (zero for the root). Unknown or ambiguous
routing and fallback voices do not qualify.

The client adds `rechat_hearers`, the same bounded pair-list shape, to
`dialogue.spoken` only for software-qualified completed output and live
hearing. The server accepts it only for an exact delivered NPC segment of
the original request, chain, playthrough and load session, as part of the
fresh pending-to-spoken update. The list is a client attestation. Every
parent segment must have a qualified receipt, consistent indices and the
chosen NPC in the intersection; the line count comes from the parent's seal
(see "Streamed Rechat" below), or for a reply without one from the count
every row carries. An ordinary or duplicate receipt cannot grant or upgrade
that permission.

The receipt that completes the parent can return `rechat_next` with the
selected RID and character ID. After rechecking the pair, the client sends
`dialogue.rechat` to the same request endpoint with the same session,
playthrough and chain, the exact `parent_request_id`, responder fields
`responder_rid` and `responder_character_id`, and game timestamps. The
server recomputes eligibility and stores one durable child claim per parent
before provider work. Tight uses the last playback listener. Conversational
tries the explicit target, that listener and the original eligible audience.
The audience is tried by distance from the player at the root line (within
300 units, then within 699, then the rest and any without a distance) and,
within a band, the hearer who answered least recently in the playthrough
first (one who never answered before any who did, ties in RID order), so one
NPC does not take every exchange.
The only possible return speaker is the first responder. The client's maximum
limits the exchange. The profile of the NPC answering the player can set
a lower follow-up limit and a chance for each follow-up. At admission, the
server rolls against that chance until a roll fails or the lower cap is
reached, then saves the granted follow-ups on the root request. A zero
chance leaves the direct reply intact and stops follow-ups. With no override,
the client limit applies as before, including its unlimited setting.
Replaying the same root in the same playthrough and session acknowledges
the original admission and leaves the queue and budget alone.

Older plugins can still send a legacy mode. On a negotiated connection the
server chooses the order. Strict reply may store rechat_strict to route
every follow-up line and address to the NPC it answers. The server strips a
client or plugin `rechat_strict`. Both default to the behaviour above; see
[ConfigManager, Dialogue](../../../managers/ConfigManager/README.md#dialogue). In a group conversation (section 19) only roster members are
candidates. Child prompts are built like ordinary dialogue prompts for the
selected NPC (profile, biography, world at the root's location, relationships,
knowledge, memories and the conversation history it witnessed), with a turn
that quotes the exact delivered parent speech (see
[PromptManager, "Rechat follow-ups"](../../../managers/PromptManager/README.md#rechat-follow-ups)),
the NPC's model and voice. Player voice, intent, private observations and
pending lines are excluded from child generation. The follow-up can speak and
can choose one of two server-owned actions if the game offers it.

After `acceptRechat` validates the parent, ordinal, responder and load, it
records the actions offered on that specific continuation. Both actions require
integer `action_receipts: 1`. Go To Sleep also requires `sleep_orders: 1` and
Toast requires `toast: 1`. Missing flags withhold the corresponding action.
Malformed flags reject the continuation. The current responder's profile must
allow Rechat actions during generation and again at publication. Toast uses the
same in-game cooldown as direct Toast, checked again under the publication lock.

The server publishes at most one receipt-marked `dialogue.action`, bound to
the continuation's chain, session, actor and character.
`result.rechat_parent_request_id` equals the admitted parent. The spoken lines
are separate, and cancellation can drop the reserved action. The budget frozen
on the root is independent of these offers.

The active playthrough row serializes admission, receipt, publication and
cancellation. The final queue row, context event and request completion
commit before announcement. New player dialogue or load closes the exchange.
Exact-session cancellation, interruption, failed child work and expiry also
fence follow-ups. The client can close just this exchange by sending
`rechat_only: true` with the original chain and session to `dialogue.cancel`.
The open marker is on the existing request row and older rows start closed.

### Streamed Rechat

Eligible root and follow-up replies can publish their first WAV while the model
is still generating. The next responder can prepare once the server has the
complete set of qualified playback-start receipts.

**Opt-in.** The root `dialogue.request` sends the JSON boolean
`rechat_streaming: true` alongside `rechat_mode`. The admitted root stores it
and its follow-ups inherit it. The server removes protocol fields supplied by
plugins and restores the opt-in only from the original request.

**Segments and seal.** A segment published during generation has
`result.segment.count: null`. The client treats it as nonfinal. The chunker
keeps real speech for after validation. The remaining segments carry the
integer count, with `index + 1 == count` identifying the final one. In the
same dialogue-lock transaction as the final segment, its context event and
request completion, the server writes `request_payload.rechat_seal` with
`count` and the invited `target`. The server strips any incoming seal. The
seal uses the existing request JSON, so there is no schema migration.
An opening line with group orders also seals `group_refusals` (runtime ID to
character ID) and `group_accepted` (runtime ID to `{id, order, target}`). A
later turn by a companion who refused is told it declined; one who accepted is
told the order it agreed to and is already doing, so its reply does not
contradict it ("I'll keep first watch" after accepting to sleep). Every later
turn is also told the orders the other companions accepted, so each one knows
the whole group's plan.

**Receipts.** The server checks the sealed count against delivered segments,
unique indexes and qualified playback-start receipts, with the existing
hearer intersection. The receipt that completes the set can return
`rechat_next`, even when its segment index arrives out of order. Duplicate
receipts cannot grant another turn. Actor selection uses the final address
and sealed target with the existing Tight and Conversational rules. A last
allowed turn closes after all its qualified receipts arrive. An unqualified
receipt or a reply that cannot qualify closes the exchange. Relationship
proof still records completed audio output separately. The turn limit is
`RechatMaxTurns`, and continuation has no wall-clock timeout.

**Eligibility.** Early output requires a complete sentence ending in `.`,
`!`, `?` or `…` and at least 30 Unicode characters with speech text. A
listener or clause boundary that would split the opening earlier uses a
validated batch and keeps the original segments and listeners. Later lines
retain the 120-character batching and 200-character natural clause cuts.
Grounded journal answers, book actions, trade offers,
single-call companion orders and applicable listener or reply plugin
hooks use full-reply processing. Child routing uses the model's listener
among the audience, without the player's nicknames.

**Actions and cancellation.** The second model call resolves a two-step
action after generation while previously queued lines can play. The counted
tail waits for its resolution. The server reserves a separate action message
under the dialogue lock while the next line is still pending, then completes
the action once after the tail. A single-call order is carried only on line
zero of the validated batch. Each early line reserves a successor before
publication. The server checks pending and exchange state around synchronous
WAV synthesis. A streamed Rechat reply holds any remainder in its eighth
line. A cancellation or generation failure ends the unfinished reply and
preserves delivered history. Voice is optional: a synthesis error on any
line, streamed or not, sends that line as text and the reply goes on. A missing or mismatched final
speech tail closes the exchange with `unsealed_tail`.

**Compatibility and rollout.** An older client receives counted Rechat
batches. An older server ignores the opt-in and sends counted batches. The
new server can finish a pre-upgrade batch using the common integer count and
target carried by every row. Either side can ship first for new exchanges.
Before a server rollback, let streamed exchanges drain or start a fresh
player line after the rollback. An older server cannot qualify a reply
containing uncounted segments.

### Retired finished-playback reports

The two old Rechat decision settings (`ConfigManager::OLD_DECISION_SETTING_KEYS`) and
`dialogue.rechat.end_conversation_cooldown` are retired. The settings API does
not define or return them. Stored rows and old global or profile presets that
spell them exactly are left in place and skipped. Fresh preset writes that
name them are refused. No migration deletes the rows.

**New exchanges.** A root may still send the optional boolean
`rechat_completion: true`. The server strips it, does not store it, and never
puts `result.rechat.completion` on a reply. Follow-ups use
`DialogueRechat::next()` from start receipts, including strict mode, the
stored mode and in-game roster, exclusions and registration. The server does
not ask the model to end the exchange and does not record or enforce a
cooldown. Other decision consumers, including action resolution and speech target,
are unchanged.

**Private fields.** `rechat_completion` and `rechat_choice` stay off plugin
request and response filters. A plugin cannot add either field. A
`dialogue.spoken` body that contains `rechat_completion` is not a playback
receipt: it is not applied, stores no timing, and is not quest or relationship
evidence. It returns `rechat_next` only for a line whose stored result already
has `rechat.completion: true`, on an exchange whose root stored boolean
`rechat_completion` with conversational mode, and only for the first NPC of
the usual order. A report cannot name a different target. A speaker already
stored on that reply remains the only `dialogue.rechat` claim while that NPC
still qualifies; any other responder is `409 rechat_unavailable`.

**Already advertised lines.** Start receipts of a line that already carries
`result.rechat.completion: true` still withhold `rechat_next` until that
report. The report settles the usual-order NPC under the dialogue lock, with
no connector call. A reservation left at `asking` can be settled by the same
report. A decided speaker or end is not replaced. Lines published after this
change do not advertise the flag, so their start receipts return `rechat_next`
even inside an older open chain. A seal that already says the reply ended the
exchange still closes it, and does not start a cooldown.

## 19. Group conversations and continuity

Multichat is opt-in. A client that negotiates `conversation_scopes_v2` can
run independent casts. The plugin owns ephemeral membership and chooses UUIDs.
The server uses the existing request, delivery and witnessed event records.
The legacy single exchange remains available without this capability.

Requested scenes, moments and automatic idle pairs share the Director planner
and sequential NPC performances. Idle pairs have no actions. Their four to
eight lines cost one planning call plus one call per line. At the default
two-generation limit both idle pairs share the second slot. Each turn checks
the reservation again after waiting. Player requests, queued replies and
playback defer each new idle call until one second after playback. An early
Rechat receipt sets `multichat_playing`. Its `multichat_ended` report only
releases that scheduling hold and supplies no new spoken evidence. Stale
player work ages out after 90 seconds. Idle plans have a ten-minute safety
timeout to allow for repeated player turns without reserving a generation
slot while waiting. The game cancels on loss of hearing
range or takeover. The scene recorder attaches the conversation UUID and
verified nearby witnesses only to completed lines.

### Today

Each `dialogue.request` is one player line answered by one NPC, the
request's `routing.listener`, chosen by the DLL. The reply may be spoken to
several listeners (ListenerManager splits it). A new `chain_id` starts with
every player line and ties together that line, its reply and its rechats.

### Conversation continuity (implemented)

- An ordinary typed or voice `dialogue.request` may carry an optional
  top-level `conversation_id`. A present value must be a UUID (400
  otherwise). The server keeps it apart from the request filter. Negotiated
  scene, moment, companion and order work can carry the same identity.
- The server stores it in `core_dialogue_request.conversation_id` and the
  request payload. A partial unique index limits open roots per conversation.
  Legacy requests share one slot. Continuations inherit the root identity.
  The short dialogue lock still protects replacement, sealing and claims.
- The same UUID follows results and witnessed events. For a negotiated live
  conversation, context selection prioritizes up to eight matching witnessed
  replies within the existing limits. Selected context remains chronological.
  There is no fixed two-point bonus. Both context and memory grouping use
  conversation identity before falling back to the older grouping rules.
- Idle NPC pairs use ordered Director plans. A player addressing a participant
  retires the remaining plan and starts a new chain under its UUID. Other
  conversations continue. A load retires old-session work. The earlier spoken
  lines remain available only to witnesses. Private guest invitations stay
  under narrator checkpoint authority. Background Life IDs stay integers.

- An NPC the request addresses but the server cannot resolve gets only the
  current chain as history (`currentChainOnly`), never the scene history.

### Explicit group conversations (implemented)

The picker allows three nearby NPCs by default and up to six with Multichat.
Membership is kept on the game thread. Direct address and sustained approaches
can add members for the next chain. Distance and place checks remove them.
A new joining cannot reclaim a turn sealed for an earlier joining. A typed or voice line goes to a member, and a root
request that opts into Rechat may carry:

- `rechat_roster` contains two to three distinct (up to six negotiated) `{rid, character_id}`
  pairs. Each pair must be in `rechat_audience` with the same ID, and the
  request's `routing.listener_rid` must be one of them; anything else is a
  400. It is ignored without `rechat_mode`.

The server stores the canonical roster (`rid => character_id`) in the root's
`request_payload` only when the line keeps its Rechat fields (removed before
the `dialogue.request.received` hook and restored only from the original
request, like the other Rechat fields). `DialogueRechat::next()` then keeps
only roster members among the hearers of the completed reply, for both the
spoken receipt's `rechat_next` and the `dialogue.rechat` claim, so an invited,
addressed or fallback NPC outside the group is skipped and the exchange closes
when no member qualifies. Without a roster nothing changes.

The roster only narrows who may speak. `rechat_audience`, `rechat_hearers`,
the follow-up's present listeners and the `characters_present` of every
context event are unchanged, so an unselected NPC that heard a line still
remembers it and a selected NPC that was absent does not. A member's history
in a later chain comes from the events it witnessed, ranked by the shared
`conversation_id`; the root's private listener readings stay with that
request and are not used for a follow-up's speaker. Turn limits, the open
marker, cancellation, sealing and receipt rules are the existing ones. The
`dialogue.rechat` and `dialogue.spoken` wire formats are unchanged.

### Target gameplay

- Several NPCs and the player in one conversation, with members joining
  (walking up, being addressed) and leaving (walking away).
- Continuity across exchanges: an NPC answering later knows what the others
  said to it and in front of it in the same conversation.
- NPCs following up on each other after a player line, within a turn and
  cost budget, and short commentary lines.
- A narrator: a voice that describes the scene and is not an NPC. This now
  exists as the private narrator (see Narrator below).

### How it fits the existing flow

- **Conversation ID (implemented, see above).** The DLL generates a
  `conversation_id` (UUID) and sends it with `chain_id` on
  `dialogue.request`. The server never creates or changes it: it stores it
  with the request, copies it to the dialogue context events and echoes it in
  `dialogue.result`. A conversation groups several chains; it does not
  replace them.
- **Members are NPCs.** Members are `core_npc.character_id` values, resolved
  from the request's rids through `core_npc_actor` exactly as
  `speaker_character_id` and `listener_character_id` are today; the player
  stays `{player: true}`. Who takes part comes from `actors.present`,
  `routing` and the ListenerManager listener group. No membership table is required.
- **Turns.** The DLL keeps choosing the responder. A follow-up by another NPC
  is another request through the same path, with its own MessageHandler
  request context, so it can be cancelled by new player input like any other.
- **Context (implemented).** `core_context_event` already holds every line
  with its witnesses. Live UUIDs group interleaved exchanges separately in
  both recent context and witnessed memory.
- **Narrator (implemented, differently).** The private narrator speaks only to
  the player, through its own immutable checkpoints, definitions and histories
  (`core_narrator_checkpoint`, `core_narrator_definition`,
  `core_narrator_transcript`) and a `narrator` MessageHandler notice per line;
  private guests use the heard checkpoint invitation and never join an NPC cast.
  Its welcome, random, bored, quest, book, Smart Wait, cancel and retire turns
  are documented in `managers/Narrator/NarratorCheckpoints.php` and
  `api/v1/HEALTH.md`. The selected narrator is chosen per save in CHIM Chat
  (the unused `core_profiles.default_narrator` column was dropped).

### Why no parallel model

The existing pieces already cover what the removed model duplicated:

| Removed (`core_conversation*`) | Already covered by |
|---|---|
| chains: one player input and its replies, cancellable together | `chain_id` from the DLL, carried through request, result, context events and spoken/cancel reports |
| operation receipts | `core_dialogue_request`: one row per request, with status and cancellation time |
| deliveries: per-segment leases and final state | the MessageHandler queue (request IDs, timestamp cancellation, `cancelOlderRequests()`, completion check), `dialogue/spoken` and `dialogue/cancel` |
| replies with a sealed context capture | `core_llm_request_log`: every prompt sent and reply received, with replay (`drivers/llm/PLAN.md`) |
| load fence on every change | stale results after a load are dropped by the DLL (paired release, #38) |

The removed model also keyed members by `core_actor_assignment` and
`core_persona` instead of `core_npc`, and every change took more than ten
locks in a fixed order.

### Retired conversation model

PRs #33 to #35 added tables
`core_conversation`, `core_conversation_member`, `core_conversation_operation`,
`core_conversation_chain`, `core_conversation_reply`,
`core_conversation_delivery` and `ConversationDAO`, `Conversation`,
`ConversationEndpoint`, `ConversationCapture` and six base entities. Nothing
called them: no route or worker, and the DAO was never registered in
`Database`. The code was removed on 2026-11-06. These tables are absent from the release schema.

### Decided

- The DLL decides membership from the player's choice in the chat; a group
  ends with the conversation (cell change, load or reconnect).
- At most three members; the follow-up budget stays `RechatMaxTurns`.
- Follow-ups are cancelled by new player input and by a load through the
  existing Rechat paths.

### Transient NPC active effects

A direct standard or voice request may carry `listener_effects` for the
selected non-player listener. It contains `owner_rid`, `session_id`,
`chain_id`, `gamets`, `gametm`, `complete`, and an `effects` list.
Each entry has `source_rid`, `effect_rid`, `kind` (disease, poison, or
effect), and a game display `name` of at most 160 UTF-8 bytes. The list is
limited to eight entries. Names are untrusted data.

The router holds this field separately before the API request filter. A
change to the original actor, route, playthrough, session, chain, or times
drops the snapshot. The server compares the resolved answering NPC to
the original owner and appends the reduced data after prompt filtering.
The raw snapshot stays outside request persistence, plugin payloads,
and memory. Text diagnostics omit the private payload; `core_llm_request_log`
keeps the whole prompt so a reply can be audited.
The reply itself follows ordinary dialogue and history rules.

Omission means unavailable. A complete list covers only eligible named
effects, and neither an empty nor a partial list establishes that the NPC
is disease-free or cured. Current effects do not imply spell knowledge
or item ownership. The paired server must be deployed before a client
that sends this field. Roll back the client first.

### Guard bounty

A client may attach a private `guard_bounty` object to a direct standard or
voice turn from player RID `00000014` with routing source `chim4_nearest_npc`.
It supplies `is_guard: true`, `player_rid`, `owner_rid`, `session_id`,
`chain_id`, `gamets`, `gametm`, and `total`. A known total is a nonnegative
32-bit integer and requires `faction_rid` and `faction_plugin`. Null total
means unknown. Omit the observation if the listener is ineligible.

The client identifies the guard in Skyrim. The server checks the original
turn, admitted listener, and faction plugin from the loaded manifest. It
treats unverifiable faction provenance as unknown. The router removes the
object before API plugins see the request. Changes to its binding discard
the fact. Only the original guard's final dialogue prompt receives the
fact after prompt filters. Diagnostic payload logging is disabled for that
call; `core_llm_request_log` keeps the prompt. Ordinary delivered speech keeps its
normal history. The observation supplies no crime details or enforcement.

### Current Quest

This section is the CHIM version of HerikaServer's `storyline_starring`
section: the donor added a quest's title and briefing to the NPC it starred.
An author casts registered NPCs in a quest in the AI Quest Manager (the
definition's `cast`, see `api/v1/editing/README.md`). The NPC of a step and
the NPCs chosen for generation are not cast, and a definition without a cast
casts no one. The section has no topics, triggers or journal entries, and it
changes no quest step or progression.

The section is added once, to the answering NPC (the admitted listener),
only on the player's ordinary typed or spoken line addressed directly to that
NPC. Rechat, observations, books, book summaries and action readings never
get it. If `current_quest` is in the NPC's `context.prompt_excluded_sections`,
nothing is read. Otherwise one short transaction under the shared control lock
checks that the line's playthrough is the active one and that its
`session_id` is the recorded load. The same transaction reads the active
pinned revisions whose cast names the NPC, at most 32 and only while the NPC
is registered. If no revision casts the NPC, the game is not called.

If revisions cast the NPC, the game gets one `ai_quest.progress.get` batch
read through `QuestProgressRpc::readBatch()`. The read is limited to
`DIALOGUE_OBSERVATION_BUDGET_NS` (150 ms), counted from just before the call.
Its answer is used only when it echoes the exact playthrough and session and
answers each requested quest at its exact revision. After the wait, the server
checks again that no save, load or switch happened and that the pending line,
load and NPC still own the turn. After the prompt hooks it verifies the active
playthrough and session, the pending line, the NPC and the rendered selection.
Any failed check leaves the section out.

A missing, stale or invalid batch response omits the whole section. With a
valid response, the section omits complete quests (current step equal to the
step count). At most
`PromptManager::MAX_CURRENT_QUESTS` (3) quests are written, oldest
activation first, with their text escaped. The section goes in among the
private readings after the history. It stays out of prompt hooks, stored
prompts and payload logs. Oghma topic routing runs before this section is
added and receives only the player's line on eligible turns.

An eligible turn makes one database check. A turn with matching cast
revisions also makes one game call with a 150 ms budget and rechecks turn
ownership before adding the section.

### Quest Topics

This section is the CHIM version of HerikaServer's `quest_topics` section:
the donor added each topic a quest's NPC gives, with its name and info, to
that NPC. Here an author writes up to eight topics in a definition (`topics`,
see `api/v1/editing/README.md`). Each topic names one NPC of the quest's
explicit cast as its giver, never a name or a step's NPC.

The section uses the Current Quest turn rules, transaction and batch read,
and makes no second database read or game call. `quest_topics` is excluded
separately in `context.prompt_excluded_sections` (included by default).
Excluding `current_quest` keeps the topics, and excluding `quest_topics`
keeps the briefing. With both excluded, nothing is read. With only the
topics included, the game is asked only about the cast revisions that hold
a topic the NPC gives. If there are none, the game is not called. Missing,
stale or invalid progress, another session's answer or a complete quest
leaves the topics out, as for Current Quest.

Only the giver gets a topic, from active revisions that are not complete,
oldest activation first and in authored order, at most
`PromptManager::MAX_QUEST_TOPICS` (8), with names and info escaped. The
section holds no quest title or briefing. It goes among the private readings
after the Current Quest section, after the same final checks and against the
same rendered selection, and stays out of prompt hooks, stored prompts and
payload logs. Topics never reach the shared briefing, other cast NPCs, the
narrator, objective hints or draft generation.

### Conversation connector selection

Typed dialogue and push-to-talk replies read the saved conversation mode once
when preparing a new exchange. The current client sends the ordinary dialogue
request. Standard, Fast, Powerful and Experimental select the primary,
secondary, tertiary and quaternary profile slots, respectively.

The admitted NPC's selected slot takes precedence over the matching default
profile slot. If both are unset, the resolver checks the NPC's Standard slot
and then the default Standard slot. An empty route selects no connector. An explicit connector ID, including
1, is kept. An invalid explicit connector or an invalid saved mode fails.
Background connector settings never take part in this selection.

**Rotate** is an optional fifth mode. It chooses one configured chat role for
an ordinary typed or spoken exchange with a registered NPC when **Rotate chat
models** is on for that NPC. The setting defaults to Off and follows the
ordinary NPC, profile, NPC Defaults and Global precedence. The four fixed
modes take precedence over the switch.

Only roles with their own effective connector enter the draw. Connector IDs
are counted once, and missing connectors, decision routes and invalid HTTP
endpoints are skipped. Rotate uses Standard when disabled or when no role
qualifies. Narrator, background speech, book continuations, observations and
scene turns do not draw a role. Rotation selects a primary routing role and
leaves provider failover to the existing fallback policy.

Rechat keeps the origin mode and resolves it against the responder's profile.
Older exchanges with no captured mode use Standard. Companion book comments
use the captured connector ID, with connector 1 for older continuations
without it.

The explicit /api/v1/health/llm probe uses the active mode with the default
profile. It reports the requested mode, effective mode, connector ID and
source. Settings readiness checks saved configuration only.

## Player respeech

Player respeech is off by default and requires Player TTS plus a client that
advertises player_presentation_receipt: 1. It styles ordinary typed and
transcribed lines to a resolved NPC for presentation only. NPC prompts,
actions, recall, and recorded input use the original wording. The route uses
the player respeech model, then Characters & World, then the background
default. Missing or unusable settings fall back to the original. Settings
inspection does not contact a provider.

Eligible turns allow one bounded rewrite call using the original line and
authored playthrough background. It is sent as soon as the player's text is
known, so it runs alongside the NPC reply, and it is used only after the
original NPC reply identifies no action; otherwise it is closed unread (the
request log shows it cancelled). Its four seconds count from when it was sent. Scene, Rechat, active reading, and recognized action turns skip
rewriting. The model can still miss a natural-language command or change a
name, so rewriting never supplies action arguments or targets. Eligible player
presentation waits for the NPC's action, any rewrite time left, and its voice.
The original stays recorded from admission, including on cancellation.

`player.respeech_stage_directions` is off by default. Off tells the respeech model not to add a stage direction and removes an unexpected leading direction from the generated voice only. On, the model may keep one brief leading direction that the source line already had. `player.input_asterisks` still applies only to the original player line, so it does not remove a generated direction this setting allows. Subtitles and the recorded input stay the respeech or original text they already used.

A rewritten player_line result carries a player_presentation marker. The
game reports presentation through dialogue.spoken with the usual IDs and a
player_presentation object containing outcome and subtitle_dispatched. Its
top-level status is skipped to prevent old handlers from treating this as
NPC playback. The server matches the delivered result, request, chain,
session, playthrough and timeline revision, then attaches the first receipt
to the existing player input event metadata. A subtitle dispatch or audio
backend completion does not prove the player saw or heard it. A load,
intervening save, expiry or missing receipt may leave the outcome unknown.
The original event text, status and timestamps remain authoritative.

## Auto Chat

With `auto_chat_suggestions` advertised, open NPC chat in Auto Chat mode
requests two possible lines below an empty input. `POST dialogue/suggestions`
takes the active `playthrough_id` and `session_id`, `gamets`, `gametm`,
`listener_rid`, `listener`, `role`, `location` and `previous` (empty, or
the last two lines separated by a newline on refresh). It returns
`{"replies":["…","…"]}`. One Auto Chat call uses the editable
`player_auto_chat_suggestions` prompt (128 output tokens by default),
player voice and background, and the same witnessed history as typed
Auto Chat. No turn is created. A disabled connector or unusable pair
leaves typing and manual refresh available.

The page waits 350 ms for a stable listener and reuses the last pair
while the load, listener and recent context stay unchanged. Closing
chat or leaving the mode cancels pending timers and ignores late results.
A click sends the displayed words as ordinary speech after checking the
listener again. Typed instructions still follow the rewrite path below.

Auto Chat is the chat window's `**` mode. The player types an instruction
("ask him about the dragon") and the server writes the line the player
character says. Unlike respeech it is not a presentation: the generated line
replaces `dialogue.text`, so the NPC answers it and the stored request, the
player's history event, memories, quest evidence, action offers and
plugins all see the generated line. The game sends `dialogue.auto_chat:
true` only after health reports `server.capabilities.auto_chat`.

`api/index.php` handles the field on the game's own `dialogue/request` body
before any action, quest or observation binding reads the line's text and
before plugin request filters run (`PlayerGhostwrite::rewriteRequest`), so
those filters see the written line. The cheap checks come first:

1. The shape: a `dialogue.request` with `dialogue` and `routing` objects, the
   field as above, a non-empty `dialogue.text` of at most 1024 bytes,
   `chain_id`, `gamets`, `gametm`, `playthrough_id` and `session_id`. Anything
   else is `400`, and so is a client body carrying
   `dialogue.auto_chat_instruction`.
2. The playthrough: `playthrough_id` must be the active playthrough, the same
   check admission makes, or the line is `409`
   `{"error": "inactive_playthrough"}`.

Only then is the model asked: one bounded, non-streaming JSON call (six
seconds in all) before the request is accepted, because the game's read times
out after ten seconds. It uses the Auto Chat model
(`llm.player_auto_chat_connector_id`, then Small, Characters & World and the
background default), the authored playthrough background and speech style,
the listener's name, and recent history limited to events the player was
present for (`{"player": true}` in the characters present) within the
listener's context limits, so the line never uses what only the NPC saw.

An instruction of fewer than five characters (`ok`, `sí`, `...`), not counting
surrounding spaces, says
too little to rewrite, so it is written with a different system prompt: the
player character says a line that continues the current conversation, using
the history, and the short text is only a hint of tone or direction. Both
leads are editable in the Prompts Manager (`player_auto_chat` and
`player_auto_chat_continue`). The `player_auto_chat` text holds every rule about
the line's content and language; only the fixed rules the editor shows below it
(voice, no narration, JSON answer) follow. The rules after
`player_auto_chat_continue` are fixed, but their language rule goes out only
with the shipped lead, so a replaced lead decides the language. The
choice is made on the server, so it applies to the Auto Chat mode and to a
`**` line alike. A `**` typed alone in the chat is sent as the instruction `...`, so
it always gets the continuation prompt.

On success the field is removed, `dialogue.text` is replaced, and
`dialogue.auto_chat_instruction` keeps the typed instruction in the stored
request (`request_payload`) for debugging; no prompt, history event or action
reads it. An `auto_chat` or `auto_chat_instruction` field that reaches
`request.php` any other way (added by a plugin, or sent on another route)
is `400`. A written line is never restyled by player respeech.

`player.auto_chat` (on by default) is the operator's switch. With it off, no
usable model, or a failed or unusable answer, the line is refused with `409`
`{"error": "auto_chat_unavailable"}`: nothing is recorded or answered, and the
game tells the player. An instruction is never spoken as typed. There is no
per-session limit on these calls beyond the one-line-at-a-time dialogue flow;
each accepted Auto Chat line costs one extra model call.

## Continue Speaking

The chat window's Continue Speaking button asks the NPC the game chose to keep
talking without a new player line. The game posts `dialogue/observe` with the
ordinary request fields and `dialogue.input_mode` `continue`, and leaves out
`dialogue.text` and `dialogue.observation`; a request that carries either is
refused with 400. The server writes the observation itself
(`ContinueSpeaking::observation`, "<player> stays silent and waits for you to
continue.") and gives it to the NPC in `<scene_observation>` after the turn
`ContinueSpeaking::TURN`, which asks the NPC to carry the conversation on
without repeating itself. Nothing the client sends reaches the prompt as
speech or scene data.

It is an observation turn like Soulgaze and book summaries: the NPC reads its
own history and the usual context, no player input event is recorded, no
direct-line action or player respeech is offered, and the NPC's reply is
stored, voiced and played like any other observation reply. Old servers refuse
the input mode (an unknown scene mode on `dialogue/observe` is a 400), so the
game sends it only after health reports `server.capabilities.continue_speaking`
as `true`.

### Inject & Chat

The chat's Inject & Chat posts the player's line as a Director scene note
(`POST /api/v1/dialogue/director-note`) and, once that note is stored, sends
the same Continue Speaking turn with `dialogue.scene_note` set to the note's
`chain_id`. The server reads that note's text from `core_director_scene_note`
for the request's own playthrough and load (`DirectorSceneNote::find`), never
from the request, and writes the observation as "Just now, in the scene:
<note>" after the turn `ContinueSpeaking::REACT_TURN`, which asks the NPC to
react to what just happened instead of only carrying on the earlier topic. A
`scene_note` that is not a UUID, or that names a note that expired, belongs to
another load or was never stored, is refused with 400, so the NPC never
answers an Inject & Chat line as a plain Continue Speaking. The note itself
stays in `<scene_notes>` for its five minutes like any other. Older servers
ignore the field, so the game sends it only after health reports
`server.capabilities.continue_scene_note` as `true`.

## Automatic companion comments

The `dialogue.companion_comment` variant uses the same request route but carries
no player dialogue. It supplies the playthrough and session UUIDs, encounter UUID
as `chain_id`, game times, and the selected companion's RID and character ID.
The server resolves that identity and makes one decision per playthrough, session
and encounter, even on a miss. Accepted work has a 15-second TTL in the
`companion_comment` scope. An idle check covers queued and generating player,
narrator and book work. The configured NPC profile, conversation model and
voice produce one speech-only result. No action or follow-up is generated.

The client rejects a result for a retired encounter. Scoped cancellation names
the encounter and session with `companion_comment_only: true`; it cannot cancel
ordinary dialogue. New ordinary input and a save load cancel undelivered comments.
A delivered result uses the normal speech receipt and is excluded from first-meeting
exchange counts. Old clients do not request this variant. Migration 20261109230000 stores a nullable session witness on the playthrough row. A load or new playthrough records it; an ordinary save leaves it alone. Existing sessions must reload after updating before comments are available.

### Idle NPC bored lines

The `dialogue.npc_bored` variant is the game's idle moment that the narrator did
not take, given to the one NPC the game chose. It carries exactly the companion
comment's fields: `playthrough_id`, `session_id`, the idle occurrence UUID as
`chain_id`, `gamets`, `gametm`, `speaker_rid` and `speaker_character_id`. The
server never picks or replaces the speaker.

Under the dialogue lock, for the current load only, the server claims the
occurrence UUID once in the narrator's generation claims
(`NarratorBranches::claimGeneration`), so the same UUID is used once whether a
narrator bored line or an NPC asks first. (A narrator bored line that the server
skips takes no claim, so the game can still offer that moment to an NPC.) The
NPC's claim is kept, and pruned after a day: a resolver
mismatch, a missing NPC, no conversation model, no Director model
(`llm.director_connector_id`), other live player, narrator or book work, a
comment in the last 30 seconds, or a miss of the `BoredEventGate` at the NPC's
`dialogue.bored_event.chance` (0, the default, turns it off) all answer 200
`{"type":"dialogue.npc_bored","status":"skipped"}` and keep it. An admitted line
answers 202 and takes the companion comment's `companion_comment` queue scope
with a 15-second TTL, so new player input, Director instructions, loads and the
scoped `companion_comment_only` cancel of its chain retire it.

The Director model then gives one bounded instruction, bound to that NPC's exact
name and to the player as the only listener; any other answer ends the line. It
sees the NPC's profile as dialogue shows it, the scene and the recent history
(`CommentHistory`), and says what the line is about, not its words. The NPC's own
model then gets the whole dialogue prompt (`unpromptedLinePrompt()`: profile,
memories, quests, scene and history, no actions), with that instruction in place
of a player's line, and writes one short speech-only line. Both histories follow
the NPC's event switches, `context.max_events` and `context.max_tokens`, and pass
over furniture use and drawn or sheathed weapons
(`DialogueContextRequest::$withoutIdleActions`), so a busy room does not push the
conversation out. Stage directions are taken out of the line as out of an ordinary
reply (`dialogue.inline_narration.mode` and `.strip_npc_marks`); companion and
event comments do the same. The voice is added as for a companion comment. The queue, the load and the expiry are checked
before each provider call, between the two calls, before voice and again under
the publication lock. The result is delivered as `kind: "companion_comment"`,
the game's single automatic line, so its playback checks, receipt and
cancellation are the companion comment's; the spoken event is kept out of
exchange counts in the same way. No action, follow-up or second line is made.

### NPC auto greeting

`dialogue.npc_greeting` is one line from the NPC the game names when the player
comes back after two full game days. It uses the companion comment's private
body: `playthrough_id`, `session_id`, a fresh `chain_id`, `gamets`, `gametm`,
`speaker_rid` and `speaker_character_id`. Bodies are capped at 2,048 bytes.
The retired load fields are refused. The game sends it only when health
reports `server.capabilities.npc_auto_greeting` as the JSON literal `true`.

`dialogue.auto_greeting.enabled` is a boolean on the NPC's profile and on the
NPC. It defaults to off. An NPC value replaces the profile, so an explicit
Off stays off. Bored lines and post-combat comments do not read it.

Admission answers one outcome:

| Answer | Meaning |
| --- | --- |
| `202 {"type":"dialogue.accepted","status":"accepted"}` | One line is queued. The server does not send another if this one fails. |
| `200 {"type":"dialogue.npc_greeting","status":"skipped","reason":"busy"}` | The shared slot, the 30-second speech spacing, or a live lease is busy. The game may retry. |
| `200` with `reason` `disabled`, `stale`, `too_soon`, `unsupported`, or `already_played` | Final for this attempt. |

`busy` is the only retryable skip. `disabled` is the setting. `stale` is the
wrong load or a RID that is not that character. `too_soon` is fewer than
20,000,000 game ticks after the cooldown anchor. `unsupported` is an excluded
NPC or one with no conversation model. `already_played` means a heard greeting
already owns that anchor. An inactive playthrough is `409` with
`inactive_playthrough`.

The anchor is the newest retained direct exchange or heard greeting at or
before `gamets`, or `0` when there is neither. A direct exchange is a spoken
player line and that NPC's spoken reply on the same server request, or two
game-authored menu lines on the same chain, with the player and that NPC
reversed as speaker and listener. Ambient speech, overheard speech, pending
lines, and lines whose source is `companion_comment`, `npc_greeting`,
`combat_bark`, `npc_bored` or `quest_comment` do not count. A menu line that
only carries `quest_rid` still counts.

The line is written from the whole dialogue prompt, as a bored line is
(`unpromptedLinePrompt()`: profile, memories, history, place and scene), with
the greeting as the NPC's turn in place of a player's line. The turn tells the
NPC how many game days have passed since the anchor (or that it has not talked
with the player in a long while when there is none). Plugin hooks see it as
turn kind `greeting`.

An admission leases that anchor for 90 seconds and queues one
`companion_comment` message for 15 seconds. The result is one `speech`
object, `requires_audio: false`, and no narration parts. Its `kind` and the
stored line's source are both `npc_greeting`. The payload also carries
`session_id`, `chain_id` and `origin_request_id`, which the game binds before
playback. A heard receipt (`spoken` or `interrupted`) keeps the claim. A
`skipped` receipt, `npc_greeting_only: true` for that playthrough, ready
session and chain, ordinary input, or a failed line releases it. That cancel
retires only the matching greeting queue message, request and lease. A heard
row stays played or interrupted. The server does not push a separate failure.
A missing receipt can be retried after the 90-second lease. A receipt updates
only the leased row of that request and load.

A save deletes greeting rows after its game time. A load does that and also
deletes every lease in the playthrough, including one saved before a receipt.
The native client chooses the encounter, the welcome gate, and its own retry
limit. This server does not retry.

### Quest comments

The `dialogue.quest_comment` variant is the game's one request about a quest
objective it saw displayed, completed or failed. It carries exactly
`playthrough_id`, `session_id`, the transition's occurrence UUID as `chain_id`,
`gamets`, `gametm`, `state` (`displayed`, `completed` or `failed`), `objective`
(the four canonical fields of `quest.objective_displayed`, no text), `candidates`
(at most 16 `{rid, character_id}` the game offers as nearby and eligible,
followers or not) and `narrator`: null, or `{parent, narrator_id}` naming the
narrator checkpoint the game has applied and its selected narrator. Bodies are
capped at 4096 bytes and hidden from request filters like a companion comment.
The `quest.objective_displayed` observation stays a separate request.

Under the dialogue lock, for the current load only, the server claims the UUID
once in the narrator's generation claims; only a committed narrator line, whose
checkpoint child then refuses the UUID, releases it. A candidate whose
rid does not resolve to its character, without an NPC profile or excluded by the
player is dropped. `NarratorQuestComments::admitLocked` then records the
objective in its state; live player, Director, narrator or book work then refuses
the request as `busy`, so the objective stays considered and nobody is drawn.
Otherwise it checks the single lease and the shared cooldown, and draws
`QuestCommentSpeaker` once; only when it picks no NPC does the narrator
roll, and only when the parent's selected ordinary narrator has an approved
definition with `quest_comment_enabled`. Every refusal answers 200
`{"type":"dialogue.quest_comment","status":"skipped","reason":...}` with
`stale_session`, `duplicate`, `busy`, `cooldown`, `not_selected` or `unavailable`.

An admitted comment answers 202 with its `speaker`. The quest's name and
still-open objectives are then read from the game (`quests.active.get`). That
read lists only tracked, unfinished quests, so a comment on a quest that is
finished (as when its last objective completes or fails) or untracked is
unavailable: it fails like any generation, after the 202, and nobody speaks.
The read does not identify `objective_index`, so both prompts label its list
`still_open_objectives` and forbid saying or implying that any listed objective
is the one just shown, completed or failed. The read, the model call and the end of the
admission all fall within 30 seconds of receipt, a tenth of the lease. An NPC's
text written in time starts the shared cooldown once, even when a load or a
cancel then keeps it from being shown; a narrator's line starts it only once it
is committed, so a line refused at publication (a load, a changed parent, or a
`cancel` of the occurrence) starts none. A failure, empty text, a missing
connector or a late answer releases the lease without one, and the other speaker
is never asked.
An NPC line is delivered like a companion comment (`kind: "companion_comment"`,
`requires_audio: false`, the same receipt, `companion_comment_only` cancel,
input and load retirement). A narrator line is committed as that narrator's
checkpoint child under the UUID as `operation_id` while the load, parent and
definition still match; the `narrator` message then reports `ready` or `failed`
and `narrator/checkpoint` `reply` returns it with optional audio.

### Plugin comments

`dialogue.plugin_comment` is one unprompted line that a server plugin
asks an NPC to say, such as an OStim participant reacting to a new scene. It
carries the companion comment's fields (`playthrough_id`, `session_id`, a
fresh `chain_id`, `gamets`, `gametm`, `speaker_rid`, `speaker_character_id`)
plus `event` (`plugin.<plugin id>.<name>`) and an optional `details` object
of at most 2 KiB; bodies are capped at 4 KiB and kept private like other
comments. The enabled plugins write the prompt in the
`dialogue.plugin_comment` filter (see CHIM client/docs/plugins/, "Plugin
comments"); chim has no wording of its own for it. Without a prompt, for
another load or a repeated chain, for an NPC without a model, or while the
unprompted-speech gap and budget or live player, narrator or book work stand
in the way, it answers 200 `skipped` with a reason. An admitted line answers
202, takes the `companion_comment` scope for 15 seconds and is written by the
NPC's own model (at most the plugin's word limit, 60 at most, several
sentences allowed). It uses the ordinary dialogue renderer and the speaker's
configured context and witnessed history, with the plugin's instruction
and situation as the turn and the speech-only JSON answer format. The request
does not supply live location, nearby actors or inventory; it does not mark
letters discussed or offer actions. The line is voiced, recorded and delivered like a companion
comment. The game sends it only when health reports
`server.capabilities.plugin_comments` as `true`.

### Optional audio and cancellation

NPC replies, Rechat, companion comments, book passages, narrators and Item NPCs
remain deliverable as text when voice configuration, synthesis or playback is unavailable.
Companion comments retain their encounter expiry, actor identity, session and input checks.
Book passages retain the existing `requires_audio` wire field as a legacy passage marker;
the current client uses it for reading-chain cancellation, not an audio requirement.
A fully displayed passage may advance the cursor; interruption or a stale receipt may not.

Narrator/object replies keep the same private checkpoint transport. Missing cached audio
returns a null audio field without discarding the committed text. The current client shows
bounded text pages and applies the checkpoint only after all pages finish under the same
admission and load. Text completion never attests to consumed audio. Older clients may
still reject these audio-free feature replies; update the client for complete support.
Real cancellation, new player input, loading, actor departure and stale generations still
suppress output. Audio-dependent voice-sample verification and recording are unchanged.

## Director instructions

`POST /api/v1/dialogue/director` accepts one typed `dialogue.director` request with
`playthrough_id`, `session_id`, `chain_id`, `gamets`, `gametm`, `listener_rid`,
`listener_character_id`, and `text` (up to 1,000 UTF-8 bytes). The game sends
`seat_orders: 1` only when its companion offer includes Sit. The same single-actor request
offers Go To Sleep only when `sleep_orders` and `action_receipts` are both the integer 1.
Any other value for either flag is refused. Omitting either flag leaves Follow, Wait,
Release and Sit unchanged and does not list `go_to_sleep`. A multi-actor scene is a
separate route and lists `go_to_sleep` only for an actor whose offers include
`companion_orders` with those same two integers. Core `go_to_sleep` metadata can disable that listing or replace its summary and
description. The action name stays `go_to_sleep` and it takes no arguments; any the model writes are ignored.
The request, playthrough and listener are checked again before publication. A failed or
disabled policy publishes `director_no_action` and no receipt. A listener that no longer
matches publishes nothing. A published sleep is exactly one receipt-marked `dialogue.action`
with verb `sleep`.

The server checks the active load, character identity, exclusions and chain
under the dialogue lock. It requires a configured model and the Director Mode
switch under Global Settings → Task connectors. A 202 acknowledges the queued
instruction. No instruction enters dialogue history or becomes spoken dialogue;
only the companion's own line described below does.

The selected model can choose Follow, Wait, Release, the offered Sit, or the offered
Go To Sleep. One `dialogue.action` carries the existing companion order result, or reports
`director_no_action`. Follow and Wait are each left out while that order's own
in-game hold is still running, 60 and 300 seconds. A late loss publishes
`director_no_action` and does not change the rest of that payload. Release, Sit and
Sleep have no hold. Sleep is the only Director order marked with `action_receipt: 1`,
and only when publication still passes the sleep policy and the listener recheck.
The game consumes its matching offer once. New player
requests, cancellation, loads and the 30-second queue expiry fence delivery.

When the model chooses no order (for example "ask the player a personal
question"), the companion answers the instruction itself. Its own dialogue
model writes one or two short sentences to the player, named by the configured
player name, with the newest history lines that NPC would see in a dialogue
(at most 12, within its own context limits)
(`DirectorSpokenLine`, LLM purpose `dialogue.director.line`) and its own voice
reads them. Under the dialogue lock, with the listener checked again, the line
is queued as a `dialogue` message holding an ordinary `npc_reply`, recorded as
a pending NPC reply and announced first. The `dialogue.action` that follows
has kind `director_spoken`, so the game drops the order offer without a
message. The instruction itself is still never stored or spoken. A failed,
refused or cancelled line falls back to `director_no_action`. A late loss of a
Follow or Wait claim still publishes `director_no_action` with no line.

## Console commands

No dialogue line is offered a Skyrim console command, Cheat Mode
included. Cheat Mode is a direction the NPC acts out inside the roleplay,
with the actions the line already offers. Console commands, for things
outside the roleplay, belong to the in-game assistant (Assistant Mode),
which has its own `console` tool (see
`managers/AssistantManager/README.md`, "Game").

The former Cheat Mode console action (`run_console_command`, request flag
`cheat_console`, health capability `server.capabilities.cheat_console`) is
retired: health no longer reports the capability, the flag is ignored and no
`dialogue.action` names that action.

## Take the held item

When the player holds a world object with the grab key, the game may send the
integer flag `take_held_item: 1` and `held_item` `{"rid": "FF000ABC", "name":
"Iron Sword"}` on a direct typed or spoken line that also offers dialogue
actions, once health reports `server.capabilities.take_held_item`. Both are
held off the body before plugins run and are not stored. They bind only
when the flag is the integer 1 and `held_item` is exactly `rid` (eight upper-case
hexadecimal digits, not `00000000` or the player) and one clean `name` line; a
rewritten line or a Rechat continuation loses them (`TakeHeldItemAction`). The
player line that opens a Rechat (`rechat_mode`) keeps them, so the NPC who
answers it first may take the item; the turns that follow do not offer it.

The turn says what the player holds (next section); the NPC the line was
captured for also reads how to take it. Such a line always offers
actions and lists `take_held_item` after
the actions it already offers. The row takes no argument: a target, item or
amount the model writes is ignored. In two-step resolution the second call
sees it as a bare option. A reply that names the action, in the model's reply
and after plugins, publishes:

```json
{"type": "dialogue.action", "result": {"kind": "npc_action", "action": "take_held_item", "owner_rid": "0001A694", "character_id": 7, "take_held_item": {"item_rid": "FF000ABC"}}}
```

The game checks the captured NPC and reference again, walks a distant NPC to
the player, plays the take animation and moves the item into the NPC's
inventory. The message is not marked with `action_receipt`. The donor plugin's
command was `TakeHeldItem`.

## What the player is holding

A direct typed or spoken line may carry `player_held_object` `{"name": "Alva's
Journal", "owner": "Alva"}` while the player holds an object with the grab key
or in a VR hand. It is a scene fact with no capability of its own, sent whether
or not an NPC may take the object, and it is not checked against anything.
`owner` is optional: the NPC the object belongs to, never the player. A missing
or malformed value is ignored. The ordinary turn then ends, after
`<speech_to_answer>` and its instruction, with

```text
>>Note: Varek is holding Alva's Journal in his hands right now. It belongs to Alva.
```

The pronoun follows the player's sex in `scene_observation`, "their" when the
game did not read it (`PlayerHeldObject`). A game that sends only `held_item`
gets the same note without the owner. Rechat follow-ups do not write it.

## Director scene notes

A scene note is short public text the player writes in Director Mode about the
current scene ("The tavern roof is on fire."). Every NPC that answers during
the same load reads it for five minutes. It is not an order and does not
change Director instructions above, which still go only to the chosen
companion and are never shown to an NPC.

`POST /api/v1/dialogue/director-note` takes one JSON object (at most 2,048
bytes):

| Field | Rule |
| --- | --- |
| `type` | exactly `dialogue.director.note` |
| `playthrough_id`, `session_id` | the UUIDs of the load, as on every dialogue request; `load_generation` and `client_load_id` are refused |
| `chain_id` | a new UUID per note; it names the note, so send the same one when retrying |
| `text` | 1 to 500 UTF-8 bytes after trimming; line breaks and runs of white space become one space; other control characters are refused |

Other fields are ignored. Answers:

- `202 {"type": "dialogue.accepted", "status": "accepted"}`: the note is
  stored, or a retry repeated a stored note with the same `chain_id` and text.
  The note is already readable when the answer arrives.
- `400 {"error": ...}`: the body is malformed, too large or out of the rules above.
- `409 {"error": ...}`: nothing was stored. The playthrough is not active, the
  session is not the playthrough's current load, Director Mode is off, the
  `chain_id` is already used with other text, that note has already expired,
  or the load already shows five unexpired notes.
- `503 {"error": "Director scene notes are unavailable."}`: a server failure.

A retry after a timeout or 503 is safe with the same `chain_id` and text. A
409 should not be retried as it is. The route needs only the Director Mode
switch: no Director model, no model or provider call, no queue message, no
dialogue request row and no history event. Its body reaches the plugin
access hook empty, like a Director instruction, so a hook may refuse it but
never read or replace the text. The response is not filtered. The health route
advertises the route as `server.capabilities.director_scene_notes`
([HEALTH.md](../HEALTH.md)); the game sends notes only after that answer gave
`true`.

The note is admitted under the same serialized dialogue lock as a Director
instruction, after the same load session check, so a save or load waits for
it. It is stored in `core_director_scene_note` with database wall-clock times and expires 300
seconds after it was written. A load deletes every note in its own
transaction. A later write removes notes of other loads.

While building an NPC prompt, the dialogue route reads the request's own
load's unexpired notes, oldest first. It reads them only for a resolved
answering NPC while Director Mode is on and the playthrough is still active
on that load. They are written as `<scene_notes>` after `<standing_orders>`:
the template `scene_notes`, then one escaped `- note` line each. The tag is
always reserved, so no plugin section can take it, and the context
sections hook never sees the notes. Prompt message plugins see the
rendered text. The answering NPC's `context.prompt_excluded_sections` may
list `scene_notes` to leave them out of its own prompts.

Only this route writes notes. Director instructions, the multi-actor scene
plan, player and NPC lines, narrator drafts and every other private reading
never become notes.
HerikaServer's other Director-era writers have no native counterpart and
write nothing here: the suggestion writer, smart impersonation, character
spawn, rituals, generated topics and SNQE.

## Director scene plan

`POST /api/v1/dialogue/director-scene` accepts one typed `dialogue.director.scene`
request. It is a different route from `dialogue.director` and
`dialogue.director.note`. Those two routes are unchanged: a Director
instruction is still one companion order, and a scene note is still public
text for the current load.

The body is one JSON object of at most 8,192 bytes. The request hooks may
refuse it and cannot read or change it. The health route advertises the route
as `server.capabilities.director_scene` ([HEALTH.md](../HEALTH.md)). The game
sends a scene only after that value is `true`.

| Field | Rule |
| --- | --- |
| `type` | exactly `dialogue.director.scene` |
| `playthrough_id`, `session_id` | the UUIDs of the active load. `load_generation` and `client_load_id` are refused |
| `chain_id` | a new UUID. It is the plan id. The same id is not admitted again |
| `gamets`, `gametm` | non-negative integers, as on a dialogue request |
| `text` | the off-stage direction, 1 to 1,000 UTF-8 bytes after trimming. Control characters are refused. It is not stored and is not spoken |
| `roster` | 1 to 6 actors, in the order the plan must keep |

Each roster entry has only `rid`, `character_id`, and an optional `offers`
object. `rid` is the actor's canonical runtime id and is not the player and
not `00000000`. `character_id` is that actor's stable id, an integer from 1
to 2147483647. The server resolves the rid on the active load and requires
the same character id. A duplicate rid or character id, an excluded actor, or
an actor with no usable name is refused. The server does not add actors.

`offers` lists the integer `1` flags this actor may use. The flags are
`companion_orders`, `seat_orders` (only together with `companion_orders`),
`inspect_surroundings`, `check_inventory`,
`sheathe_weapon`, `come_closer`, `toast`, `open_inventory`, `accept_gift`,
`training`, `follow_actor`, `inspect`, and `rent_room`. `sleep_orders` and
`action_receipts` are accepted only together, and only with `companion_orders`.
Any other flag, or a value other than `1`, is a 400. An omitted `offers` or an empty offers
object still admits the actor and names no actions. Come closer and toast are dropped while their existing hold or permission says they are
unavailable. Companion orders use the same withheld Follow and Wait rows as a
Director instruction. `seat_orders` adds Sit only. `go_to_sleep` is added only when
this actor sent `sleep_orders` and `action_receipts` with `companion_orders` and
the effective Go To Sleep policy is enabled. That global row is read once for
the admitted scene, including when the read is null, and each actor still uses
its own offer. A disabled or failed policy leaves that one action off this actor.
The line route reads the policy again before it sends a receipt. A plugin action runs on
the server (`ActionContract` execution `server`) and is not a game command, and
is not offered. `rent_room` is not put on the model's list unless this actor's
offer is the integer `1` and `RentRoomAction::freezeFee()` kept a fee from the
existing rent policy. A disabled action, a failed policy read, or a fee outside
1 through 100000 leaves it off that actor. The model is not given a price to
write. No new health capability is added: the game sends this offer only when
`server.capabilities.director_scene` and `server.capabilities.rent_room` are
both `true`, and only after the same innkeeper and bed qualification a direct
`rent_room: 1` line already requires.

`follow_actor` and `inspect` are the scene-support flags for those targeted
actions. They are not put on the model's list unless this actor also sends
`targets` with grounded rows for that action. `targets` is an object the actor
may omit. A current game that does not send it keeps the argument-free scene.
`targets.follow_actor` is the same list `FollowActorAction::candidates()`
already checks: exact `{rid, name, player, distance}` rows, distance a
finite number from 0 through 1024, not the actor, at most 32 rows. A row that check
drops is left out. `targets.inspect` is a list of exact `{rid, name, dead}`
rows, `dead` a boolean, not the actor and not `00000000`. A repeated rid is
left out. The actor is not advertised the action when no row remains, or when
`follow_actor` is still inside its existing 60-second hold. A target family
this route does not carry, a list that is not a list, more than 32 rows, or
targets without that actor's integer offer, is a 400.

Confirmed trading stays on the single-actor dialogue line. `ConfirmedTrading::origin()`
requires `type` `dialogue.request`, a non-empty `dialogue.text`, and
`NearbyItemObservation::origin()`. That observation requires
`FactionObservation::origin()` (the player as speaker, one direct listener,
`input_mode` `standard` or `voice`) plus `location.cell_rid` and that listener
in `actors.present`. `ConfirmedTrading::offerFor()` then requires that line's
complete `listener_inventory` (`truncated` false), owned by that one listener,
with one unequipped name and a count of at least 1. The two-step flag
`confirmed_trading_two_step` is bound on that same dialogue request, and the
published confirmation is `trade_offer`. A Director scene is
`dialogue.director.scene`, with a roster of up to six actors and none of those
fields, so that confirmation cannot be reused. `confirmed_trading` and
`confirmed_trading_two_step` are not scene offers. Item, faction, inventory,
and model-priced fare actions stay on the single-actor line as well.

Answers before any model call:

- `202 {"type": "dialogue.accepted", "status": "accepted"}`: the load, the
  cast, and the action lists were frozen. The direction is not in this answer.
- `400 {"error": ...}`: the body is malformed, too large, or names an offer
  this route does not carry.
- `409 {"error": ...}`: the playthrough is not active, the session is not the
  current load, Director Mode is off, no Director model is configured, the
  chain was already used, or an actor is no longer that character.
- `503 {"error": "Director Mode is unavailable."}`: a server failure before the 202.

The planning prompt lists each actor as `id`, `name`, and `actions`. Each
action keeps its leaf id. The summary is the one that speaker would already
have been shown: the catalog summary, a replaced Go To Sleep or rent summary,
and, for `follow_actor` and `inspect`, ` Name one of these targets exactly: `
plus that speaker's frozen names, in that order. `arguments.target` stays
`One exact target name from this speaker's list.` when those rows exist. When
that speaker's own frozen catalog contains two or more modes of one donor
group, `ActionGroups` prefixes those summaries with `Selector; mode <mode>; `.
Inventory still adds `no item filter` when that mode is active for this
speaker. A speaker granted only one mode of a group keeps the unlabeled
summary, including when another speaker in the same scene has the missing
mode. The prefix is not an action id. The response schema, the stored plan,
the queue message, sealed room fields, target fields, eligibility and receipts
are unchanged. The scene is still approved by the one existing decision call.

The Director model sets the scene and writes no dialogue. It turns the direction
into beats, one instruction per line for the NPC that plays it, and returns JSON:

```json
{
  "lines": [{"speaker": "c1", "listener": "player", "instruction": "c1 complains about the cold and asks for a fire."}],
  "actions": [{"speaker": "c1", "after_line": 1, "action": "sheathe_weapon"}]
}
```

`c1` is the first roster entry, then `c2`, in the request order. `listener`
is another of those ids or `player`. The server checks the whole reply before
it publishes anything. A speaker or listener outside the frozen cast, a line
instruction longer than 600 characters, control characters, more than five lines, more
than three actions, an action that is not on that actor's frozen list, an
action of an actor with no line up to its `after_line` (an action placed after
another actor's line goes to its own actor's nearest earlier one), or any field other than
the ones above rejects the scene. An argument-free action that adds
`arguments`, or any `parameters`, command, or script field, rejects the scene.
`follow_actor` and `inspect` require `arguments` to be an object whose only
key is `target`, a string. A missing target, another argument, a target that
is not a string, or a target that is not one of that speaker's frozen rows
rejects the scene. The target is checked with `ActionResolver::fieldsFor()`
and the action's existing selection. Another actor's rows do not count.
`rent_room` takes no `arguments`. A price, a target, an item, or any other
argument rejects the scene. The server seals `RentRoomAction::sealed()` from
the fee frozen for that speaker. Another actor's fee does not count. Any line
may be addressed to `player`, not only the last, and a line addressed to its own
speaker counts as one to `player`. No raw command, memory,
biography, or inventory is accepted from the Director.

Each NPC then plays its part (`DirectorScenePerformance`). In plan order, the
speaker's own dialogue model gets the full prompt of an unprompted line
(`unpromptedLinePrompt()`: profile, memories, relationships and history), with
the instruction, who is present and what was already said in the scene as its
turn. Its answer becomes the line's `text`; the instruction is not stored, sent
to the game or put in the history. The request log shows one
`dialogue.director.scene` call for the Director and one
`dialogue.director.scene.line` call per line. A line whose model fails is left
out with its actions and the rest are numbered again; a scene with no line left
is not published. The emotion, intensity and language of the answer go to the
voice and stay on the stored plan as `delivery`, which the game does not get.

The published queue message has type `dialogue.director.scene` and this body:

```json
{
  "type": "dialogue.director.scene",
  "schema": "chim.director_scene.plan.v1",
  "plan_id": "the chain UUID",
  "playthrough_id": "...",
  "session_id": "...",
  "cast": [{"order": 1, "rid": "FF000014", "character_id": 12, "name": "Tonhir"}],
  "lines": [{
    "line": 1,
    "speaker_rid": "FF000014",
    "speaker_character_id": 12,
    "speaker_name": "Tonhir",
    "listener_rid": null,
    "listener_character_id": null,
    "listener_name": "player",
    "text": "Spoken words.",
    "audio_file": "8f3c0b1e4a6d9c2f5b7a0e1d3c4f6a8b9d0e1f2a3b4c5d6e7f8091a2b3c4d5e6.wav"
  }],
  "actions": [{
    "after_line": 1,
    "speaker_rid": "FF000014",
    "speaker_character_id": 12,
    "action": "sheathe_weapon"
  }]
}
```

`schema` is `chim.director_scene.plan.v1`. `cast` is the admitted roster in
the same order, including actors who do not speak. `line` and `after_line`
are 1-based and stable. `listener_rid` null means the player. The queued
`action` object includes `after_line`, `speaker_rid`,
`speaker_character_id`, and `action`. Follow Actor and Inspect also include
the normalized `target_rid` for native validation against the actor's
captured targets before playback. Rent Room also includes the normalized
`cost_gold` integer for native validation against the sealed quote before
playback. The queued plan omits raw model arguments,
internal `fields`, and the actor's `eligible.candidates` and `rent_fee`. Names are
the resolved display names, copied from admission, not from the model. The
normalized fields are `fields.follow_actor` as `{target_rid}`,
`fields.inspect` as `{target_rid, target_name}`, and `fields.room_offer` as
`{chain_id, owner_rid, character_id, cost_gold}`. `chain_id` is the plan id.
`owner_rid` and `character_id` are that speaker. `cost_gold` is the frozen fee.

`audio_file` is the cache file name of that speaker's line, chosen with the
same NPC connector, stored voice, fallback, and voice filter a direct reply
uses (`NpcVoice` and `NpcDialogueAudio`). It is only a file name: letters,
digits, `_`, `-`, and `.`, at most 128 bytes, with no directory and no `..`.
`""` means the line is text only. The filesystem path is not sent. A missing
connector or a failed synthesis leaves the line as text and still publishes
the plan. The name is chosen after the plan checks out and before it is
queued, without holding the dialogue lock across the synthesis.

The same row is stored in `core_director_scene_plan` with `status` `published`. The stored document also
has `eligible`, the action ids frozen for each rid and character id. `eligible`
is not in the queue message. A row is `pending` until that check passes,
`cancelled` when generation stops, and `superseded` when a newer player line,
Director instruction, scene, or dialogue cancel takes the load. A load deletes
every row in the load's own transaction. Publishing checks the active session,
the pending message, supersession, and the same Director model again. The
message expires 90 seconds after admission. This route does not dispatch the
actions or write a receipt. Playback and action preparation are the line route
below.

## Director scene line

`POST /api/v1/dialogue/director-scene/line` accepts one typed
`dialogue.director.scene.line` report. It is the trusted completion of one
spoken line of a plan this server already delivered. The body is one JSON
object of at most 2,048 bytes. Request hooks may refuse it and cannot read or
change it. The response is not filtered. The same
`server.capabilities.director_scene` value covers this route: the game sends a
completion only after that value was `true`.

A skip or an interrupt is not a completion. The game sends those through the
existing `POST /api/v1/dialogue/cancel` route, which already marks the open
plan `superseded`. This route has no outcome field. A body that adds one is a
400.

| Field | Rule |
| --- | --- |
| `type` | exactly `dialogue.director.scene.line` |
| `playthrough_id`, `session_id` | the UUIDs of the active load |
| `chain_id`, `plan_id` | the same UUID. `plan_id` is the scene chain |
| `line_index` | the 1-based line of the delivered plan, from 1 to 5 |
| `plan_message_id` | the positive integer id of the delivered `dialogue.director.scene` message |
| `speaker_rid`, `speaker_character_id` | exactly the speaker of that line |

The server accepts the line only when that message is `delivered`, its payload
plan and chain are this plan, and the stored plan is still `published` on the
current load. The stored line and the delivered line must name the same
speaker and text. The speaker must still be in the stored cast. Line 1 is
first. Line N is accepted only after lines 1 through N-1 of this plan were
prepared. A second post of the same line and the same speaker is the stored
result: it does not claim a hold and does not queue another action. That
check happens before either side effect. A different speaker for a line
already prepared is a 409.

The first report of a line also records it in the history as a spoken dialogue
event, with the cast and the player as witnesses, so the NPCs remember the scene
in later turns. A line that was never delivered is not recorded.

For each action whose `after_line` is this line, in plan order, the server
publishes a `dialogue.action` only when all of these hold:

- the action id was frozen in `eligible` for this rid and character id;
- it is one of the argument-free actions this scene can already send:
  `follow_player`, `wait_here`, `end_order`, `take_seat`, `go_to_sleep`,
  `inspect_surroundings`, `check_inventory`,
  `sheathe_weapon`, `come_closer`, `toast`, `open_inventory`,
  `accept_gift`, and `training`;
  or it is `follow_actor` or `inspect` and the stored `fields` still match
  `ActionResolver::fieldsFor()` against that actor's frozen `eligible.candidates`;
  or it is `rent_room` and the stored `fields.room_offer` still equals
  `RentRoomAction::sealed()` for this plan chain, this speaker, and this
  actor's frozen `eligible.rent_fee`;
- a live recheck of that action's existing hold or permission still allows it.
  Come closer, toast, Follow, Wait, and `follow_actor` use the same
  availability they use on a direct line. `follow_actor` claims its existing
  60-second hold inside the dialogue lock, after the repeat check and after the
  line is reserved, and before the message is completed. Wait also reads its
  catalog switch again before the dialogue lock, and a disabled Wait is left out.
  `go_to_sleep` reads that same sleep policy again and is left out when it is
  disabled. It is sent only when `ActionReceipt::covers()` accepts the existing
  companion sleep shape, and that payload is marked `action_receipt: 1`.

Anything else is left out of this line and does not fail it. That includes a
raw command name, a console or Papyrus string, a targeted action with no
stored fields, a room quote whose fee no longer matches
`RentRoomAction::quoteFor()`, and every action that needs an item, amount,
faction, model price, or inventory. Those families are not dispatched from a
scene. A repeat of the
prepared line returns the stored message ids and does not claim the hold again.
A load deletes the plan, and a cancel retires it, before a later line can
publish those fields.

A published action uses the existing `dialogue.action` payload. It is bound to
the scene request, the load's `session_id`, the plan's `chain_id`, the plan's
`gamets` and `gametm`, and `result.owner_rid` / `result.character_id` of the
speaker. The result field is the one that action already publishes, such as
`result.sheathe_weapon: true` or `result.companion_order`. A sealed rental
publishes `result.action` `rent_room` and `result.room_offer` with exactly
`chain_id`, `owner_rid`, `character_id`, and `cost_gold`. The line route
sends it only when `RentRoomAction::quoteFor()` returns that same object.
Where
`ActionReceipt::covers()` already accepts that shape, the payload also has
`action_receipt: 1`. A scene Toast has no receipt mark, although `covers()`
accepts a direct one, because the scene toast posts no receipt. A rental quote is marked
because `covers()` already accepts `rent_room`. Holds are claimed inside the
dialogue lock, after the repeat check and after the line is reserved on the
stored plan, and before the message is completed. The HTTP response lists
the committed message IDs in dispatch order. The scene playback worker reads
each single-use message by ID. Socket notifications are disabled for these
messages so the regular dialogue handler cannot claim them first. The HTTP
response does not wait for action execution or receipts.

```json
{
  "type": "dialogue.director.scene.line",
  "playthrough_id": "9c41d7a2-5e83-4b6f-8a10-7d2e4f9b3c58",
  "session_id": "11111111-1111-4111-8111-111111111111",
  "chain_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
  "plan_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
  "line_index": 1,
  "plan_message_id": 15,
  "speaker_rid": "FF000014",
  "speaker_character_id": 12
}
```

A prepared line answers 200:

```json
{
  "type": "dialogue.director.scene.line",
  "status": "prepared",
  "duplicate": false,
  "plan_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
  "chain_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
  "playthrough_id": "9c41d7a2-5e83-4b6f-8a10-7d2e4f9b3c58",
  "session_id": "11111111-1111-4111-8111-111111111111",
  "plan_message_id": 15,
  "line_index": 1,
  "speaker_rid": "FF000014",
  "speaker_character_id": 12,
  "actions": [{"action": "sheathe_weapon", "message_id": 16}]
}
```

`duplicate` is `true` when this exact line was already prepared. It returns
the same ordered actions and message IDs. A targeted action also returns its
`target_rid`, allowing the client to match it to the exact action in the plan
before fetching the message. An empty `actions` array means the line was
prepared without dispatching an action.

Answers:

- `200` the object above. Preparation is finished. The game fetches each
  `dialogue.action` as usual.
- `400 {"error": ...}`: the body is malformed, too large, or carries a field
  this route does not accept.
- `409 {"error": ...}`: the playthrough is not active, the session is not the
  current load, the plan is not the delivered published plan, the speaker does
  not match, or the line is out of order.
- `503 {"error": "Director Mode is unavailable."}`: a server failure. A retry
  of the same line is safe: a preparation that committed is a duplicate, and
  one that did not commit has no hold and no action message.

## Plugin-requested scenes

The plugin API keeps the single-use moment_id for an explicit scene.
The server matches the plugin source, load and cast in order before planning.
Automatic requests from older clients receive 410. The server retains earlier
rows and no longer advertises automatic scenes.

## Addressed NPC equipment

The game may send `dialogue_target_equipment` with the player's original typed
or spoken direct line (`dialogue.request`, `routing.target_mode` `direct`,
`dialogue.input_mode` `standard` or `voice`): a small sample of the items the
NPC the line is routed to has equipped. It is HerikaServer's
`target_equipment` section, adapted: the NPC is always the line's exact
`routing.listener_rid`, never a name or a nearby row.

```json
"dialogue_target_equipment": {
  "owner_rid": "FF000D62", "session_id": "...", "chain_id": "...",
  "gamets": 1681783040, "gametm": 2967478298665300,
  "items": [{"name": "Steel Sword", "base_rid": "00013989", "base_plugin": "Skyrim.esm"}]
}
```

`owner_rid` must equal `routing.listener_rid`, and the stamps the line's own.
Items follow the nearby equipped items rules
(`managers/ContextManager/NearbyEquippedItems.php`): at most eight rows, the
same JSON bound, exact canonical plugin FormIDs, bad rows left out, repeats
kept once. Any other shape, an empty or unusable list, or an explicit `null`
drops the whole sample; the line goes on without it. There is no slot field
and the server never guesses one, from the plugin or otherwise: a mod-authored
item reads exactly like a vanilla one.

`api/index.php` removes the field before the request hooks, and the dialogue
route removes any copy a request filter adds, so no plugin, stored request,
history event or payload log has it. After `dialogue.request.received` the
line must still be routed to the same NPC with the same turn stamps, and it is
never a Rechat root or follow-up, observation, book or action reading. The
answering NPC must be resolved and be exactly that runtime ID.

The section is rendered after the `dialogue.prompt.messages` hook, for the
provider only, while the line is still pending in the active load, as a
private `<target_equipment>` message after the history. Hidden item names
(`context.prompt_excluded_items`) are left out, and only names are written. It
says the list is a sample that does not tell where an item is worn or what
else the NPC is or is not wearing. A turn that carries it is kept out of stored
prompts and payload logs, like the nearby sample. A line Oghma may route goes
without it, as for the nearby sample. When the inventory section of the same
prompt already lists every shown item as equipped, the section is left out as a
repeat.

`dialogue_target.equipment` in `context.prompt_excluded_sections` leaves the
section out for that NPC and changes nothing else. `nearby_actors` and its
`nearby_actors.equipment` keys do not affect it, and it does not affect them.
The listener inventory and its equipped markers, the actor roster and the
action choices are unchanged. The health route advertises the field as
`server.capabilities.dialogue_target_equipment` ([HEALTH.md](../HEALTH.md)).
