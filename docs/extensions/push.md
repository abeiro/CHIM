# Server-to-game push

Status: frozen. First shipped with chevo `ExtensionApi` 1.5.0 and game API level 1 (build phase 3).

A chevo extension (PHP) or a data rule can reach the game with four calls. An extension can only
push into its own namespace: its own HUD text, its own comment ids, its own declared actions and its
own mod events.

| Call | Data-rule outcome | What happens in game |
|---|---|---|
| `notify` | `then: "notify"` | One HUD notification. |
| `requestComment` | none | Same as `CHIM_API.RequestComment`, started by the server. |
| `runAction` | none | Runs one of the extension's declared actions through its `dispatch` script. |
| `sendModEvent` | `then: "mod_event"` | Sends `CHIM_Ext_<snake>_<name>` to Papyrus and C++ push listeners. |

## chevo PHP: `HostContext::game()` (API 1.5.0)

```php
interface GameService
{
    // Shows one HUD line. False when dropped (no game, rate limit).
    public function notify(string $text): bool;

    // Asks an NPC for one comment. $commentId is "ext.<id>.<name>" of this extension.
    // Throws GameNotConnectedException when no game is connected.
    public function requestComment(string $speakerRid, string $commentId, array $details = []): bool;

    // Starts one of this extension's declared actions. $actionId is "<snake>:<name>".
    // Returns the request id. The outcome arrives later on the extension.action.completed hook.
    // Throws GameNotConnectedException when no game is connected.
    public function runAction(string $actorRid, string $actionId, ?string $targetRid = null,
                              float $value = 0.0, ?string $itemRid = null): string;

    // Sends CHIM_Ext_<snake>_<name>. False when dropped (no game, rate limit).
    public function sendModEvent(string $name, array $json = [], float $num = 0.0): bool;
}
```

- `*Rid` arguments are 8 uppercase hex digits, the same `rid` text the plugin sends today.
- A call outside the extension's namespace throws `InvalidArgumentException` before anything is sent.
- `notify` and `sendModEvent` never throw for a missing game. They log and return `false`.
- Nothing is queued across loads or disconnects. A push sent while no game is connected is lost on
  purpose, so a stale push never reaches a different save.

Other 1.5.0 additions:

- Deferred hook `extension.action.completed` with payload
  `{extension, request_id, action, status, detail}`.
- `ActionContract` accepts `client_rpc` for versioned actions that name a declared action. Such an
  action finishes by calling `runAction`.

## Transport in CHIM 4

chevo's `GameRpcClient` posts to the notify server's `/rpc`. The notify server sends `rpc.request`
over the game socket. `chim.dll`'s `RpcDispatcher` runs the handler and answers `rpc.response`.

- The four method names below are added to the notify server's `RPC_METHODS` allowlist and to
  `RpcDispatcher`.
- All run on the game thread. `timeout_ms` is the dispatcher default (3,000).
- Every call carries `extension`, the calling extension's id. The plugin checks it against its
  status cache: the extension must be enabled (status 2), and every name must belong to it.

Request frame, as today:

```json
{"type": "rpc.request", "id": "rpc-17", "method": "ext.notify", "params": {...}, "timeout_ms": 3000}
```

### `ext.notify`

| Params | Type | Rule |
|---|---|---|
| `extension` | string | Calling id |
| `text` | string | 1–160 characters, plain text |

Result: `{"shown": true}`. Rate limit: at most 4 per 10 seconds per extension. More return
`{"shown": false, "reason": "rate_limited"}`.

### `ext.comment`

| Params | Type | Rule |
|---|---|---|
| `extension` | string | Calling id |
| `speaker_rid` | string | 8 hex digits |
| `comment_id` | string | `ext.<extension>.<name>` |
| `details` | object | At most 2 KiB encoded |

Result: `{"queued": true}` or `{"queued": false, "reason": "<skip reason>"}`. A skip is a result,
not an error. The comment then takes the same path as `CHIM_API.RequestComment`.

### `ext.action`

| Params | Type | Rule |
|---|---|---|
| `extension` | string | Calling id |
| `request_id` | string | Made by chevo, 1–64 characters `^[A-Za-z0-9._:-]+$` |
| `action` | string | `<snake>:<name>` of a declared action of this extension |
| `actor_rid` | string | The acting actor |
| `target_rid` | string or null | |
| `item_rid` | string or null | Base form of the item |
| `value` | number | Inside the action's `value` bounds |

Result: `{"started": true, "request_id": "..."}` once `OnChimAction` is dispatched. The plugin
checks targets, item and value against `actions.json` first.

When the script calls `CompleteRequest`, or after 15 seconds, the plugin posts the outcome:

```http
POST /api/v1/extensions/action-result
Content-Type: application/json

{"type": "extensions.action_result", "extension": "ostim-scenes", "request_id": "ext-8f2c",
 "action": "ostim_scenes:offer_embrace", "status": "succeeded", "detail": "", "gamets": 123456}
```

- `status`: `succeeded`, `failed`, `skipped`, `unknown` or `expired`.
- Answer: `200 {"type": "extensions.action_result.accepted"}`. chevo then fires
  `extension.action.completed`. An unknown `request_id` still gets 200 and is logged.
- The post goes through the plugin's ordered request queue. It is not resent after a load.

### `ext.mod_event`

| Params | Type | Rule |
|---|---|---|
| `extension` | string | Calling id |
| `name` | string | `^[a-z][a-z0-9_]{0,31}$` |
| `json` | object | At most 4 KiB encoded |
| `num` | number | |

Result: `{"sent": true}`. The plugin sends `CHIM_Ext_<snake>_<name>` with `strArg` = `json` and
`numArg` = `num`, then calls each C++ push listener for the extension. Rate limit: at most 8 per
10 seconds per extension; more return `{"sent": false, "reason": "rate_limited"}`.

### Errors

Errors use the dispatcher's `{"ok": false, "error": {"code", "message"}}`:

| Code | When |
|---|---|
| `bad_params` | Missing or malformed parameter |
| `not_enabled` | The extension is not status 2 in the plugin's cache |
| `out_of_scope` | A name that does not belong to `extension` |
| `actor_not_found` | A rid that does not resolve to a loaded actor or form |
| `action_busy` | Another declared action is running |
| `not_ready` | No game loaded |

chevo maps them to `GameCallFailedException`, as for every GameRpc call.

## Transport in CHIM Turbo

Turbo has no PHP, so only the two rule outcomes apply.

| Outcome | Worker → native op | Effect |
|---|---|---|
| `notify` | `ext_notify {extension, text}` | HUD line, same limits |
| `mod_event` | `ext_mod_event {extension, name, json, num}` | Same mod event and C++ listeners |

The op `ext_action` is reserved for the day Turbo rules may start declared actions. It is not part
of data API 1.1.
