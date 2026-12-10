# Game API: `CHIM_API` Papyrus, game API 1

Status: level 0 frozen. Level 1 signatures frozen and shipped with build phase 3. Level 2 planned.

## One script for both hosts

- Script name `CHIM_API`. The reference copy is [CHIM_API.psc](CHIM_API.psc).
- `chim.dll` (SKSE plugin name `CHIM`) and `CHIMTurbo.dll` (SKSE plugin name `CHIMTurbo`) both
  register its natives. Both products ship the identical `.psc` and `.pex`.
- The two DLLs never run together. CHIM Turbo turns itself off when `chim.dll` is loaded. In that
  case it must also skip registering `CHIM_API`.
- Authors compile against `CHIM_API.psc` and **do not ship** `CHIM_API.pex`.
- The script at level N holds exactly the functions of levels 0 to N, in level order. A new level
  only appends functions.

### Checking for a host

```papyrus
If CHIM_API.GetApiVersion() > 0
    ; a CHIM host is loaded
EndIf
```

`GetApiVersion()` returns 0 when no host DLL is loaded. Without `CHIM_API.pex` (neither product
installed) the call logs a Papyrus error and also gives 0. A script that must avoid that log can
first check `SKSE.GetPluginVersion("CHIM") > 0 || SKSE.GetPluginVersion("CHIMTurbo") > 0`.

## Shared value rules

| Value | Rule |
|---|---|
| Event type, comment id | `ext.<id>.<name>`: id as in [manifest.md](manifest.md#id), name `^[a-z][a-z0-9_]{0,31}$`. Hosts lowercase it first. |
| Action id | `<namespace>:<name>`, each part 1–31 characters `^[a-z][a-z0-9_]*$`. `chim` and `turbo` are reserved namespaces. A declared action's namespace is the extension id's snake form. |
| JSON arguments | A JSON object, or `""` for none. Papyrus may change the case of any string it has seen before, so hosts lowercase everything outside string values, then every key, before parsing. String values keep their case. Keys must be snake_case. |
| Actors | A `None` actor is skipped or refused as stated per function. |
| Thread | Every function may be called from any Papyrus thread. Hosts copy the arguments and finish the work on their own queues. |
| While no game is loaded | Functions that act return `False`. Getters still answer. |

## Level 0

### Host

```papyrus
Int Function GetApiVersion() Global Native
Int Function GetApiLevel() Global Native
String Function GetHost() Global Native
```

- `GetApiVersion()`: `1`.
- `GetApiLevel()`: the highest level the host implements fully.
- `GetHost()`: `"chevo"` (CHIM 4) or `"turbo"` (CHIM Turbo).

### `SendContextEvent`

```papyrus
Bool Function SendContextEvent(String eventType, Actor[] actors, String[] roles, String payloadJson) Global Native
```

- `eventType`: `ext.<id>.<name>`, declared in that extension's `data/events.json` (or, on chevo,
  its flat `event_types`). Core types are refused.
- `actors` and `roles`: same length, at most 16. Each role is `^[a-z][a-z_]{0,31}$`.
- `payloadJson`: a JSON object of at most 16 KiB. `text` is required, 1–512 bytes. Other keys must
  be declared fields.
- Witnesses: nearby managed NPCs not listed are added with role `present`, as each host does today.
- Portable rate: at most 8 events in any 10 seconds per game. A host may refuse more.
- Returns `True` when queued. The server or worker may still refuse it later.

### `RequestComment`

```papyrus
Bool Function RequestComment(Actor speaker, String commentId, String detailsJson) Global Native
```

- `commentId`: `ext.<id>.<name>` of an entry in `data/comments.json` (or, on chevo, a comment a
  PHP extension answers).
- `detailsJson`: a JSON object of at most 2 KiB, or `""`.
- The line follows the host's automatic comment rules. It is skipped when the speaker is not a
  managed NPC near the player, is unconscious, asleep or in a scene, or while the player talks, a
  fight or another line is going on. Skips are logged, not errors.
- Returns `True` when the attempt was queued.

### Busy mouth

```papyrus
Function SetMouthBusy(Actor npc, Bool busy) Global Native
Bool Function IsMouthBusy(Actor npc) Global Native
```

While an actor is marked, its next AI line waits before it starts. When the mark stays longer than
the host's wait limit (CHIM 4 `[Audio] MouthBusyWaitSeconds`, default 20), the line is skipped.
Marks are forgotten on game load. The narrator never waits.

### Dynamic actions

Unchanged from `CHIMInteractExtensions` (CHIM 4) and `CHIMTurboAPI` (Turbo). Same registry, same
handler events.

```papyrus
Int Function RegisterAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native
Int Function RegisterDialogueAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native
Bool Function UnregisterAction(Form handler, String actionId) Global Native
Bool Function IsActionPending(Form handler, String requestId, Int step) Global Native
Bool Function CompleteAction(Form handler, String requestId, Int step, String status, String detail) Global Native
```

| Argument | Rule |
|---|---|
| `handler` | A persistent form. `None` or a temporary reference gives -1. |
| `description` | 1–240 bytes. |
| `targetFlags` | Sum of 1 living actor, 2 dead actor, 4 non-actor reference. `RegisterDialogueAction` needs 1. |
| `itemRequirement` | 0 optional, 1 required, 2 forbidden. `RegisterDialogueAction` with 1 gives -5. |
| `minValue`, `maxValue` | Within ±1,000,000. |

Return codes of `RegisterAction` and `RegisterDialogueAction`:

| Code | Meaning |
|---|---|
| 1 | Registered |
| 2 | Updated by the same handler |
| -1 | Bad handler |
| -2 | Bad id |
| -3 | Bad description |
| -4 | Bad target flags |
| -5 | Bad item requirement |
| -6 | Bad bounds |
| -7 | Id owned by another handler, or by a declared action |
| -8 | Registry full (32 actions, 16 per handler) |

Handler events, sent to `handler`:

```papyrus
Event OnCHIMInteractAction(String requestId, Int step, String actionId, ObjectReference target, Form itemBase, Float value)
Event OnCHIMDialogueAction(String requestId, Int step, String actionId, Actor actor, ObjectReference target, Float value)
```

`CompleteAction`: `status` is `succeeded`, `failed`, `skipped` or `unknown` (any other word counts
as `unknown`). `detail` is at most 200 bytes. Exactly one call per request returns `True`. It must
arrive within 15 seconds of unpaused game time. Registrations are dropped on each load.

### Declared actions

```papyrus
Bool Function CompleteRequest(String requestId, String status, String detail) Global Native
```

Completes a declared action ([data-layer.md](data-layer.md#actionsjson-10)) that the host
dispatched to the author's `OnChimAction`. Same status words, detail limit, 15-second deadline and
"exactly one `True`" rule as `CompleteAction`. A stale or unknown `requestId` returns `False`.

### Extension status

```papyrus
Int Function GetExtensionStatus(String id) Global Native
String Function GetExtensionVersion(String id) Global Native
Bool Function IsExtensionEnabled(String id, String minVersion) Global Native
```

| Code | State | Meaning |
|---|---|---|
| 0 | absent | Not installed in this game, or unknown id. |
| 1 | pending | Found in the game, sync not finished. |
| 2 | enabled | Running. |
| 3 | user_disabled | The player turned it off in the server UI or Turbo menu. |
| 4 | incompatible | Needs a newer host, wrong host, missing or conflicting extension, bad manifest, or the server cannot sync. |
| 5 | failed | Bad archive or data, upload, install or migration failed, or auto-disabled after errors. |
| 6 | missing_plugin | A plugin in `requires.plugins` or `requires.skse` is not loaded. |

- `GetExtensionVersion`: the version of the copy the host knows, or `""`.
- `IsExtensionEnabled`: `True` when the status is 2 and the version is at least `minVersion` by
  the rules in [versioning.md](versioning.md#ranges). `""` means any version.
- CHIM 4 answers from the status cache filled by sync ([sync.md](sync.md)). CHIM Turbo answers
  from its catalog.

### Mod events at level 0

Sent through SKSE's mod callback source. Receive them with `RegisterForModEvent` and the standard
signature `Event OnX(String eventName, String strArg, Float numArg, Form sender)`.

| Event | When | `strArg` | `numArg` | `sender` |
|---|---|---|---|---|
| `CHIM_Ready` | Once after each game load or new game, when `CHIM_API` accepts calls | host (`chevo` or `turbo`) | 1 (game API version) | None |
| `CHIM_ExtensionsReady` | After each sync answer (CHIM 4) or catalog load (Turbo), and once after each `CHIM_Ready` when a status is known | `""` | number of enabled extensions | None |

Mod event registrations do not survive a game load. Register again in `OnPlayerLoadGame`.

## Level 1 (shipped with build phase 3)

```papyrus
Bool Function SetActorState(Actor akActor, String key, String valueJson, Int ttlSeconds) Global Native
Bool Function ClearActorState(Actor akActor, String key) Global Native
Bool Function SetActionHarmful(Form handler, String actionId, Bool harmful) Global Native
String Function GetExtensionSetting(String id, String key) Global Native
```

- `SetActorState`: `key` must be declared in the calling extension's `state.json`. The extension is
  the one whose id the key belongs to: write keys as `<id>.<key>`, for example
  `ostim-scenes.in_scene`. `valueJson` is `{"text": "..."}` with 1–160 characters. `ttlSeconds`
  1–3,600, cut to the key's `ttl_max_seconds`. A player key needs the player actor.
- `ClearActorState`: removes the key at once. `True` when it was set.
- `SetActionHarmful`: same as Turbo's today, for dynamic actions.
- `GetExtensionSetting`: the setting's current value as text (`"true"`/`"false"`, numbers in JSON
  form, strings as is). `""` when unknown. CHIM 4 reads the values cached from the sync answer.

Mod events added at level 1:

| Event | When | Arguments |
|---|---|---|
| `CHIM_SpeechStarted` | An NPC line starts playing | One Form argument, the NPC: `Event OnX(Form npc)`. Already sent by CHIM 4 with `ModEvent.PushForm`. Turbo adds it with the same shape. |
| `CHIM_SpeechStopped` | That line stops | Same shape as `CHIM_SpeechStarted`. |
| `CHIM_LineSpoken` | A line finished playing | Standard signature. `sender` = the actor, `strArg` = the line text (at most 512 bytes, cut at a character boundary), `numArg` = 0. |
| `CHIM_ServerConnected` | Server socket (CHIM 4) or worker (Turbo) comes up | Standard signature, no data. |
| `CHIM_ServerLost` | It goes away | Standard signature, no data. |
| `CHIM_Ext_<snake>_<name>` | A push or rule outcome for that extension ([push.md](push.md)) | Standard signature. `strArg` = JSON object (at most 4 KiB), `numArg` = number, `sender` None. |

## Level 2 (planned, build phase 5)

```papyrus
Bool Function BeginOverride(Actor akActor, String key, String value, String scopeId) Global Native
Bool Function EndOverride(String scopeId) Global Native
```

Keys are allowlisted: `mute`, `comment_cooldown`, `listen_distance`. Overrides end on
`EndOverride`, game load or cell change. Details are frozen when level 2 ships.

## Product-only calls

These stay on their product scripts and are not part of the shared API:

- CHIM 4 `CHIM_Functions`: `getChimServerVersion`, `getPluginVersion`, `isServerConnected`,
  `isDependencyLoaded`, the config getters and setters.
- CHIM Turbo `CHIMTurboAPI`: `TellFact`, `RetellTo`, `RegisterForRelationshipChanges`,
  `UnregisterForRelationshipChanges`. They may join `CHIM_API` at a later level when chevo
  implements them.

## Old calls kept as aliases

Each alias does exactly what the new call does. Each logs one warning per load, naming the new call.
None is removed before game API 2 ([versioning.md](versioning.md#deprecation)).

| Product | Old call | New call |
|---|---|---|
| CHIM 4 | `CHIM_Functions.sendContextEvent(eventType, actors, roles, payloadJson)` | `CHIM_API.SendContextEvent` |
| CHIM 4 | `CHIM_Functions.requestExtensionComment(eventType, speaker, detailsJson)` | `CHIM_API.RequestComment(speaker, eventType, detailsJson)` |
| CHIM 4 | `CHIM_Functions.setMouthBusy(npc, busy)` / `isMouthBusy(npc)` | `CHIM_API.SetMouthBusy` / `IsMouthBusy` |
| CHIM 4 | `CHIMInteractExtensions.GetApiVersion()` | `CHIM_API.GetApiVersion` |
| CHIM 4 | `CHIMInteractExtensions.RegisterAction`, `RegisterDialogueAction`, `UnregisterAction`, `IsActionPending`, `CompleteAction` | Same names on `CHIM_API` |
| CHIM Turbo | `CHIMTurboAPI.GetApiVersion()` | `CHIM_API.GetApiVersion` |
| CHIM Turbo | `CHIMTurboAPI.SendContextEvent(...)` | `CHIM_API.SendContextEvent` |
| CHIM Turbo | `CHIMTurboAPI.RequestExtensionComment(akSpeaker, asName)` | `CHIM_API.RequestComment`. The alias keeps its meaning: `asName` names a legacy pack's `extension_comments` entry. |
| CHIM Turbo | `CHIMTurboAPI.RegisterAction`, `RegisterDialogueAction`, `UnregisterAction`, `IsActionPending`, `CompleteAction`, `SetActionHarmful` | Same names on `CHIM_API` |

Old mod events keep being sent: `CHIM_InteractActionsReady` (CHIM 4) and `CHIMTurbo_Ready` (Turbo).
