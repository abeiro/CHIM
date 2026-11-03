# S5a protocol: stored-result notification/fetch and one read-only player-location query

This file is kept identical in ChimServer and CHIM_4. It is the exact contract for this local,
same-machine development milestone. There is no authentication or TLS.

## Identifiers

| Name | Format | Meaning |
|---|---|---|
| `request_id` | 1-64 of `A-Z a-z 0-9 _ -` | One stored operation (one result or one query). Not a speech, chain, actor or character ID. Chosen by the caller. |
| `client_id` | 32 lowercase hex | Runtime WebSocket connection ID from the relay's `welcome` frame. Changes on every reconnect and relay restart. |
| form `id` | 8 uppercase hex digits | Runtime form ID of a cell, worldspace or location, copied from the game. Runtime messaging data only. |
| `load_generation` | unsigned 32-bit | DLL counter, incremented on every game load start and new game. Runtime messaging data only. |

## Kinds (server allowlist)

- `diagnostic.result`: created already `completed` with `result = {"text": <1-1024 UTF-8 chars, no control characters>}`.
  Inert data; the client only logs it. Not bound to a connection on the client side.
- `game.player_location`: created `pending` with `request = {}`, bound to one `client_id` and a server
  deadline (TTL 1-300 s, default 15 s, DB time). Answered once by the DLL.

No other kinds, commands, callback URLs or mutating actions exist.

## Lifecycle

1. `bin/chim-request.php` calls MessageManager, which inserts the row (autocommit) through DBManager.
   - Same `request_id` with identical kind, `client_id` and content: the existing row is returned
     (`created:false`), no second notification. The TTL of a retried creation is not compared.
   - Same `request_id`, different content: refused with `409 request_id_conflict`.
2. Only after the INSERT has committed, MessageManager posts to the loopback relay
   `POST http://127.0.0.1:8079/notify` (bounded to ~3 s):
   `{"client_id":"<client_id>","message":{"event":"request.ready","probe_id":"<request_id>","request_id":"<request_id>"}}`.
   `probe_id` repeats `request_id` because the unchanged relay requires it for its own logs.
   Relay failure is reported (`notification.status:"failed"`, CLI exit 3) and the row stays.
   `queued` is reported only for a complete response (headers, exactly `Content-Length` body
   bytes, EOF, within ~3 s on a monotonic clock) of `202 {"status":"queued","probe_id":"<request_id>","queued":1}`;
   any incomplete or unexpected outcome is `failed` with `reason:"relay_outcome_unknown"` (the
   relay may or may not have queued it). `queued` means the relay buffered a frame, never that
   it was delivered. No database transaction is open while the relay is contacted.
3. The client receives the unchanged relay wrapper
   `{"type":"notification","data":{"event":"request.ready","probe_id":"...","request_id":"..."}}`.
4. The client fetches `GET {ApiBase}/api/v1/requests/{request_id}`. ApiBase comes only from local
   configuration: the `[Connection]` `Url` base (for an older `ws://.../ws` Url, the same host, port and
   prefix). `/api/v1/...` routes are joined once below any prefix.
5. `diagnostic.result`: the client logs `result_received request_id=... kind=diagnostic.result payload=...`.
6. `game.player_location`: the client copies its load context (generation and loaded flag) when
   `request.ready` arrives, before the fetch. If `client_id` equals the current connection's
   welcome ID, `status` is `pending`, `expires_in_ms` is an integer of at most 300000 and at least
   500 ms remain of the local deadline (`expires_in_ms` counted from the fetch start), the DLL
   captures once on the game thread, refusing with `LOAD_CHANGED` if a load began since the
   notification arrived, and posts `POST {ApiBase}/api/v1/game/requests/{request_id}/result`.
7. `GET` afterwards shows the stored terminal response.

`bin/chim-request.php renotify <id> <client_id>` re-sends `request.ready` for a stored
`diagnostic.result` only. Pending queries are never re-notified or replayed; after a reconnect or
restart the caller creates a NEW `request_id` for the new `client_id`.

## GET /api/v1/requests/{request_id}

Read-only: no row is written, consumed or executed. `200`:

```json
{
  "schema": "chim.request/1",
  "request_id": "loc-0001",
  "kind": "game.player_location",
  "client_id": "3f9c0d5e8a1b4c7d9e2f60718293a4b5",
  "status": "pending",
  "created_at": "2026-10-17T22:00:00.000Z",
  "deadline_at": "2026-10-17T22:00:15.000Z",
  "completed_at": null,
  "expires_in_ms": 14873,
  "request": {},
  "result": null,
  "error": null
}
```

`status` is `pending`, `completed`, `failed` or `expired`. `expired` is derived at read time for a
pending row whose deadline (DB time) has passed; the stored status remains `pending`.
`expires_in_ms` is the remaining time for a live pending row and `0` otherwise. Errors: `404 unknown_request`;
`404 not_found` for any path outside the two routes (including IDs outside the pattern or a query
string); `405`; `503 unavailable` (generic; details only in the server log).

## POST /api/v1/game/requests/{request_id}/result

`Content-Type: application/json`, body at most 16384 bytes, JSON depth at most 6, exactly these keys:

```json
{"client_id":"<32 hex>","status":"completed","result":{
  "cell":{"id":"0001A26F","name":"Whiterun","interior":false},
  "worldspace":{"id":"0000003C","name":"Skyrim"},
  "location":{"id":"00018A56","name":"Whiterun"},
  "position":{"x":-12345.5,"y":-6789.25,"z":1024.0},
  "load_generation":2}}
```

```json
{"client_id":"<32 hex>","status":"failed","error":{"code":"GAME_NOT_READY","message":"main menu or loading screen is open"}}
```

- `worldspace` and `location` may be `null`; `name` is `null` or 1-256 characters (empty names are sent as `null`).
- Coordinates are finite numbers with absolute value at most 1e7.
- Error codes: `GAME_NOT_READY`, `LOAD_CHANGED`, `CAPTURE_TIMEOUT`, `CAPTURE_BUSY`, `NOT_IN_GAME`
  (used only by `chim_probe`), `INTERNAL_ERROR`. Message: 1-256 characters.
- Any missing, extra or out-of-range field is refused; only the validated fields are stored.

The server runs one short database-only transaction: it locks the matching `pending` row
(lock wait at most 1 s, below the 3 s statement timeout), then compares the deadline with
`clock_timestamp()` taken after the lock, and sets `completed_at` to that same instant. A lock
wait therefore cannot complete a request after its deadline; a lock timeout returns
`503 unavailable` and changes nothing. A miss is then classified:

| Status | Body `error` | Meaning |
|---|---|---|
| 200 | `accepted:true, duplicate:false` | stored |
| 200 | `accepted:true, duplicate:true` | identical terminal response already stored (compared as jsonb) |
| 400 | `invalid_json`, `invalid_payload`, `invalid_client_id`, `invalid_result`, `invalid_error` | malformed |
| 403 | `wrong_target` | row is bound to another `client_id` |
| 404 | `unknown_request` | no such row |
| 409 | `conflicting_result` | a different terminal response is stored (immutable) |
| 409 | `not_a_query` | kind does not accept game results (`diagnostic.result`) |
| 410 | `expired` | deadline passed while pending |
| 413 / 415 | `payload_too_large` / `unsupported_media_type` | framing |
| 503 | `unavailable` | internal failure (including a lock timeout); nothing stored, retry is safe |

## Client guarantees and limits

- Bounded recent-ID cache (64 IDs, oldest evicted first, process lifetime). A repeated
  `request.ready` for a retained ID is logged as `request_duplicate_ignored`. A query ID is
  remembered before any target check or capture, so this process does not capture it again while
  the ID is retained. The cache is lost when the game or probe restarts.
- Fetch failures are not remembered, so a later notification may retry the fetch.
- The captured result is serialized once. If no valid acknowledgement arrives (transport error,
  including a lost response, or `502`/`503`/`504`), the same bytes are posted again, at most 3
  posts in total and only within the local deadline; it is never captured again. Other statuses
  are final. `query_result_posted` is logged only for a `200` with `accepted:true` whose `request`
  has this `request_id`, `client_id`, `status` and the submitted `result`/`error`.
- All server JSON (WebSocket envelopes, fetched requests, acknowledgements) is parsed with
  nesting depth at most 16; deeper input is refused.
- Fetch, capture and posts run on the single WebSocket worker, so receipt and detection of a
  closed socket wait until they finish (bounded); a disconnect does not cancel a request in
  progress. The `client_id` binding and the deadline still apply.
- Stale execution after reconnect/restart is prevented by the `client_id` binding plus the deadline,
  not by a replay ledger. There is no exactly-once claim beyond the bounded local cache and the
  immutable terminal server row.
- Results are observations for this diagnostic stage, not authoritative or saved world state.

## Guard gate before any mutating feature

Before any action, dialogue, memory or other game- or server-mutating message is added, the
following must be specified and proven: cancellation, save/load and load-generation fencing,
replay/ordering across reconnects, per-kind authorisation, and an explicit execute-once ledger.
None of these exist in S5a.
