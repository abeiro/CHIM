# Game calls from the server (`rpc.request`)

Status: implemented on both sides, 2026-11-03. Not yet tested in game.

The server can call the plugin and wait for the answer. It replaces the old
ScriptProxy, which could only send commands. The server's side is described in
chevo `managers/GameRpc/README.md`.

## Messages

The server sends, on the WebSocket:

```json
{"type": "rpc.request", "id": "rpc-42", "method": "actor.inventory.get", "params": {"plugin": "Skyrim.esm", "refid": "0001A694"}, "timeout_ms": 3000}
```

The plugin answers on the same WebSocket, with the same `id`:

```json
{"type": "rpc.response", "id": "rpc-42", "ok": true, "result": {"actor": {"rid": "0001A694", "name": "Lydia"}, "items": [{"rid": "00012EB7", "plugin": "Skyrim.esm", "name": "Iron Sword", "type": "WEAP", "count": 1, "equipped": true, "value": 25, "weight": 9.0}], "gold": 120, "truncated": false}}
{"type": "rpc.response", "id": "rpc-42", "ok": false, "error": {"code": "actor_not_found", "message": "..."}}
```

Error codes: `unknown_method`, `bad_params`, `actor_not_found`, `not_in_game`
(main menu or loading screen), `busy` (more than 16 game calls waiting),
`internal_error`.

## How the plugin handles a call

1. `ServerSocket` reads the frame and `GameEvents::onServerMessage` hands it to
   `RpcDispatcher` (socket thread).
2. `RpcDispatcher` refuses bad calls at once. A method that reads the game is
   queued with `AddTask` and runs on the main thread; one past its
   `timeout_ms` is skipped, because the server has already given up on it.
3. The answer goes through `ServerSocket::send`, which only queues it. A
   separate sender thread writes it, so the game thread never waits on the
   network.

## Methods

| Method | Runs on | Code |
|---|---|---|
| `ping` | socket thread | `RpcDispatcher` |
| `actor.inventory.get` | game thread | `InventoryRpc` → `ReferenceResolver::findActor` + `ActorInventory` |
| `bgl.position.get` | game thread | `BglPositionRpc` → `ReferenceResolver::findActor` + `ActorPosition` |
| `ai_quest.progress.get` | game thread, bound | `QuestProgressRpc` → `QuestProgress::read` |
| `ai_quest.progress.advance` | game thread, bound | `QuestProgressRpc` → `QuestProgress::advance` |

`ActorInventory` is the generic reader: it knows nothing about calls or
sockets, so a later inventory sync can reuse it. Gold is reported apart, and
non-playable weapons and armor are left out. At most 500 stacks are sent;
`truncated` says when more were left out.

`DialogueRequests::sendTo` also reads the listener's inventory once for every
typed and push-to-talk player line, on the game thread, and sends a reduced
copy as `dialogue.request` `listener_inventory` (no call is involved):
`owner_rid` (the same rid as `routing.listener_rid`), at most 64 items of
`{name, count, equipped}`, `gold` and `truncated`, in at most 16384 bytes of
compact JSON. Names have invalid UTF-8 replaced by U+FFFD and control
characters removed, are trimmed and cut to 160 bytes, and become
`Unnamed item` when empty. Items are sorted equipped first, then by name and
FormID. When the reader stopped at 500 stacks, `gold` is `null` (unknown)
and `truncated` is true; `truncated` is also true when items were left out
to stay within the limits. Reading the inventory is not bounded in frame
time: `GetInventory` builds the whole engine inventory first. The server's
rules are in CHEVO `api/v1/dialogue/PLAN.md`, section 4.

The actor is named by `plugin` + `refid`, the FormID local to the plugin, as
the server stores actors; `TESDataHandler::LookupForm` places it in the
current load order. A runtime `FF` reference is named by `rid` instead.

## AI quest progress

Status: implemented 2026-11-23, built only. Not yet tested in game.

`ai_quest.progress.get` reads up to 32 CHIM AI quests and
`ai_quest.progress.advance` moves one. The progress is plugin data in the
co-save; Skyrim quests, forms and the journal are never read or written. The
server side is chevo
`managers/QuestEngine/QuestProgressRpc.php`.

Both calls run on the game thread. The dispatcher refuses calls from an
earlier load and drops calls from a replaced connection. It sends a
successful reply only while the load is current.

`get` params are exactly `playthrough_id`, `session_id` (lowercase UUIDs) and
`quests`: an array of 1 to 32 objects of exactly `quest_id` (lowercase UUID)
and `revision` (integer, 1 to 2147483647), each `quest_id` at most once.
`advance` params are exactly `playthrough_id`, `session_id`, `quest_id`,
`revision`, `expected_step` (integer 0 to 31), `action_id` (lowercase UUID)
and `event_id` (positive decimal string with no leading zero, at most
9223372036854775807). Missing or unexpected fields and repeated quest IDs
return `bad_params`.

```json
{"playthrough_id": "…", "session_id": "…", "last_consumed_event_id": "4190", "quests": [{"quest_id": "…", "revision": 3, "current_step": 1, "last_event_id": "4182"}]}
{"playthrough_id": "…", "session_id": "…", "quest_id": "…", "revision": 3, "current_step": 2, "last_event_id": "4190", "action_id": "…", "outcome": "applied"}
```

Every answer repeats the scope. `get` answers every requested quest, in
request order, with its `quest_id`, `revision`, `current_step` (0 to 32; 32
means all 32 steps are done) and `last_event_id` (`"0"` before the first
step). Its `last_consumed_event_id` is the newest event applied to any quest
of the checkpoint (`"0"` when none); an `advance` succeeds only with a newer
event. It is the largest stored `last_event_id`, so the co-save record does
not carry it. All quests and `last_consumed_event_id` come from one view of
the checkpoint, and a quest that never advanced is reported, not created.
`advance` gives the quest's `current_step` and `last_event_id`, repeats
`action_id` and gives `outcome`:

- `applied`: the quest was at `expected_step` and below the 32-step wire
  limit. The event was newer than every event already applied to any quest
  of the save. The plugin moved one step and recorded the action and event.
- `already_applied`: the call repeats the last applied action with the same
  `expected_step` and `event_id`. Nothing changes.
- `refused`: anything else, including the same `action_id` with another
  payload, a wrong step or an old or repeated event. Nothing changes.

Errors: `bad_params`, `not_in_game`, `session_mismatch` (the call or the
checkpoint names another load), `revision_mismatch` (this playthrough holds
progress for another revision of a named quest; one such quest fails the
whole `get`), `capacity_full` (512 quests are stored; a new quest is
refused, none is dropped) and
`progress_unavailable` (no co-save interface, or the loaded record was
invalid). The checks run before anything changes.

The co-save record `QPRG` version 1 is: state (`u32`, 1 valid, 2 invalid),
quest count (`u32`, at most 512), then per quest in ID order the quest ID (36
bytes), revision (`u32`), current step (`u32`, 1 to 32), last action ID (36
bytes) and last event ID (`u64`). Nothing is written while no quest has
advanced. A record of another version, wrong length, bad field, repeated
quest or a second record makes the checkpoint invalid: every call is then
`progress_unavailable`, and a save keeps it invalid. A new game or another
load starts from the record of that save; a record still being read when its
load ends is dropped and never reaches the next load. Loading a save restores
each quest to the step it had when the save was made.
