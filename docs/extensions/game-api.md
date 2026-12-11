# Game API: Papyrus, mod events and C++

Status: each item is marked **built** (in `chim.dll` on CHIM_4 `unstable` today) or **later**
(not in version 1).

The game half of a plugin talks to `chim.dll`. `chim.dll` talks to chevo. A plugin never opens its
own HTTP connection to the server.

## Built today

### `CHIM_Functions`: integration natives

Documented in [../mod-integration.md](../mod-integration.md). From step 3 the four integration natives below
are deprecated aliases of `CHIM_API` ([aliases](#aliases-and-deprecation)).

| Native | What it does |
|---|---|
| `bool sendContextEvent(String eventType, Actor[] actors, String[] roles, String payloadJson)` | Records an `ext.<id>.<name>` event. At most 16 actors; payload a JSON object up to 16 KiB with `text`. True means queued. |
| `bool requestExtensionComment(String eventType, Actor speaker, String detailsJson)` | Asks one NPC for one unprompted line; the extension writes the prompt in `dialogue.extension_comment`. Details up to 2 KiB. |
| `setMouthBusy(Actor npc, bool busy)`, `bool isMouthBusy(Actor npc)` | Holds an NPC's AI lines while an animation uses its mouth, up to `[Audio] MouthBusyWaitSeconds`. From step 3 the server is told too. |

Read-only helpers any mod may call: `getChimServerVersion()`, `getPluginVersion()`,
`isServerConnected()`, `isDependencyLoaded(String)`, `getConfigNumber`, `getConfigFlag`,
`getConfigText`. The `setConfig*` setters are for CHIM's MCM only, as are the faction export natives
below.

#### Send All Factions (CHIM MCM)

The MCM's Status page has **Send All Factions**. It sends every faction of the load order to the
server's Factions page in acknowledged batches of 200 (`POST /api/v1/factions/batch`), so the player
can name, describe or hide a faction before meeting its members. It never overwrites the user's names,
descriptions or visibility. Details: [../design/faction-export.md](../design/faction-export.md).

- After a load, `chim.dll` asks `GET /api/v1/factions/sync-status` once and runs the export by itself
  when the server has never had a complete export or the loaded plugins changed since the last one.
  `[Utilities] AutoSyncFactions=0` in `chim.ini` turns that check off; the MCM option works either
  way. A load or new game stops an automatic export quietly; a manual one keeps going.
- The MCM natives on `CHIM_Functions`:
  - `int startFactionExport()` starts an export and returns how many factions it sends. Pressed during an
    automatic export, it makes that export the player's own.
  - `int[] getFactionExportProgress()` returns `[running, total, sent, stored, refused, succeeded]`, flags 0 or 1.
  - `String getFactionExportMessage()` returns the progress line, or the final summary.

### `CHIMInteractExtensions`: actions registered from Papyrus

Documented in [../design/plugin-actions.md](../design/plugin-actions.md).

**Plugins with a server half do not use these.** Declare actions in `extension.json` and answer
with `CHIM_API.CompleteRequest` ([actions run in game](#actions-run-in-game)). That is the one
action path for plugins. The functions below are a separate, game-only path:

- `RegisterAction` adds an entry to the Interact chooser in the CHIM Master Menu. The player picks
  it; no server code is involved.
- `RegisterDialogueAction` offers the same entry to the NPC on the player's direct line, for a mod
  with no server half.
- Both answer with `CompleteAction(handler, requestId, step, …)`, not `CompleteRequest`.

```papyrus
Int Function GetApiVersion() Global Native   ; 1
Int Function RegisterAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native
Int Function RegisterDialogueAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native
Bool Function UnregisterAction(Form handler, String actionId) Global Native
Bool Function IsActionPending(Form handler, String requestId, Int step) Global Native
Bool Function CompleteAction(Form handler, String requestId, Int step, String status, String detail) Global Native
```

- At most 32 actions, 16 per handler. The `chim` namespace is reserved.
- Handler events `OnCHIMInteractAction` and `OnCHIMDialogueAction`. 15 seconds of real time to
  complete.
- Registrations are dropped on every load; register again on `CHIM_InteractActionsReady`.

These are **game-registered** actions for mods without a server half. Use the manifest path
([actions run in game](#actions-run-in-game)) for a plugin.

### Mod events sent before step 3

| Event | When | Arguments | Status |
|---|---|---|---|
| `CHIM_InteractActionsReady` | Once per load when action registration is ready | standard; `numArg` = API version | built |
| `CHIM_SpeechStarted` | An NPC AI line starts playing | `Event OnX(Form npc)` (one Form, pushed with `ModEvent.PushForm`) | built; **stable from this spec** |
| `CHIM_SpeechStopped` | That line stops | Same as `CHIM_SpeechStarted` | built; **stable from this spec** |

`CHIM_SpeechStarted` and `CHIM_SpeechStopped` are sent for AI lines played through
`CHIM_Helpers`. Game-authored lines do not send them. No second start and stop pair will be added.

## `CHIM_API` (built, step 3)

One Papyrus script, `CHIM_API`, shipped by the CHIM 4 mod (`papyrus/Source/CHIM_API.psc`, a byte copy of the
reference) with `chim.dll` registering its natives.
The reference copy is [CHIM_API.psc](CHIM_API.psc). Authors compile against it and **never ship
`CHIM_API.pex`**.

### Value rules

| Value | Rule |
|---|---|
| Event type | `ext.<id>.<name>`; `chim.dll` lowercases it first. |
| Extension id | As in [manifest.md](manifest.md#id). |
| JSON arguments | A JSON object, or `""` for none. Papyrus may change the case of strings, so `chim.dll` lowercases keys. String values keep their case. Use snake_case keys. |
| Threads | Every function may be called from any Papyrus thread. `chim.dll` copies the arguments and does the work on its own queues. |
| No game loaded | Functions that act return `False`. Getters still answer. |

### Host

```papyrus
Int Function GetApiVersion() Global Native   ; 1, or 0 when chim.dll is not loaded
Int Function GetApiLevel() Global Native     ; 0 at step 3, 1 from the plugin parity release; each later release that adds functions adds 1
```

| Level | Adds |
|---|---|
| 0 | Step 3: everything in this section not marked otherwise |
| 1 | `GetHostilesNearPlayer`, `IsInputCaptured`, the mod events `CHIM_LineSpoken`, `CHIM_MenuOpened`, `CHIM_MenuClosed` and `CHIM_ExtensionRemoved`, the C++ API, and the pushes `ext.say` and `ext.interrupt` |
| 2 | The bridges of chevo extension API 1.12 to 1.15: `RequestCommentInCombat`, comment results (`CHIM_ExtensionCommentResult`, `POST extensions/comment-result`), `in_combat` on `ext.comment`, the player in `SetActorState`, the C++ `requestCommentEx` and `callRoute`, the pushes `ext.letter` and `ext.director`, full `ext.turn` turns, and `is_essential` in `npc.add` |

Check for CHIM 4 without a Papyrus error when CHIM is missing:
`SKSE.GetPluginVersion("CHIM") > 0`.

### Events and comments

```papyrus
Bool Function SendContextEvent(String eventType, Actor[] actors, String[] roles, String payloadJson) Global Native
Bool Function RequestComment(Actor speaker, String eventType, String detailsJson) Global Native
```

Same rules as `sendContextEvent` and `requestExtensionComment` today. `RequestComment` follows the
comment rules: it is skipped while the player talks, another line plays or a fight goes on.

```papyrus
Bool Function RequestCommentInCombat(Actor speaker, String eventType, String detailsJson) Global Native  ; level 2
```

Level 2. The same request, but a fight does not hold the line back: it may be asked for and played
while the player or the speaker fights. Every other rule stays (talking, another line, a narrator
reply). The request then carries `"in_combat": true` when somebody fights.

#### Comment results (level 2)

Every comment that `RequestComment`, `RequestCommentInCombat`, `requestComment(Ex)` or `ext.comment`
queued (a `True` return) ends with exactly one result:

| `status` | `numArg` | When |
|---|---|---|
| `spoken` | 1 | The line played. |
| `skipped` | 0 | No line was written: the game's own gate (`busy`, `push_to_talk`, `comment_owned`, `no_speaker`, `not_supported`, `session_changed`, `speaker_gone`, `not_queued`), or the server's `skipped` answer (its `reason`), `refused`, `no_answer` or `withdrawn`. |
| `failed` | -1 | The server accepted it but the line never played: `interrupted`, `not_played` or `retired` (a newer line, a load or the timeout took its place). |

The result goes three ways:

- Mod event `CHIM_ExtensionCommentResult`: `sender` = the speaker, `numArg` as above, `strArg` =
  `{"extension_id", "event", "speaker_character_id", "status", "reason", "request_id", "chain_id", "in_combat"}`.
  Absent text values are `""`; `speaker_character_id` is 0 when the NPC has no character yet.
- `POST /api/v1/extensions/comment-result` (chevo extension API 1.12), when the speaker has a character.
  chevo hands it to the extension's deferred `extension.comment.completed` hook.
- The C++ `requestCommentEx` callback, on the game thread.

### Busy mouth and overrides

```papyrus
Function SetMouthBusy(Actor npc, Bool busy) Global Native
Bool Function IsMouthBusy(Actor npc) Global Native
Bool Function BeginOverride(Actor npc, String key, String value, String scopeId) Global Native
Bool Function EndOverride(String scopeId) Global Native
```

- `SetMouthBusy` also tells the server (scope `mouth:<rid>`, key `busy`), so it does not pick a busy
  NPC for an unprompted line ([wire](#game-to-server)).
- Override keys: `mute`, `busy`, `listen_distance`, `comment_cooldown`
  ([server-api.md](server-api.md#overrides)). `scopeId` is 1–64 characters of `[A-Za-z0-9_.:-]` you
  choose, not starting with `mouth:`. Overrides end on `EndOverride`, a game load or a change of place
  (another interior cell or worldspace). Each begin and end is reported to the server.

### Release an NPC from CHIM

```papyrus
Bool Function ReleaseActor(Actor npc, String scopeId) Global Native
Bool Function ResumeActor(String scopeId) Global Native
```

`ReleaseActor` stops every CHIM system that moves the NPC: companion orders, Background Life driving
and schedule tasks. It goes through one owner of NPC control in `chim.dll`, not a new fourth path.
`ResumeActor` gives control back in the same order. A release also ends on a game load.

### Player confirmation

```papyrus
Bool Function Confirm(Actor npc, String text, String token) Global Native
```

Shows CHIM's Allow and Cancel prompt with `text` (1–200 characters). The answer arrives as the mod
event `CHIM_Confirmed`: `strArg` = `token`, `numArg` = 1 allowed, 0 cancelled, -1 timed out after 30
seconds, `sender` = `npc`. Returns `False` when the prompt cannot be shown (no Prisma UI, another
prompt open). Treat `False` as cancelled.

### Extension status and settings

```papyrus
Int Function GetExtensionStatus(String id) Global Native
String Function GetExtensionVersion(String id) Global Native
Bool Function IsExtensionEnabled(String id, String minVersion) Global Native
String Function GetExtensionSetting(String id, String key) Global Native
```

| Code | State | Meaning |
|---|---|---|
| 0 | absent | Not in this game, or unknown id. |
| 1 | pending | Found, sync not finished. |
| 2 | enabled | Running. |
| 3 | user_disabled | The player turned it off on Server Plugins. |
| 4 | incompatible | Needs a newer server, a missing or conflicting extension, a bad manifest, or the server cannot sync. |
| 5 | failed | Files, upload, install or migration failed, or auto-disabled after errors. |
| 6 | missing_plugin | A plugin in `requires.plugins` or `requires.skse` is not loaded. |

- `IsExtensionEnabled`: `True` when the status is 2 and the version is at least `minVersion`. `""`
  means any version.
- `GetExtensionSetting`: the setting as text (`"true"`, `"false"`, numbers as JSON, strings as is),
  or `""`. Values come from the last sync and from status pushes. A `secret` setting (chevo API 1.14)
  never reaches the game, so it reads `""`.

### Live actor state

```papyrus
Bool Function SetActorState(Actor npc, String key, String text, Int ttlSeconds) Global Native
Bool Function ClearActorState(Actor npc, String key) Global Native
```

Puts a short fact about an NPC into nearby NPCs' prompts, the same place as
`withNearbyActorCustomState`. `npc` may also be the player (level 2, chevo API 1.12): the facts then
appear as a `<player_state>` section in NPC prompts. `key` is `<id>.<name>` of your extension. `text` is 1–160 characters.
`ttlSeconds` 1–3,600.

The server keeps the fact for the load until it expires (chevo API 1.7.1, capability `actor_state`).
It is shown on the player's ordinary line to an NPC that has the actor nearby, under the same bounds
and exclusions as an extension's fact. Several keys on one actor are joined while they fit; the
`dialogue.context.sections` hook sees them and may replace them.

### Actions run in game

This is the action path for plugins: declare the action in `extension.json`, run its server
handler, then answer in Papyrus with `CompleteRequest`.

```papyrus
Bool Function CompleteRequest(String requestId, String status, String detail) Global Native
```

When an extension action has `game.script` in its manifest ([manifest.md](manifest.md#actions)),
`chim.dll` calls a global function on that script:

```papyrus
Function OnChimAction(String requestId, String asAction, Actor akActor, ObjectReference akTarget, Float value, String argsJson) Global
```

- Name the parameters as you like, but not `action` or `actor`: Papyrus is case-insensitive, so they
  clash with the types `Action` and `Actor` and a function body that uses them may not compile.
- `asAction` is the wire name, for example `GrantBlessing`. `akTarget` is `None` for an action the NPC
  chose in dialogue. `argsJson` holds the checked arguments and the `ActionOutcome` data from the
  server handler.
- With `"confirmation": "prisma_action"` the player sees Allow and Cancel before the call. Cancel or
  no answer ends the request as `skipped` and the function is not called.
- Answer with `CompleteRequest(requestId, status, detail)`: `status` is `succeeded`, `failed`,
  `skipped` or `unknown`; `detail` up to 200 bytes. Exactly one call returns `True`.
- No answer within the action's timeout (15 seconds of real time today) gives `expired`.
- The result goes to the server's `extension.action.completed` hook.

The dynamic action functions of `CHIMInteractExtensions` are also on `CHIM_API` with the same
names and rules: `RegisterAction`, `RegisterDialogueAction`, `UnregisterAction`,
`IsActionPending`, `CompleteAction`. They are the game-only Interact chooser path
([above](#chiminteractextensions-actions-registered-from-papyrus)), not a second action system for
plugins.

### Player surroundings and input (level 1)

```papyrus
Int Function GetHostilesNearPlayer(Float radius) Global Native
Bool Function IsInputCaptured() Global Native
```

- `GetHostilesNearPlayer`: how many living, loaded actors within `radius` game units of the player are hostile to
  the player or in combat. `radius` is 1–8,192. Returns -1 for a radius out of range or while no game is loaded. It
  reads the game's loaded actors (the high process list), the same list CHIM's own nearby checks use. Use it to hold
  back a scene while a fight goes on nearby.
- `IsInputCaptured`: `True` while a CHIM window has the keyboard: the chat, an Allow and Cancel prompt, the Interact
  window or one of CHIM's menus. A hotkey mod should not act then.

Both run on the game thread (normal Papyrus scheduling).

### Logging

```papyrus
Function Log(String id, String text) Global Native
```

Later (not in version 1). Writes to chevo's log under `Extension:<id>`.

## Mod events (built, step 3)

Receive with `RegisterForModEvent`. Unless stated, the signature is the standard
`Event OnX(String eventName, String strArg, Float numArg, Form sender)`. Registrations do not
survive a load; register again in `OnPlayerLoadGame`.

| Event | When | Arguments |
|---|---|---|
| `CHIM_Ready` | Once after each load or new game, when `CHIM_API` accepts calls | `numArg` = game API version (1) |
| `CHIM_ExtensionsReady` | After each sync answer, and after status changes pushed by the server | `numArg` = enabled extensions |
| `CHIM_ServerConnected` | The server socket comes up | none |
| `CHIM_ServerLost` | The server socket goes away | none |
| `CHIM_Confirmed` | The player answered `Confirm` | see [Confirm](#player-confirmation) |
| `CHIM_Ext_<snake>_<name>` | `game()->sendModEvent()` from that extension | `strArg` = JSON object (at most 4 KiB), `numArg` = number |
| `CHIM_ExtensionRemoved` | Level 1. In a loaded game, after a sync answer lists an extension as removed (its mod folder is gone) | `strArg` = extension id |
| `CHIM_LineSpoken` | Level 1. An AI line starts: an NPC's, the player's voiced line or a narration line on the speech queue | `strArg` = the line's text as shown; `sender` = the speaker, `None` for the narrator |
| `CHIM_MenuOpened`, `CHIM_MenuClosed` | Level 1. Any game or SKSE menu opens or closes while a game is loaded | `strArg` = the menu name, for example `InventoryMenu` |
| `CHIM_ExtensionCommentResult` | Level 2. An extension comment ended ([comment results](#comment-results-level-2)) | `strArg` = result JSON; `numArg` = 1 spoken, 0 skipped, -1 failed; `sender` = the speaker |

`CHIM_ExtensionRemoved` lets a plugin's leftover scripts clean up, for example remove its spells,
before the user deletes the plugin's ESP. The sync answer (chevo extension API 1.8) repeats its `removed` list
(`[{id, version, since}]`) on every sync, so `chim.dll` sends the event once per `(id, since)` and remembers the
pairs it sent in `Data/SKSE/Plugins/chim_extensions_removed.json` (next to `chim.ini`). A pair the server stops
listing is forgotten, so a later removal of the same extension is sent again. A removal listed while no game is loaded
is sent after `CHIM_Ready` of the next load.

`CHIM_LineSpoken` is sent once per line as its subtitle shows, next to `CHIM_SpeechStarted` (which carries only the
NPC). Game-authored lines CHIM only voices are not sent. The narrator's private window (a direct narrator reply) is not
sent either; narration lines inside an NPC reply are.

## C++ API (built, level 2)

For SKSE plugins. It replaces private HTTP clients. Header: [CHIM_API.h](CHIM_API.h); `chim.dll` builds against a
byte copy of it (`src/features/extensions/CHIM_API.h`).

1. At `SKSE::MessagingInterface::kPostLoad`, register a listener for sender `"CHIM"`.
2. At `kPostPostLoad`, `chim.dll` sends one message: type `ChimApi::MESSAGE_INTERFACE`
   (`0x43484941`, "CHIA"), data `const ChimApi::ChimApiV1*`, length `sizeof(ChimApiV1)`.
3. Keep the pointer. It stays valid until the process exits. No message means no CHIM.

```cpp
// Keeps the CHIM interface that chim.dll sends once at kPostPostLoad.
static const ChimApi::ChimApiV1* g_chim = nullptr;

void onChimMessage(SKSE::MessagingInterface::Message* argMessage) {
    if (argMessage->type == ChimApi::MESSAGE_INTERFACE && argMessage->data &&
        argMessage->dataLen >= sizeof(ChimApi::ChimApiV1)) {
        g_chim = static_cast<const ChimApi::ChimApiV1*>(argMessage->data);
    }
}
```

| Field | Same rules as |
|---|---|
| `size`, `level` | `sizeof` the struct `chim.dll` built; `CHIM_API.GetApiLevel()` |
| `sendContextEvent(eventType, actors, roles, count, payloadJson)` | `SendContextEvent` |
| `requestComment(speaker, eventType, detailsJson)` | `RequestComment` |
| `setMouthBusy(actor, busy)`, `isMouthBusy(actor)` | `SetMouthBusy`, `IsMouthBusy`; `setMouthBusy` is `false` only for a null actor |
| `setActorState(actor, key, text, ttlSeconds)`, `clearActorState(actor, key)` | `SetActorState`, `ClearActorState`; `text` null or `""` clears |
| `beginOverride(actor, key, value, scopeId)`, `endOverride(scopeId)` | `BeginOverride`, `EndOverride` |
| `releaseActor(actor, scopeId)`, `resumeActor(scopeId)` | `ReleaseActor`, `ResumeActor` |
| `confirm(actor, text, token, callback, context)` | `Confirm`. With a `callback` the answer goes to it on the game thread instead of `CHIM_Confirmed`. |
| `extensionStatus(id)` | `GetExtensionStatus` |
| `extensionVersion(id, buffer, bufferSize)` | `GetExtensionVersion`, written like `extensionSetting` |
| `isExtensionEnabled(id, minVersion)` | `IsExtensionEnabled` |
| `extensionSetting(id, key, buffer, bufferSize)` | `GetExtensionSetting`; returns the full length, writes a NUL-terminated copy |
| `completeRequest(requestId, status, detail)` | `CompleteRequest` |
| `hostilesNearPlayer(radius)` | `GetHostilesNearPlayer`; game thread only, -1 elsewhere |
| `isInputCaptured()` | `IsInputCaptured`; game thread only, `false` elsewhere |
| `requestCommentEx(speaker, eventType, detailsJson, inCombat, callback, context)` | Level 2. `RequestComment`, or `RequestCommentInCombat` with `inCombat`. `callback(result, reason, context)` hears the [result](#comment-results-level-2) once on the game thread after a `true` return; `nullptr` for none. |
| `callRoute(extensionId, method, path, queryJson, bodyJson, callback, context)` | Level 2. [Calls the extension's own server route](#route-calls-level-2). |
| `addPushListener(extensionId, callback, context)` | Receives that extension's pushes. Returns a handle, or 0 (bad id, null callback, or 64 listeners already). |
| `removePushListener(handle)` | Unknown handles are ignored. |

Pushes (`callback(kind, name, json, context)`):

| `kind` | `name` | `json` |
|---|---|---|
| `PushKind::MOD_EVENT` | The part after `CHIM_Ext_<snake>_` | `{"str_arg": "<text>", "num_arg": <number>}`. The Papyrus mod event is sent as well. |
| `PushKind::ACTION` | The action's wire name | `{"request_id", "actor_form_id", "target_form_id" (0 for none), "value", "args_json"}` |

While an extension has a listener, its actions run in game go to the listener instead of `<script>.OnChimAction`,
after the same confirmation. Answer each with `completeRequest`, within the action's timeout. The manifest still needs
`game.script`, because the server only sends `ext.action` for actions that have one.

Registered (handler `Form`) actions of `CHIMInteractExtensions` stay Papyrus only.

Thread rules:

- Every function may be called from any thread unless the table says otherwise. Arguments are copied. Context events
  and comments wait on one bounded game-thread queue (64 calls); a full queue returns `false`.
- `RE::Actor*` arguments must be valid during the call. Only the form ID is read then; the actor is looked up again on
  the game thread. An actor gone by then is skipped.
- Push and confirm callbacks run on the game thread. Keep them short. Strings are valid only during the call. A callback
  must not throw; `chim.dll` logs one that does and keeps the listener.
- `ChimApiV1` only gains fields at the end. Check `size` before reading a newer field.

### Route calls (level 2)

`callRoute` lets an extension's SKSE plugin reach its own server half without an HTTP client of its own. `chim.dll`
posts, off the game thread, for the load being played (chevo extension API 1.12):

```json
POST /api/v1/extensions/route
{"playthrough_id": "…", "session_id": "…", "extension_id": "my-plugin",
 "method": "POST", "path": "cases/12", "query": {"page": "2"}, "body": {"verdict": "guilty"}}
```

- `method`: `GET`, `POST`, `PUT`, `PATCH` or `DELETE`. `path`: what follows `/api/v1/ext/<id>/`, at most 512 bytes,
  no `?`. `queryJson`: a JSON object of string values, or `nullptr`/`""`. `bodyJson`: any JSON value (a JSON string
  reaches the route as written), or `nullptr`/`""` for none. At most 64 KiB in all, and 16 calls waiting at once.
- The route runs after `app.boot`; its `ExtensionRoute::fromGame()` is true and it sees the load.
- `callback(httpStatus, routeStatus, bodyJson, context)` runs once on the game thread. `httpStatus` 200: the route ran,
  `routeStatus` and `bodyJson` are its answer. A route that answers an empty PHP array gives `bodyJson` `[]`, not
  `{}`; accept both when you expect an object. 404 (`not_found`: not enabled or no route), 409 (`stale_session`), 400
  (`bad_request`) and 500 (`internal_error`) give `routeStatus` 0 and the error object. `httpStatus` 0 with `"null"`:
  no answer, or a new load began before it was sent.
- `false`, with no callback, for a bad argument, no loaded game or 16 calls already waiting.

```cpp
// Hears the route's answer on the game thread.
void onCase(int argHttpStatus, int argRouteStatus, const char* argBodyJson, void*) {
    SKSE::log::info("case answer {} {} {}", argHttpStatus, argRouteStatus, argBodyJson);
}

if (g_chim && g_chim->size >= offsetof(ChimApi::ChimApiV1, callRoute) + sizeof(g_chim->callRoute)) {
    g_chim->callRoute("my-plugin", "POST", "cases/12", R"({"page":"2"})", R"({"verdict":"guilty"})", &onCase, nullptr);
}
```

### Example

```cpp
#include "CHIM_API.h"

// Keeps the table chim.dll sends once at kPostPostLoad.
static const ChimApi::ChimApiV1* g_chim = nullptr;

// Hears pushes for "my-mod" on the game thread.
void onPush(ChimApi::PushKind argKind, const char* argName, const char* argJson, void*) {
    if (argKind == ChimApi::PushKind::ACTION) {
        // Read request_id from argJson, run the action, then:
        // g_chim->completeRequest(requestId, "succeeded", "");
    }
}

// Takes the table and adds the listener.
void onChimMessage(SKSE::MessagingInterface::Message* argMessage) {
    if (argMessage->type == ChimApi::MESSAGE_INTERFACE && argMessage->data && argMessage->dataLen >= sizeof(ChimApi::ChimApiV1)) {
        g_chim = static_cast<const ChimApi::ChimApiV1*>(argMessage->data);
        g_chim->addPushListener("my-mod", onPush, nullptr);
    }
}

// At kPostLoad: SKSE::GetMessagingInterface()->RegisterListener(ChimApi::SENDER_CHIM, onChimMessage);
```

## Aliases and deprecation

Since `CHIM_API` shipped (step 3), the old calls are aliases. Each does what the new call does and
logs one warning per load naming the new call. None is removed before game API 2
([versioning.md](versioning.md#deprecation)).

| Old call | New call |
|---|---|
| `CHIM_Functions.sendContextEvent(eventType, actors, roles, payloadJson)` | `CHIM_API.SendContextEvent` |
| `CHIM_Functions.requestExtensionComment(eventType, speaker, detailsJson)` | `CHIM_API.RequestComment(speaker, eventType, detailsJson)` |
| `CHIM_Functions.setMouthBusy`, `isMouthBusy` | `CHIM_API.SetMouthBusy`, `IsMouthBusy` |
| `CHIMInteractExtensions.*` | Same names on `CHIM_API` |

`CHIM_InteractActionsReady` keeps being sent. The read-only `CHIM_Functions` getters stay where they
are and are not aliased.

## Wire messages (step 3)

What `chim.dll` sends and accepts for `CHIM_API` and the server's `game()` pushes. chevo's side is the
contract (extension API 1.6, `GameBridge` and `api/v1/extensions-game.php`); `chim.dll` matches it.
Actors in calls are `{"plugin": "Skyrim.esm", "refid": "000A2C94"}`, as in the BGL calls: the
plugin's local refid, or plugin `""` with the full rid for a runtime actor. `character_id` is sent
next to them.

### Server to game

RPC calls (`rpc.request`) on the game socket. Each runs on the game thread. Every `params` has:

```json
{"playthrough_id": "<uuid>", "session_id": "<uuid>", "extension_id": "<id>", "request_id": "<uuid>"}
```

- A call for a load the game no longer plays answers `ok: false`, error `not_in_game`.
- Any other well-formed call answers `{"accepted": true}` at once. The work runs on the owner's own
  path; a comment or turn that cannot be asked for now is logged, not an error.
- Malformed calls answer `bad_params`; an actor that is not loaded answers `actor_not_found` or
  `target_not_found`. Too many open actions or turns answer `busy`; a repeated `request_id` answers
  `duplicate_request`.

| Method | Extra `params` | Game does |
|---|---|---|
| `ext.notify` | `text` (1–160 characters), `chat` (bool) | HUD line; with `chat`, also a system line in CHIM's chat |
| `ext.comment` | `speaker: {actor, character_id}`, `event` (`ext.<id>.<name>` of the caller), `details` (object up to 2 KiB), `in_combat` (bool, level 2) | Same path as `RequestComment` (`RequestCommentInCombat` with `in_combat`): posts `dialogue.extension_comment`. Its [result](#comment-results-level-2) carries the push's `request_id`. |
| `ext.turn` | `speaker: {actor, character_id}` or `speaker: {"narrator": true}`, `as_player` (string or null); level 2: `full` (bool), `line`, `rechat` (bool) | Waits for the floor, then asks for the turn ([below](#asking-for-a-waiting-turn)) |
| `ext.director` | `moment_id`, `roster` (`[{actor, character_id}]`, 1–6, in speaking order), `expires_in_seconds` | Level 2 (chevo API 1.13). Waits for the floor like a turn, then sends the ordinary `dialogue.director.scene` with that `moment_id`, no `text` and the roster in that order (each actor's `rid` and `character_id`, no offers). Kept until 5 seconds before it expires; the scene path owns it once queued. |
| `ext.letter` | `from` (`{actor, character_id, name}` or `{courier: true}`), `recipient: {player: true}`, `title` (one line, 1–120 characters), `body` (1–4,000 characters), `delivery` (`courier` or `hand`) | Level 2 (chevo API 1.12). Stores `body` under `title` and makes a readable note named `title` (the Background Life letter note). `courier`: given to the vanilla courier. `hand`: when `from.actor` is loaded within 1,024 units in the player's cell, added to the player's inventory with a HUD line "<name> handed you a letter."; otherwise by courier. No receipt. |
| `ext.action` | `action`, `script`, `actor`, `actor_character_id`, `target` (actor or null), `value`, `args_json` (string), `confirmation` (`none` or `prisma_action`), `timeout_seconds` | [Actions run in game](#actions-run-in-game) |
| `ext.mod_event` | `event` (`CHIM_Ext_<snake id>_<name>` of the caller), `str_arg` (JSON text up to 4 KiB), `num_arg` | Sends the mod event |
| `ext.override` | `op: "begin"` with `scope_id`, `actor`, `character_id`, `key`, `value`; or `op: "end"` with `scope_id` | Begins or ends the scoped override in game. Not reported back: the server already has it. |
| `ext.say` | `speaker: {actor, character_id}` or `speaker: {"narrator": true}`, `text` (1–500 characters), `audio_file` (cache file name, or `""`) | Level 1 (chevo API 1.8). Queues one line on the speech queue, after any line already waiting. The audio is fetched like a dialogue result's `speech.audio_file`; `""` shows the subtitle only. The narrator speaks with the centered voice. A muted or busy-mouthed NPC skips it like any line. A full queue answers `busy`. Nothing is sent back to the server. |
| `ext.interrupt` | `target: {"all": true}`, `{"narrator": true}` or `{actor, character_id}` | Level 1 (chevo API 1.8). `all` stops the line playing and drops every waiting line. `narrator` cancels a narrator reply being prepared and stops and drops narration lines. An NPC target stops that NPC's line and drops its waiting lines and the reply parts it owns; other speakers keep theirs. |

Actions chosen in dialogue send `target: null`. With `confirmation: "prisma_action"` the player sees
Allow and Cancel first, for up to `timeout_seconds`. Cancel or no answer ends the request as `skipped`
(`detail` `cancelled` or `no_answer`); a prompt that cannot be shown gives `skipped`
(`confirmation_unavailable`). After Allow, or without confirmation, the script is called and has
`timeout_seconds` to answer.

#### Replies from another NPC than the one addressed

An extension may send the player's line to another present NPC (`DialogueRequestPayload::withListener()`, chevo API
1.8). The reply then names that NPC as `speaker_rid`. `chim.dll` plays it like any reply. When the player's line
started a Rechat exchange, the first reply from that NPC becomes the exchange's responder if the NPC is in the
exchange's audience as the same `speaker_character_id`; otherwise the reply plays as an ordinary line without Rechat.

#### Asking for a waiting turn

`chim.dll` keeps the turn for up to 115 seconds (the server keeps it 120) and asks every 3 seconds
until the floor is free: no push-to-talk, comment, speech or narrator reply holds it, and for an NPC
the speaker still passes the idle speaker rules as the same `character_id`.

- **NPC**: `POST /api/v1/dialogue/request`, the same body and checks as an extension comment, with
  `turn_id` in place of `event` and `details`:

  ```json
  {"type": "dialogue.extension_turn", "turn_id": "<request_id of ext.turn>", "chain_id": "<new uuid>",
   "playthrough_id": "…", "session_id": "…", "gamets": 0, "gametm": 0,
   "speaker_rid": "<rid>", "speaker_character_id": 12}
  ```

  202 ends the wait; the line arrives as a `dialogue.result` with `kind: companion_comment`. A 200
  `skipped` with reason `busy`, or no answer, asks again later. Any other answer ends the turn. A
  non-empty `as_player` is shown in CHIM's chat as the player's line once, when the first request
  is queued.
- **Full NPC turn** (level 2, `full: true`, chevo API 1.13): the same `dialogue.request` as a typed player line to
  that NPC (`routing.listener_rid` = the speaker, `target_mode` `direct`, `input_mode` `standard`, reason
  `extension`, every action offer, scene and Rechat fields), with `dialogue.text` exactly the push's `line` and one
  extra field `"extension_turn": {"turn_id": "<request_id of ext.turn>", "character_id": <speaker>}`. A different
  `dialogue.text` uses the turn up: the server answers `ignored` / `unknown_turn` and refuses the turn from then on.
  `as_player` and `line` hold at most 1,000 characters (Unicode characters, not bytes), the server's own rule; a
  longer one is refused with `bad_params`. The player's
  whisper or shout, Cheat Mode and Auto Chat choices are not attached. `rechat: false` sends no Rechat fields. The line
  is shown as the player's only when `as_player` was given; the marker the server sends otherwise (`...`) is never
  shown. A 202 (`accepted`, or `ignored` with `unknown_turn`) ends the wait; no answer asks again; any other answer
  ends the turn without a chat notice. Without `full`, the short path above is used.
- **Narrator**: the narrator checkpoint `generate` with a new `operation_id`, the current `scene`, and
  `"trigger": {"kind": "extension", "occurrence_id": "<request_id of ext.turn>"}`. It is sent only
  while the selected narrator is quiet. A `busy` skip asks again; `unknown_turn` or any other answer
  ends the turn. `as_player` is ignored.

### Game to server

All are `POST` on the ordered queue with the ready load's `playthrough_id` and `session_id`. `override`
and `actor-state` are tied to the load: a load withdraws one not yet sent. `action-result` is always
sent; after a load the server answers `stale_session`.

| Path | Body besides the load ids | Sent when |
|---|---|---|
| `/api/v1/extensions/override` | `{"op": "begin", "scope_id", "character_id", "key", "value"}` | `BeginOverride` from Papyrus, for an NPC the server registered. |
| | `{"op": "end", "scope_id"}` | `EndOverride` that ended at least one override. |
| | `{"op": "begin", "scope_id": "mouth:<rid>", "character_id", "key": "busy", "value": "true"}` and `{"op": "end", "scope_id": "mouth:<rid>"}` | Each `SetMouthBusy(npc, true)` and `SetMouthBusy(npc, false)`. |
| | `{"op": "clear"}` | Each load, and each change of place (interior cell or worldspace). After a clear, NPCs still marked busy-mouthed are reported again. |
| `/api/v1/extensions/actor-state` | `{"rid", "key", "text", "ttl_seconds"}` | `SetActorState`; `ClearActorState` sends `text` `""` and `ttl_seconds` 0. |
| `/api/v1/extensions/action-result` | `{"request_id", "status", "detail"}` | `CompleteRequest`, a cancelled or unshown confirmation (`skipped`), a script that could not be called (`failed`), or `expired` after `timeout_seconds` or on a load (`detail` `"load"`). Exactly once per request. |
| `/api/v1/extensions/comment-result` | `{"event", "speaker_character_id", "status", "reason"?, "request_id"?, "chain_id"?, "in_combat"}` | Level 2. Once per extension comment ([comment results](#comment-results-level-2)), tied to the load. `request_id` only for `ext.comment`; `chain_id` once the comment was sent. |
| `/api/v1/extensions/route` | `{"extension_id", "method", "path", "query"?, "body"?}` | Level 2. `callRoute` ([route calls](#route-calls-level-2)), tied to the load. |

`scope_id` is 1–64 characters of `[A-Za-z0-9_.:-]`, the server's rule; Papyrus scopes may not start
with `mouth:`.

### Status push

A `notification` frame on the game socket:

```json
{"type": "notification", "data": {"type": "extensions.status", "status": {"<id>": {"state": "user_disabled", "code": 3, "version": "1.0.0", "source": "mod", "reason": "user", "message": ""}}}}
```

`data` may also carry `"settings": {"<id>": {...}}`, the same shape as the sync answer, without `secret` settings.
chevo adds it when an enabled extension's settings are saved and when an extension is enabled. `chim.dll`
replaces those extensions' settings, merges the status, shows a plain HUD line for each extension
that turned `failed` ([sync.md](sync.md#hud-lines)) and sends `CHIM_ExtensionsReady`.

### NPC control

`ReleaseActor` goes through one owner in `chim.dll` (`NpcControl`). It ends the NPC's companion order
(on the next player update, without a notice), its Background Life slot and its schedule task, in that
order. While released, companion orders, `bgl.drive` and `schedule.task.apply` refuse the NPC with
`extension_released`. `ResumeActor` lifts the refusal; nothing is re-applied, so each system takes the
NPC again through its normal path.
