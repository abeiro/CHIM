# Game API: Papyrus, mod events and C++

Status: each item is marked **built** (in `chim.dll` on CHIM_4 `unstable` today) or **planned
(step N)**.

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
`getConfigText`. The `setConfig*` setters are for CHIM's MCM only.

### `CHIMInteractExtensions`: actions registered from Papyrus

Documented in [../design/plugin-actions.md](../design/plugin-actions.md).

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

These are **game-registered** actions. Actions declared by an extension's server half are a
separate path ([actions run in game](#actions-run-in-game)).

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
Int Function GetApiLevel() Global Native     ; 0 at step 3; each later release that adds functions adds 1
```

Check for CHIM 4 without a Papyrus error when CHIM is missing:
`SKSE.GetPluginVersion("CHIM") > 0`.

### Events and comments

```papyrus
Bool Function SendContextEvent(String eventType, Actor[] actors, String[] roles, String payloadJson) Global Native
Bool Function RequestComment(Actor speaker, String eventType, String detailsJson) Global Native
```

Same rules as `sendContextEvent` and `requestExtensionComment` today. `RequestComment` follows the
comment rules: it is skipped while the player talks, another line plays or a fight goes on.

### Busy mouth and overrides

```papyrus
Function SetMouthBusy(Actor npc, Bool busy) Global Native
Bool Function IsMouthBusy(Actor npc) Global Native
Bool Function BeginOverride(Actor npc, String key, String value, String scopeId) Global Native
Bool Function EndOverride(String scopeId) Global Native
```

- `SetMouthBusy` also tells the server, so it does not pick a busy NPC to answer
  ([wire](#wire-messages-step-3)).
- Override keys: `mute`, `busy`, `listen_distance`, `comment_cooldown`
  ([server-api.md](server-api.md#overrides)). `scopeId` is 1–64 characters you choose. Overrides
  end on `EndOverride`, a game load or a cell change.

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
| 3 | user_disabled | The player turned it off on the Extensions page. |
| 4 | incompatible | Needs a newer server, a missing or conflicting extension, a bad manifest, or the server cannot sync. |
| 5 | failed | Files, upload, install or migration failed, or auto-disabled after errors. |
| 6 | missing_plugin | A plugin in `requires.plugins` or `requires.skse` is not loaded. |

- `IsExtensionEnabled`: `True` when the status is 2 and the version is at least `minVersion`. `""`
  means any version.
- `GetExtensionSetting`: the setting as text (`"true"`, `"false"`, numbers as JSON, strings as is),
  or `""`. Values come from the last sync and from status pushes.

### Live actor state

```papyrus
Bool Function SetActorState(Actor npc, String key, String text, Int ttlSeconds) Global Native
Bool Function ClearActorState(Actor npc, String key) Global Native
```

Puts a short fact about an NPC into nearby NPCs' prompts, the same place as
`withNearbyActorCustomState`. `key` is `<id>.<name>` of your extension. `text` is 1–160 characters.
`ttlSeconds` 1–3,600.

### Actions run in game

```papyrus
Bool Function CompleteRequest(String requestId, String status, String detail) Global Native
```

When an extension action has `game.script` in its manifest ([manifest.md](manifest.md#actions)),
`chim.dll` calls a global function on that script:

```papyrus
Function OnChimAction(String requestId, String action, Actor actor, ObjectReference target, Float value, String argsJson) Global
```

- `action` is the wire name, for example `GrantBlessing`. `argsJson` holds the `ActionOutcome`
  data from the server handler.
- Answer with `CompleteRequest(requestId, status, detail)`: `status` is `succeeded`, `failed`,
  `skipped` or `unknown`; `detail` up to 200 bytes. Exactly one call returns `True`.
- No answer within 15 seconds of real time gives `expired`.
- The result goes to the server's `extension.action.completed` hook.

The dynamic action functions of `CHIMInteractExtensions` are also on `CHIM_API` with the same
names and rules: `RegisterAction`, `RegisterDialogueAction`, `UnregisterAction`,
`IsActionPending`, `CompleteAction`.

### Logging

```papyrus
Function Log(String id, String text) Global Native
```

Later (not in version 1). Writes to the extension's server log tab.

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
| `CHIM_ExtensionRemoved` | First load after the server disabled an extension because its mod was removed | `strArg` = extension id. **Planned**: not sent yet; the sync answer does not list removed ids. |

`CHIM_ExtensionRemoved` lets a plugin's leftover scripts clean up, for example remove its spells,
before the user deletes the plugin's ESP.

Later (not in version 1): `CHIM_LineSpoken` with the line text, `CHIM_MenuOpened`,
`CHIM_MenuClosed` and `IsInputCaptured()`.

## C++ API (planned, step 4)

For SKSE plugins. It replaces private HTTP clients. Header: [CHIM_API.h](CHIM_API.h).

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
| `setMouthBusy(actor, busy)` | `SetMouthBusy` |
| `setActorState(actor, key, text, ttlSeconds)` | `SetActorState`; `text` null or `""` clears |
| `extensionStatus(id)` | `GetExtensionStatus` |
| `extensionSetting(id, key, buffer, bufferSize)` | `GetExtensionSetting`; returns the full length, writes a NUL-terminated copy |
| `addPushListener(extensionId, callback, context)` | Receives `CHIM_Ext_*` pushes and action calls for that extension. Returns a handle, or 0. |
| `removePushListener(handle)` | Unknown handles are ignored. |

Thread rules:

- Every function may be called from any thread. Arguments are copied and queued on bounded queues.
  A full queue returns `false`.
- `RE::Actor*` arguments are read later on the game thread. An actor gone by then is skipped.
- Push callbacks run on the game thread. Keep them short. Strings are valid only during the call.
- `ChimApiV1` only gains fields at the end. Check `size` before reading a newer field.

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

What `chim.dll` sends and accepts for `CHIM_API`. The spec left these shapes open; they are the game
side of build step 3 and chevo's side must match them. Actors are `{"rid": "<8 hex>"}` in calls, `rid`
strings in posts.

### Game to server

All are `POST` on the ordered queue. `actor-flags` and `actor-state` are tied to the load: a load withdraws
one not yet sent. `action-result` is always sent.

| Path | Body | Sent when |
|---|---|---|
| `/api/v1/extensions/actor-flags` | `{"type": "extensions.actor_flags", "playthrough_id", "session_id", "rid", "busy": bool, "mute": bool, "listen_distance": int or null, "comment_cooldown": int or null}` | After each `SetMouthBusy` and each override change of that NPC. The whole state each time. Not sent for an NPC that never had a flag in this load. The server drops flags of an older `session_id`. |
| `/api/v1/extensions/actor-state` | `{"type": "extensions.actor_state", "playthrough_id", "session_id", "rid", "key", "text", "ttl_seconds"}` | `SetActorState`; `ClearActorState` sends `text` `""` and `ttl_seconds` 0. |
| `/api/v1/extensions/action-result` | `{"type": "extensions.action_result", "request_id", "extension", "action", "status", "detail"}` | `CompleteRequest`, or `status` `expired` after 15 seconds or on a load (`detail` `"load"`). Exactly once per request. |

### Server to game

RPC calls (`rpc.request`) on the game socket. Each runs on the game thread and is refused while no game
is loaded. Every `params` has `extension`, the caller's id.

| Method | `params` | `result` |
|---|---|---|
| `ext.notify` | `text` (1–160 characters), `chat` (bool, optional) | `{"shown": true}` |
| `ext.comment` | `speaker`, `event_type` (`ext.<extension>.<name>`), `details` (object up to 2 KiB) | `{"queued": bool}` |
| `ext.mod_event` | `name` (`[A-Za-z0-9_]{1,64}`), `json` (object up to 4 KiB), `num` | `{"sent": true}`; sends `CHIM_Ext_<snake>_<name>` |
| `ext.override` | `op` `begin` with `actor`, `key`, `value`, `scope_id`; or `op` `end` with `scope_id` | `{"applied": bool}` or `{"ended": bool}` |
| `ext.action` | `request_id` (`[A-Za-z0-9._:-]{1,64}`), `action`, `script` (manifest `game.script`), `actor`, `target` (or null), `value`, `arguments` (object) | `{"dispatched": true}` once `OnChimAction` was called |

Error codes: `bad_params`, `actor_not_found`, `target_not_found`, `not_ready`, `duplicate_request`,
`busy`, `script_unavailable`. `ext.turn` is not handled yet (`unknown_method`): chim.dll assumes a
server-started turn reaches the game as an ordinary dialogue reply.

Status pushes (`notification` with `data.type` `extensions.status`, [sync.md](sync.md#6-report-game))
may also carry `"settings": {"<id>": {...}}`, the same shape as the sync answer. `chim.dll` replaces
those extensions' settings, merges the status, shows a HUD line for each extension that turned
`failed` and sends `CHIM_ExtensionsReady`.

### NPC control

`ReleaseActor` goes through one owner in `chim.dll` (`NpcControl`). It ends the NPC's companion order
(on the next player update, without a notice), its Background Life slot and its schedule task, in that
order. While released, companion orders, `bgl.drive` and `schedule.task.apply` refuse the NPC with
`extension_released`. `ResumeActor` lifts the refusal; nothing is re-applied, so each system takes the
NPC again through its normal path.
