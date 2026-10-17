# CHIM 4 (SKSE plugin)

`chim.dll` is a 64-bit SKSE plugin for Skyrim built on CommonLibSSE-NG. This
first stage only receives server notifications over a WebSocket and writes
them to a log. It has no UI, Papyrus, MCM, game hooks, actions, dialogue,
database or save handling, and it needs no ESP.

The repository also builds `chim_probe`, a small standalone program that runs
the same connection code outside Skyrim.

## Dependencies

Fetched by CMake at configure time into the build directory, pinned to
immutable commits:

| Dependency | Source | Pin |
| --- | --- | --- |
| cpp-httplib (v0.61.0, MIT) | https://github.com/yhirose/cpp-httplib | `e4b38653876821e2c7687decc1f27b1f2a4563e2` |
| CommonLibSSE-NG (MIT, plugin only) | https://github.com/CharmedBaryon/CommonLibSSE-NG | `b93280e832f263dbef44e44cbe2936622a02f91a` |

CommonLibSSE-NG needs `spdlog` and `rapidcsv`, installed through the vcpkg
manifest (`vcpkg.json`, baseline `fc3f61366102c1f0d4547c06d03c523bb18c13a7`).
`chim_probe` needs only cpp-httplib and a C++17 compiler.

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

## Install layout (Skyrim / MO2 mod)

```
Data/
  SKSE/
    Plugins/
      chim.dll
      chim.ini
```

Requires SKSE64. This stage reads no game addresses; the plugin declaration
uses CommonLibSSE-NG's default address-library compatibility mode. No ESP is
needed or shipped.

## Configuration

`Data/SKSE/Plugins/chim.ini`:

```ini
[Connection]
Url=ws://127.0.0.1/ws
```

The default `ws://127.0.0.1/ws` goes through the local Apache `/ws` proxy to
the server's WebSocket on loopback port 8080. A missing file or key falls back
to that default. Only `ws://` is compiled in; `wss://` URLs are rejected and
logged as `ws_config_invalid`.

## Logs

The plugin writes `chim.log` in the normal SKSE log directory
(`Documents/My Games/Skyrim Special Edition/SKSE/`, or the GOG/VR variant).
Each line is `<UTC ISO 8601 with milliseconds> event=<name> <fields>` and is
flushed immediately. Events:

- `plugin_loaded`, `config_loaded` / `config_default`, `ws_worker_started`
- `ws_connecting`, `ws_connected`, `ws_connect_failed`, `ws_disconnected`,
  `ws_retry_wait` (1 s doubling to 10 s)
- `dll_received` for every text frame: `probe_id=` and `client_id=` when found,
  `bytes=`, then `frame=` with the raw frame (control bytes shown as `\xNN`)
- `ws_binary_ignored` for binary frames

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
```

It runs for the given seconds (1–86400) or until Ctrl+C, logs receipts as
`cli_received`, and records `cli_stopped stop_ms=` for the bounded stop. A
`cli_received` line proves server-to-C++ delivery only. Skyrim delivery is
proven only by a `dll_received` line in the game's `chim.log`.

## Licensing

This repository does not yet declare a license. Fetched dependencies keep
their own licenses (both MIT at the pinned commits).
