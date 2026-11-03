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

`ActorInventory` is the generic reader: it knows nothing about calls or
sockets, so a later inventory sync can reuse it. Gold is reported apart, and
non-playable weapons and armor are left out. At most 500 stacks are sent;
`truncated` says when more were left out.

The actor is named by `plugin` + `refid`, the FormID local to the plugin, as
the server stores actors; `TESDataHandler::LookupForm` places it in the
current load order. A runtime `FF` reference is named by `rid` instead.
