# Sync and install

Status: built (step 1, chevo and CHIM_4 `unstable`). Sync protocol 1. Copying a folder into chevo's
`extensions/` and running `scan` and `enable` still works for bundled and manual extensions.

`chim.dll` tells chevo which extension folders the game has. chevo asks for the files it lacks,
installs each extension, runs its migrations and enables it. **Sync is always full:** an extension
that came from a mod and is missing from the game is disabled.

## Lifecycle

| Event | What happens |
|---|---|
| Mod added | Folder uploaded, installed, migrated and enabled on the next connect. |
| Mod updated | New files uploaded, forward migrations run, `upgrade($from)` called, re-enabled. In-flight requests finish on the old copy. |
| Mod rolled back to an older version | The newer copy's `.down.sql` files run for the migrations the older copy lacks, then the older copy runs. Missing a `.down.sql`: refused (`cannot_downgrade`). |
| Mod removed | Disabled at the next connect (reason `absent`). Data kept. |
| Mod returns | Re-enabled. No data lost. |
| User disables it on Server Plugins | Stays off. Sync never re-enables it. |
| chevo auto-disables it (5 failures in 10 minutes) | Stays off, even when a new version arrives. The user re-enables it on Server Plugins. |
| User uninstalls it on Server Plugins | Row and store copy removed. With "also delete its data": `uninstall(true)`, every `.down.sql`, and tables with the extension's prefix dropped; without it the data stays. Either way, if the game still has the folder, the next sync installs it again, enabled. |
| chevo redeployed | Untouched: installed copies live outside chevo's code tree. |

## Overview

```text
kDataLoaded        scan Extensions/*/, hash every file, build each file list (background thread)
socket up          GET /api/v1/health shows capabilities.extension_sync
                   POST /api/v1/extensions/sync               list of {id, version, folder_hash}
answer.need        for each needed id, in order:
                     PUT .../upload/<id>/<hash>?path=checksums.sha256    the generated file list; answer: files the server lacks
                     PUT .../upload/<id>/<hash>?path=<file>&offset=<n>   each file, 1 MiB chunks
                     POST .../upload/<id>/<hash>/install                 answer: final status
failed uploads     POST /api/v1/extensions/sync/problem       one per failed upload (API 1.9.2)
done               status cache, HUD lines, CHIM_ExtensionsReady
```

## 1. Scan (game)

At `kDataLoaded`, on a background thread, `chim.dll`:

1. Lists the folders in `Data/SKSE/Plugins/CHIM/Extensions/` ([layout.md](layout.md)), at most
   128, in ASCII order.
2. Reads `extension.json`. It must parse, and `id` must equal the folder name. Otherwise:
   `error` = `bad_manifest` or the folder is ignored (`name_mismatch`).
3. Lists every file in the folder, skipping [ignored files](layout.md#ignored-files), and checks the
   [limits](layout.md#limits). A problem sets `error` to `bad_layout` or `too_large`.
4. Takes each file's hash from a cache keyed by (path, size, last-write time) and hashes only on a
   miss. Cache file: `chim_extension_hashes.json` in the SKSE log folder. A bad cache is rebuilt.
5. Checks `requires.plugins` and `requires.skse`. Misses go in `missing`.
6. Builds the [file list](layout.md#file-list-and-folder-hash) and computes the folder hash: SHA-256
   of the file list bytes.

Authors ship no checksum file. The game hashes whatever is in the folder at load.

The scan runs once per game session.

## 2. When sync runs

- Only when `GET /api/v1/health` shows `server.capabilities.extension_sync: true` on the current
  connection.
- On data loaded and on every socket reconnect, queued right after the plugin manifest request.
- If the scan is still running, sync waits for it.
- Without the capability there is no sync. Every scanned extension gets status 4, reason
  `server_too_old`.
- An answer that arrives after a reconnect is dropped.

## 3. Sync request

```http
POST /api/v1/extensions/sync
Content-Type: application/json
```

```json
{
  "type": "extensions.sync",
  "sync": 1,
  "dll": "4.0.3",
  "profile_name": "Default",
  "extensions": [
    {"id": "shrine-blessings", "version": "1.0.0",
     "folder_hash": "9b1d…64 hex…", "files": 9, "size": 18342,
     "missing": [], "error": null}
  ]
}
```

| Field | Rule |
|---|---|
| `type` | `"extensions.sync"` |
| `sync` | Protocol, `1` |
| `dll` | Plugin version, at most 64 characters |
| `profile_name` | MO2 profile folder name, or `""`. Display only. |
| `extensions` | At most 128 entries, unique `id` |
| `extensions[].version` | From the manifest. `""` when the manifest could not be read. |
| `extensions[].folder_hash` | 64 lowercase hex digits. `""` when `error` is set. |
| `extensions[].files`, `size` | File count and total bytes of the listed files |
| `extensions[].missing` | Plugin and SKSE names from `requires` that are not loaded |
| `extensions[].error` | `null`, or a reason the game found ([reasons](#reasons)) |

Body at most 64 KiB.

## 4. Sync answer

`200 OK`:

```json
{
  "type": "extensions.synced",
  "sync": 1,
  "need": ["shrine-blessings"],
  "status": {
    "shrine-blessings": {"state": "pending", "code": 1, "version": "1.0.0", "source": "mod",
                         "reason": "upload_needed", "message": ""},
    "my-mod": {"state": "enabled", "code": 2, "version": "1.2.0", "source": "mod",
               "reason": null, "message": ""}
  },
  "settings": {"my-mod": {"language": "en"}},
  "extension_api": "1.5.0"
}
```

| Field | Rule |
|---|---|
| `need` | Ids whose folder the server must receive, dependencies first |
| `status` | One entry per requested id, plus every enabled `bundled` or `manual` extension |
| `status.*.state`, `code` | A [state](#states) and its `GetExtensionStatus` code |
| `status.*.source` | `mod`, `bundled`, `manual` or `dev` |
| `status.*.reason` | A [reason](#reasons), or `null` |
| `status.*.message` | Text for the player, at most 200 characters, or `""` |
| `settings` | Current setting values of every enabled extension. `secret` settings (API 1.14) are left out, so the game never sees them. |
| `extension_api` | chevo's `ExtensionApi::VERSION` |
| `removed` | API 1.8: `[{id, version, since}]` for every `mod` extension disabled as `absent`, repeated on every sync. The game sends `CHIM_ExtensionRemoved` once per `(id, since)` ([game-api.md](game-api.md#mod-events-built-step-3)). |

Game API level 2 needs no sync change. Its server halves come with `extension_api`: 1.12 (letters, route calls,
the player's state, combat comments, comment results), 1.13 (full turns, extension Director scenes) and 1.15
(`isEssential` from `npc.add`). An older server never sends the new pushes, answers `comment-result` and `route`
with 404 (logged, and a route call's callback gets 404), and ignores `is_essential`.

Errors: `400` malformed, `413` over 64 KiB, `500` server fault. Body
`{"type": "error", "error": "<code>", "message": "<text>"}`. On an error the game keeps every
extension at status 1, logs `extension_sync_failed`, shows one HUD line and retries on the next
trigger.

### What the server does

One sync at a time, under a database advisory lock:

1. For each listed id, picks the state with the [transitions](#transitions) table.
2. **Full sync:** every `mod` extension not in the list is disabled with reason `absent`. Its data
   stays. `bundled`, `manual` and `dev` extensions are never touched.
3. Puts in `need` every listed id whose `folder_hash` the server does not hold, unless it is blocked
   by `error`, `missing` or a sticky state.
4. Rebuilds the registry and signals the worker supervisor once, if anything changed.

While an upgrade waits in `need`, the old copy stays enabled. Its state reads `pending`.

## 5. Upload

For each id in `need`, in order, one extension at a time, on a background worker (never on the
ordered request queue, so dialogue never waits behind an upload).

### 5.1 File list first

```http
PUT /api/v1/extensions/upload/<id>/<folder_hash>?path=checksums.sha256&offset=0
Content-Type: application/octet-stream
```

The body is the [file list](layout.md#file-list-and-folder-hash) the game generated during the scan.
`checksums.sha256` is only the name it is uploaded under; it is never a file in the mod.

The server checks that the body hashes to `folder_hash` and parses it. It copies every listed file
it already has with the same hash from the active copy of that id. It answers with the files still
needed:

```json
{"type": "extensions.upload", "id": "shrine-blessings", "folder_hash": "…",
 "need_files": ["extension.json", "src/ShrineBlessingsExtension.php"]}
```

### 5.2 Files

```http
PUT /api/v1/extensions/upload/<id>/<folder_hash>?path=<url-encoded path>&offset=<N>
Content-Type: application/octet-stream
Content-Length: <0 to 1048576; 0 only for an empty file>
```

- At most **1 MiB** per request. Larger files go in several requests with a growing `offset`.
- An empty file is one request with an empty body at `offset=0`.
- `offset` must equal the bytes the server already holds for that file. Otherwise `409` with
  `received`; the game resumes from there.
- The server accepts only paths in that file list, up to their size.
- When a file is complete the server checks its hash. A mismatch drops the file and answers `422`;
  the game sends it once more from 0, then stops with `upload_failed`.
- Partial files live in `/var/lib/chevo/extensions/.incoming/<id>-<folder_hash>/`. A partial not
  touched for 24 hours is deleted.

Answer: `200 {"type": "extensions.upload", "path": "…", "received": N, "complete": true|false}`.

### 5.3 Install

```http
POST /api/v1/extensions/upload/<id>/<folder_hash>/install
```

The server checks that every listed file is present, then installs inside this request
([transitions](#transitions)). Answer `200` with the final status:

```json
{"type": "extensions.installed", "id": "shrine-blessings",
 "status": {"state": "enabled", "code": 2, "version": "1.0.0", "source": "mod", "reason": null, "message": ""}}
```

A failed install is still `200`, with a `failed` or `incompatible` status.

### Upload errors

Body `{"type": "error", "error": "<code>", "message": "…", "received": N}`:

| HTTP | `error` | Game does |
|---|---|---|
| 404 | `not_requested` | Stops this extension, `upload_failed`. |
| 409 | `offset_mismatch` | Resumes from `received`. |
| 413 | `too_large` | Stops this extension, `upload_failed`. |
| 422 | `hash_mismatch` | Resends that file once from 0, then stops with `upload_failed`. |
| 5xx or no answer | | Retries after 1, 2 and 4 seconds, then stops with `upload_failed`. |

A disconnect or a new sync cancels the running upload. The next sync's `need` restarts it, and
files already received are not sent again.

### 5.4 Problem report (API 1.9.2)

Problems the game finds while scanning (`error`, `missing`) travel in the sync request, and the
server saves them for Server Plugins. A problem found **after** the sync answer is sent on its own,
so Server Plugins shows it too. Today that is only `upload_failed`.

```http
POST /api/v1/extensions/sync/problem
Content-Type: application/json

{"type": "extensions.problem", "sync": 1, "id": "shrine-blessings", "version": "1.0.0",
 "folder_hash": "<64 hex>", "reason": "upload_failed",
 "message": "The game could not upload this plugin to the server (<detail>). Restart Skyrim to try again."}
```

- `reason` is one of `bad_manifest`, `bad_layout`, `too_large`, `missing_plugin`, `upload_failed`.
  `missing` (a list of names) is optional. The server cuts `message` to 200 characters.
- Answer `200 {"type": "extensions.problem_saved", "id": …, "status": {…}}`, or `400` with
  `{"type": "error", …}`.
- The game sends it after every upload of that sync has finished or stopped, on the sync worker,
  outside the ordered queue. One attempt, no retry; the answer is only logged
  (`extension_problem_saved` or `extension_problem_not_saved`).
- Only when the sync answer's `extension_api` is `1.9.2` or newer. Older servers get nothing
  (`extension_problems_not_sent`).
- A sync that does not list an id forgets its saved problem, and a clean listing or a successful
  install clears it. The game reports the problem again after each sync where it happens.

## 6. Report (game)

When the answer has no `need`, or every upload has finished or stopped:

1. The game fills its status cache from the answer and the install answers.
2. It shows one summary line, for example `CHIM: 3 plugins running, 1 needs attention.` Then one
   plain line per plugin that was installed, updated or has a problem, at most 5, named by the
   manifest `name` (the id when there is none). More than 5 become one line
   `CHIM: <n> more plugin messages - see Settings > Server Plugins`.
3. It logs `extension_sync_done enabled=<n> failed=<n> incompatible=<n> pending=<n> installed=<n>`.
4. It sends `CHIM_ExtensionsReady` (built, step 3).

A failed sync shows only `CHIM: plugin sync failed, it will retry on the next connect.`

### HUD lines

| When | Line |
|---|---|
| Uploaded and installed, first time or same version | `<name> <version> installed` |
| Uploaded and installed, another version was running before | `<name> updated to <version>` |
| `missing_plugin` | `<name> needs <plugin>, <plugin>, <plugin> and <n> more` (the scan's `missing` list) |
| `incompatible`, `server_too_old` or `needs_newer_server_api` | `<name> needs a newer CHIM server - update DwemerDistro` |
| `incompatible`, `cannot_downgrade` | `<name>: newer version already installed - reinstall the newer mod` |
| `incompatible`, `missing_extension` | `<name> needs another CHIM plugin first - see Settings > Server Plugins` |
| `incompatible`, `conflict` | `<name> conflicts with another CHIM plugin - see Settings > Server Plugins` |
| `incompatible`, any other reason | `<name> cannot run on this server - see Settings > Server Plugins` |
| `failed`, `auto_disabled` | `<name> was switched off after repeated errors - see Settings > Server Plugins` |
| `failed`, any other reason | `<name> could not be installed - see Settings > Server Plugins` |

- A plugin that runs as before, waits, or was switched off by the user gets no line.
- Each plugin gets each line once per game session. A reconnect with the same outcome shows
  nothing; a changed outcome shows its new line. The summary repeats only when it changes or a
  plugin line is new.
- Lines that arrive before the first loading screen are kept, at most 14, and shown after it.
- "Updated to" needs the version that ran before. The game keeps the last running version of each
  of its `mod` plugins in `Data/SKSE/Plugins/chim_extensions_installed.json`
  (`{"versions": {"<id>": "<version>"}}`), and drops plugins the game no longer has. Without an
  entry (first launch with this file) an update reads as `installed`.
- Lines are plain ASCII, because the HUD font may not draw dashes or arrows.

Status changes outside a sync (the user disables an extension, chevo auto-disables one) are pushed
on the game socket:

```json
{"type": "notification", "data": {"type": "extensions.status",
  "status": {"shrine-blessings": {"state": "user_disabled", "code": 3, "version": "1.0.0",
                                  "source": "mod", "reason": "user", "message": ""}}}}
```

The game merges them into its cache. It shows a HUD line only for `failed`, with the same text
and once-per-session rule as the [HUD lines](#hud-lines) table.

A push may also carry `"settings": {"<id>": {...}}`, the same shape as the sync answer, without
`secret` settings. chevo sends it when an enabled extension's settings are saved, and when an
extension is enabled, so a change saved while it was disabled reaches the game at once. The game
replaces that extension's settings.

## States

| State | Code | Meaning |
|---|---|---|
| (not known) | 0 | Not in this game and not on the server |
| `disabled` | 0 | Known to the server but not in the latest sync (`absent`) |
| `pending` | 1 | Waiting for upload or install |
| `enabled` | 2 | Running |
| `user_disabled` | 3 | The user turned it off. Sticky. |
| `incompatible` | 4 | Cannot run as it is |
| `failed` | 5 | Tried and failed, or auto-disabled. `auto_disabled` is sticky. |
| `missing_plugin` | 6 | A required game plugin or SKSE plugin is not loaded |

Mapping from chevo's `ExtensionState`:

| chevo state | Wire state |
|---|---|
| `enabled` | `enabled` |
| `disabled` with `user_disabled` | `user_disabled` |
| `disabled` otherwise, `missing` | `disabled` |
| `needs_upgrade` | `pending` |
| `incompatible` | `incompatible`, or `missing_plugin` for that reason |
| `invalid` | `failed`, reason `bad_manifest` |
| `auto_disabled` | `failed`, reason `auto_disabled` |

## Reasons

| Reason | State | Set by | Meaning |
|---|---|---|---|
| `upload_needed` | pending | server | In `need` |
| `absent` | disabled | server | Not in the latest sync |
| `user` | user_disabled | server | The user's choice |
| `missing_plugin` | missing_plugin | game | `missing` not empty |
| `server_too_old` | incompatible | game | No `extension_sync` capability |
| `needs_newer_server_api` | incompatible | server | `api` above `ExtensionApi::VERSION`, or `php` not met |
| `missing_extension` | incompatible | server | A `requires` extension is not enabled at a matching version |
| `conflict` | incompatible | server | A `conflicts` extension is enabled |
| `cannot_downgrade` | incompatible | server | A downgrade needs a `.down.sql` the newer copy lacks |
| `bad_manifest` | failed | both | Manifest refused |
| `name_mismatch` | (ignored) | game | Folder name is not the `id` |
| `bad_layout` | failed | game | Bad path, or paths that differ only in case |
| `too_large` | failed | both | Over a [limit](layout.md#limits) |
| `upload_failed` | failed | game | The upload stopped |
| `install_failed` | failed | server | `install()` or `upgrade()` threw |
| `migration_failed` | failed | server | A migration failed and was rolled back |
| `auto_disabled` | failed | server | 5 failures in 10 minutes |
| `unlinked` | disabled | server | API 1.8.2: `unlink` ended dev mode and no bundled copy took over |

## Transitions

Checked in this order for each listed id. "Install" means: check the manifest, `api` and
`requires`; run migrations, each in a transaction; call `install()` or `upgrade($from)`; switch the
registry to the new copy; enable unless sticky; signal the worker supervisor.

| Situation | Result |
|---|---|
| `error` or `missing` in the request | `failed` / `missing_plugin`. Not in `need`. A running copy keeps running. Saved for Server Plugins (API 1.9.2). |
| Same `folder_hash` as a copy refused before (API 1.9.2) | No upload. The same status as last time, while the server's extension API and the active copy are unchanged. Not for `missing_extension` or `conflict`, which are asked for again every sync. |
| `user_disabled` | Stays `user_disabled`. A new version is still uploaded and installed, and stays off. |
| `auto_disabled` | Stays `failed`, `auto_disabled`. A new version is still uploaded and installed, and stays off. |
| New id | `need`, then install and enable. |
| New `folder_hash`, higher or same version | `need`, then install as an upgrade. |
| New `folder_hash`, lower version | `need`. Then run the active copy's `.down.sql` files for migrations the older copy lacks, newest first, and switch. One missing: the older copy is refused (`incompatible`, `cannot_downgrade`); the newer copy keeps running as it was, and nothing is dropped. |
| Same `folder_hash` as the active copy | No upload. Enable it if it was `absent`. |
| Id not in the request (`source` `mod`) | `disabled`, `absent`. Data kept. |
| Install or migration fails | The failed migration is rolled back. A previous copy stays active if there is one. The new copy is `failed` with `last_error`. |

## Ledger

`core_extensions` stays the only install record. New columns:

| Column | Type | Rule |
|---|---|---|
| `source` | text, not null, default `'manual'` | `mod`, `bundled`, `manual` or `dev` (a folder linked in dev mode, API 1.8.2) |
| `folder_hash` | text, null | Active copy (`mod` only) |
| `store_path` | text, null | Active copy's folder (`mod`), or the linked folder (`dev`) |
| `user_disabled` | boolean, not null, default false | Sticky user choice |
| `state_reason` | text, null | A [reason](#reasons) |
| `last_seen_at` | timestamptz, null | Last sync that listed it |

Existing columns `last_error`, `last_error_at` and `failures_since` keep their meaning.

## Store

- Installed copies live in `/var/lib/chevo/extensions/<id>/<folder_hash>/`, owned by the web
  server user, outside the deployed code tree.
- chevo keeps only the active copy. The previous copy is deleted once the new one is active and no
  worker uses it. There are no rollback copies.
- The registry points each extension at its exact folder. A request that started on the old copy
  finishes on it.
- The registry has a `generation` number. Requests read it once each. The worker supervisor checks
  it between cycles and restarts workers whose extension changed.

## Same id from two sources

| Case | Winner |
|---|---|
| Same id bundled in chevo (`extensions/`) and from a mod | The higher version. On a tie the mod copy. A mod copy disabled as `absent` lets the bundled copy run again. |
| Same id linked in dev mode and from a mod | The linked copy (built, API 1.8.2). Sync reports the linked row's status (source `dev`) and never uploads the mod copy while the link exists. After `unlink`, the extension is disabled with reason `unlinked` and the next sync uploads and enables the game's copy ([author-kit.md](author-kit.md)). |
| Same id in two mods | One merged folder. The game does not detect a mix; MO2's conflict view shows it ([layout.md](layout.md#two-mods-writing-into-one-folder)). |

## Shared and remote servers

Sync is full on every server. The last game to sync decides the enabled set of `mod` extensions.
Everything is plain HTTP on the existing `ApiUrl`.

## Health

`GET /api/v1/health` has (built, step 1):

- `server.capabilities.extension_sync: true`;
- `extensions`: `{"<id>": {"version": "1.0.0", "state": "enabled", "source": "mod"}}` for every
  known extension.
