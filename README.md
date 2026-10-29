# CHIM 4 (SKSE plugin)

`chim.dll` is a 64-bit SKSE plugin for Skyrim built on CommonLibSSE-NG. It
receives server notifications, fetches stored requests and supports guarded
NPC chat with optional voiced replies. Prisma chat and a compact Master Menu
reuse the CHIM 3.0 presentation with fresh 4.0 bindings. The core plugin needs no ESP.
The optional [SkyUI MCM](docs/skyui-mcm.md) adds four startup key bindings and two
appearance settings through `CHIM.esp`, SkyUI and MCM Helper.

See [S28: Prisma chat and Master Menu](docs/s28-prisma-shell.md) for the current
scope, controls, verification and remaining in-game checks. Older milestone
sections below describe the transport and request foundation.

[S83: optional push to talk](docs/s83-push-to-talk.md) adds a default-unbound
Voice key through the existing Prisma target. It has offline synthetic validation
only; microphone, device, game and real-recognition qualification remain open.

The repository also builds `chim_probe`, a small standalone program that runs
the same connection code outside Skyrim.

## Dependencies

Fetched by CMake at configure time into the build directory, pinned to
immutable commits:

| Dependency | Source | Pin |
| --- | --- | --- |
| cpp-httplib (v0.61.0, MIT) | https://github.com/yhirose/cpp-httplib | `e4b38653876821e2c7687decc1f27b1f2a4563e2` |
| CommonLibSSE-NG (MIT, plugin only) | https://github.com/CharmedBaryon/CommonLibSSE-NG | `b93280e832f263dbef44e44cbe2936622a02f91a` |
| nlohmann/json (v3.12.0, MIT, header-only) | https://github.com/nlohmann/json | `55f93686c01528224f448c19128836e7df245f72` |

CommonLibSSE-NG needs `spdlog` and `rapidcsv`, installed through the vcpkg
manifest (`vcpkg.json`, baseline `fc3f61366102c1f0d4547c06d03c523bb18c13a7`).
`chim_probe` needs only cpp-httplib, nlohmann/json and a C++17 compiler.
For offline builds point FetchContent at local copies, e.g.
`-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=<dir>` (likewise `..._HTTPLIB`, `..._COMMONLIBSSE`).

Tools: Visual Studio 2022 with the C++ desktop workload (MSVC x64, its bundled
CMake 3.24+ and vcpkg), and Git for FetchContent.

## Build

Use a build directory outside the repository. From a
"x64 Native Tools Command Prompt for VS 2022" in the repository root:

```bat
set VCPKG_ROOT=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\vcpkg
cmake -S . -B D:\build\chim4 -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" ^
  -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
cmake --build D:\build\chim4 --config Release
```

Outputs: `D:\build\chim4\Release\chim.dll` and `D:\build\chim4\Release\chim_probe.exe`.
The static-md triplet links spdlog into `chim.dll`, so no extra DLLs ship.

Standalone CLI only (no vcpkg or CommonLibSSE-NG, any platform):

```sh
cmake -S . -B ../build-chim-probe -DCHIM_BUILD_PLUGIN=OFF
cmake --build ../build-chim-probe --config Release
```

## Staging packages

For a source-bound DLL plus canonical Data staging tree, use the Python/Git/CMake
[package workflow](docs/s100-source-package.md). It records hashes/toolchain provenance,
supports a write-free dry-run, excludes private/runtime files, and refuses existing outputs.
This stages files only; installation and native authoring remain separate gates.

## Install layout (Skyrim / MO2 mod)

```
Data/
  SKSE/
    Plugins/
      chim.dll
      chim.ini
```

Requires SKSE64 and the Address Library expected by CommonLibSSE-NG. The core layout
above needs no ESP. The optional MCM package also ships `CHIM.esp`,
`Scripts/CHIM_MCMConfig.pex` and `MCM/Config/CHIM/`; enable `CHIM.esp` in the mod manager.
Windows 10 or later is required. Native speech uses the system XAudio2 2.9
runtime directly; no AudioUtil or separate audio DLL is shipped.

## Configuration

`Data/SKSE/Plugins/chim.ini`:

```ini
[Connection]
Url=http://172.16.1.111/ChimServer/
```

`Url` is the single server address. Every endpoint uses its host, port and path
prefix, exactly as written (prefix case is kept):

| Endpoint | From `http://172.16.1.111/ChimServer/` |
| --- | --- |
| WebSocket | `ws://172.16.1.111/ChimServer/ws` |
| API | `http://172.16.1.111/ChimServer/api/v1/...` |
| Browser editor | `http://172.16.1.111/ChimServer/editor/` |

Without `Url` the default is `http://127.0.0.1/`. Host names, IPv4, bracketed
IPv6 (`http://[fd00::20]:8080`), a port and a trailing slash are accepted.
IPv6 must be written in its RFC 5952 form (`[::1]`, `[fd00::20]`), the form
browsers and the server send in `Host`; `[0:0:0:0:0:0:0:1]`, `[fd00::0020]`,
an embedded IPv4 tail and any IPv4-mapped address in `::ffff:0:0/96` (such as
`[::ffff:7f00:1]`) are refused with `reason=invalid_host`. Each prefix
segment is letters, digits, `_` and `-` only, the same grammar as the server's
public base address and the gateway's `CHIM4_PREFIX`.
A prefix other than the root needs a ChimServer that serves `/api/v1`, `/ws`
and `/editor/` below it. That is the paired server change (P1b); this client
change (P1a) and P1b are published together, not the client first.

A blank or invalid `Url` turns off WebSocket, API and Browser together and
logs `config_ignored key=connection.url reason=<code> connection=disabled`. It
never falls back to `127.0.0.1` or another host. The shared parser
(`src/core/ServerUrl.cpp`) refuses credentials, query, fragment, `%` escapes,
backslashes, spaces/control characters, `.`/`..`/empty path segments, `.` or
`~` inside a segment, non-canonical, IPv4-tailed or IPv4-mapped IPv6, bad ports, unbracketed IPv6, shortened or octal/hex IPv4, other schemes and a path
ending in `/ws`. This build has no TLS, so `https://` and `wss://` are refused
(`reason=secure_transport_not_built`) and never downgraded to plain HTTP.

Older settings:

- `Url=ws://host[/prefix]/ws` is read as the base `http://host[/prefix]`
  (`connection_config ... mode=legacy_websocket migrate=set_url_to_http_base`).
  Any other `ws://` path, including the old direct-backend
  `ws://127.0.0.1:8080/`, is refused with
  `reason=websocket_path_not_recognized migrate=set_url_to_http_base`.
- `ApiUrl` and `EditorUrl` are no longer needed. If set, they must name the same
  base (`EditorUrl` may end in `/characters` or `/editor`); a match is logged as
  `reason=same_as_url`, and anything else, such as a different port, turns the
  connection off with `reason=conflicts_with_url`. A blank one counts as unset.

`chim.log` never contains these addresses; `connection_config` records only
the scheme, host kind, whether a port and prefix were given, and the mode. URLs
in server messages are never used.

## Logs

The plugin writes `chim.log` in the normal SKSE log directory
(`Documents/My Games/Skyrim Special Edition/SKSE/`, or the GOG/VR variant).
Each line is `<UTC ISO 8601 with milliseconds> event=<name> <fields>` and is
flushed immediately. Events:

- `plugin_loaded`, `config_loaded` / `config_default`, `connection_config`,
  `config_ignored key=connection.*`, `ws_worker_started`
- `ws_connecting`, `ws_connected`, `ws_connect_failed`, `ws_disconnected`,
  `ws_retry_wait` (1 s doubling to 10 s)
- `dll_received` for every text frame: `probe_id=` and `client_id=` when found,
  `bytes=`, then `frame=` with the raw frame (control bytes shown as `\xNN`)
- `ws_binary_ignored` for binary frames
- S5a: `requests_enabled` / `requests_disabled reason=` (`connection_url_refused`
  when `Url` was refused),
  `game_load_started`, `game_loaded`, `game_new` (with `load_generation=`),
  `request_ready`, `request_duplicate_ignored`, `request_fetch_failed`,
  `request_rejected reason=`, `request_handler_error`, `result_received`,
  `query_capture_started`, `query_dropped`, `query_result_posted`,
  `query_result_refused`, `query_result_post_failed`, `query_result_ack_mismatch`,
  `query_result_unacknowledged` (all with `request_id=`; post events carry `attempt=`)

Frames over 64 KiB, or text that is not valid UTF-8, close the connection
(logged as `ws_disconnected`) and the client reconnects.

## Notification probe

With the server running, connect a client, then post a notification:

```sh
curl -s http://127.0.0.1:8079/clients
curl -s -X POST http://127.0.0.1:8079/notify -H "Content-Type: application/json" \
  -d '{"client_id":"<ID>","message":{"event":"chim4.notification_probe","probe_id":"probe-0001","text":"Hello from DwemerDistro"}}'
```

Omit `client_id` to broadcast. The server answers `202` with `"queued":N`;
queued is not delivered. Delivery is proven only by a matching log line:

```
... event=dll_received probe_id=probe-0001 bytes=... frame={"type":"notification","data":{...,"probe_id":"probe-0001",...}}
```

The welcome frame is logged the same way and carries the `client_id` to target.

### Timing

Log timestamps are UTC with millisecond precision, taken from the host clock of
the process that writes them. The Windows game/probe and a WSL server can run
on clocks that differ, so subtracting a server-side timestamp from a
`dll_received` timestamp is only a one-way latency after the clock offset
between the two hosts has been checked. Timing measured on one clock, from the
POST being sent to the matching receipt line, is an upper bound on delivery
latency. The idle read poll (250 ms) does not delay receipt; a frame is read as
soon as it arrives.

### Standalone proof vs Skyrim proof

`chim_probe` exercises the exact transport code without Skyrim:

```sh
chim_probe ws://127.0.0.1:8080/ probe.log 60
chim_probe ws://127.0.0.1:18079/ws probe.log 0                       # S5a: API derived as http://127.0.0.1:18079
chim_probe ws://127.0.0.1:8080/ probe.log 0 http://127.0.0.1:18081    # direct backend, explicit API base
```

It runs for the given seconds (1–86400; 0 or omitted = until Ctrl+C), logs
receipts as `cli_received`, and records `cli_stopped stop_ms=` for the bounded
stop. It uses the same request handling as the DLL, but answers every
`game.player_location` query with the failure `NOT_IN_GAME` ("chim_probe is
not Skyrim; no location was captured"); it never reports coordinates. A
`cli_received` line proves server-to-C++ delivery only. Skyrim delivery is
proven only by a `dll_received` line in the game's `chim.log`.

## Stored requests (S5a)

Exact contract: [`docs/s5a-protocol.md`](docs/s5a-protocol.md) (identical copy
in ChimServer). Server setup and the CLI that creates requests are in the
ChimServer README.

1. A `request.ready` notification carries only `request_id`. The network
   worker fetches `GET {ApiBase}/api/v1/requests/{request_id}` (2 s connect,
   2 s per read/write, 3 s total, 16 KiB body, no redirects) and checks
   `schema`, `request_id`, `kind`, `status` and `client_id` with a real JSON
   parser before acting.
2. `diagnostic.result`: logs `result_received request_id=... payload=...`.
   The payload is inert text, never a command.
3. `game.player_location`: only if the row's `client_id` is this connection's
   welcome ID, its status is `pending` and at least 500 ms remain. The worker
   schedules one read-only task through the SKSE task interface and waits at
   most 2 s (less if the deadline is nearer). The task checks the load
   generation, loaded state, Main Menu / Loading Menu, player and cell before
   reading anything, then copies cell, worldspace and location form IDs and
   names plus x/y/z into plain values. The worker then posts
   `POST {ApiBase}/api/v1/game/requests/{request_id}/result`.
4. Failures are reported, never disguised as coordinates: `GAME_NOT_READY`
   (main menu, loading, no cell, or no game loaded when the notification
   arrived), `LOAD_CHANGED` (a load began after the notification arrived,
   including during the fetch, or before the task ran), `CAPTURE_TIMEOUT` (game thread did not run it within the
   wait), `CAPTURE_BUSY` (an earlier task is still queued; at most one is
   queued), `INTERNAL_ERROR`.
5. A query ID is remembered (last 64 IDs, oldest evicted first, process
   lifetime) before capture, so a repeated `request.ready` is logged as
   `request_duplicate_ignored` and does not capture again while the ID is
   retained. The one captured body is posted at most 3 times (same bytes,
   never re-captured) when the acknowledgement is lost or the app answers
   502/503/504, all within the local deadline; `query_result_posted` is
   logged only for a 200 whose `request` echoes this ID, client, status and
   result/error. Queries are never replayed after reconnect or
   restart: the new connection has a new `client_id`, so old rows fail the
   target check and expire.

All HTTP and the capture wait run on the single network worker, so WebSocket
receipt pauses while a request is handled: worst case about 3 s (fetch) + 2 s
(capture) + 3 x 3 s (posts) + 0.5 s (backoff), and never past the query's
local deadline once captured. A closed socket is only noticed after that
returns; it does not cancel a request in progress. The game thread only runs the short read-only task and
never waits for the worker, HTTP, sockets or the database.

### Game test (needs a user to launch Skyrim)

1. Deploy `chim.dll` and a `chim.ini` with `Url=ws://127.0.0.1:18079/ws`; the
   API base is then `http://127.0.0.1:18079`. Check `requests_enabled` in
   `chim.log`.
2. At the main menu, take the welcome `client_id` from `chim.log` and run
   `php bin/chim-request.php location menu-0001 <client_id>` in ChimServer.
   Expect `query_result_posted ... status=failed error_code=GAME_NOT_READY`
   and `show menu-0001` reporting `failed`.
3. Load a save, wait in the world, then `location world-0001 <client_id>`:
   expect `status=completed` and real cell/worldspace/position in
   `show world-0001`. Compare with the in-game location.
4. Stale protection: `renotify` of a query is refused by the server. Restart
   the relay so the DLL reconnects with a new `client_id`, then create a query
   for the previous `client_id`: the relay answers 404 `unknown_target`, the
   row stays pending, `show` reads `expired` after its TTL, and `chim.log`
   shows no capture for it. A row fetched by a connection it is not bound to
   is logged `request_rejected reason=wrong_target`. A load started while a
   capture is queued reports `LOAD_CHANGED` or `CAPTURE_TIMEOUT`.

`chim_probe` results are not game evidence.

## Basic Prisma chat (S6)

With PrismaUI installed, look at a loaded, living NPC nearby and press F8
(DirectInput 66; `[Chat] ToggleKey` in `chim.ini` changes it). A compact
panel (`Data/PrismaUI/views/CHIM4/chat.html`, maintained separately) opens
for exactly that NPC: there is no nearest-NPC fallback and no way to enter a
reference. Type one line (at most 500 characters, no control characters),
press Enter to send, Cancel to stop a pending reply, Escape or Close to leave.
A different NPC needs closing and reopening. Without PrismaUI the key only
shows a short notice and `chat_disabled reason=prisma_missing` is logged.

- The DLL acquires the PrismaUI V1 API at DataLoaded, creates one hidden view,
  and shows/focuses it (`Focus(view, false, false)`, mouse usable) only after
  DOM-ready and only if no other view holds focus. It never opens over the
  main/loading menu, console, dialogue, inventory, container, barter, magic,
  map, journal or other blocking menus, and closes when one opens.
- The page talks to the DLL only through `window.chim4ChatCommand(json)`
  (`action` send/cancel/close, `session`, `text` for send) and receives
  complete snapshots through `window.chim4ChatRender(json)` (`session`,
  monotonic `revision`, `visible`, `target`, `status`, `message`, the last 50
  `messages`, `canSend`, `canCancel`). The page never supplies targets, rids
  or fences; stale-session, malformed or oversized commands are dropped.
- One chat worker posts `POST /api/v1/dialogue/request` with fences from one
  native context snapshot and a `chat_` + random turn ID, polls
  `GET /api/v1/dialogue/turns/{id}` at most twice per second while that turn
  is live, and posts `POST /api/v1/dialogue/cancel` with the original fences
  after a cancel, close, invalidation, timeout or unknown submission outcome.
  One 60 s deadline starts before the first POST; returned `expires_in_ms`
  values only shorten it. Acknowledgements and status bodies count only when
  their schema, turn ID, fences, target, text and turn revision match the
  submission. A transport error or 502/503/504 re-sends the same request ID
  (at most three POSTs), but not after a local cancel. One request at a time;
  a cancelled request is never resubmitted under a new ID.
- A reply is shown only by the existing game-thread presentation path, after
  its fence, target, deadline and claim checks, and only in the panel session
  that owns that exact turn. `chat_` turns never fall back to the console/HUD
  presentation used for diagnostic turns.
- Load, new game, cell change, disconnect/reconnect and blocking menus close
  the panel at once, suppress its pending turn and release the focus.

Logged as `chat_view_created`, `chat_view_ready`, `chat_opened`,
`chat_submitted`, `chat_request_accepted`/`_refused`/`_failed`/`_ack_mismatch`,
`chat_poll_mismatch`, `chat_cancelled`, `chat_cancel_posted` (server confirmed)
or `chat_cancel_unconfirmed`/`_refused`/`_failed`, `chat_closed reason=...` and
`chat_settled outcome=...`. In-game focus, hotkey, menu and rendering behavior
is not yet verified in Skyrim.

## Native voiced replies (S7)

A reply whose turn carries `reply.speech` is shown as text and spoken by the
target NPC: the DLL downloads the WAV from the exact server route, checks its
size, SHA-256 and strict PCM16 mono format, plays it through the engine at the
NPC, and reports `spoken`/`not_spoken` to the server. Details, fences, the
completion rule and engine unknowns: [docs/s7-voice.md](docs/s7-voice.md).

Status: built and checked offline only (external probes against loopback
mocks with a mock engine). Engine playback is not yet proven in Skyrim, and NPC
lip sync is **not** implemented.

## Licensing

`src/PrismaUI_API.h` is the PrismaUI modder API header, copied unmodified from
the PrismaUI SDK as distributed with the CHIM plugin source
(`CHIM/Plugin/PrismaUI_API.h`); its header invites modders to copy it. Only
that API declaration is reused.

This repository does not yet declare a license. Fetched dependencies keep
their own licenses (all MIT at the pinned commits).

Local startup bindings and the read-only Master Menu Controls page: [Controls](docs/native-controls.md).
