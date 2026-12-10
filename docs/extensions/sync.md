# Sync on connect (CHIM 4)

Status: frozen, sync protocol 1. CHIM 4 only. CHIM Turbo needs no transfer
([Turbo](#chim-turbo)).

`chim.dll` tells chevo which extensions the game has. chevo asks for the archives it lacks, installs
them and enables exactly that set. **Sync is always full, on every server**: an extension of source
`mod` that is missing from the game's list is disabled. There is no additive or partial mode and no
setting to change this.

## Overview

```text
kDataLoaded ─► scan folder, hash archives (background thread)
socket up + health says extension_sync ─► POST /api/v1/extensions/sync
answer.need = [ids] ─► PUT /api/v1/extensions/package/<id>/<sha256>?offset=N   (1 MiB chunks, one archive at a time)
last chunk ─► server checks hash, installs, enables ─► answer carries the final status
all done ─► status cache, CHIM_ExtensionsReady, one HUD line
```

## 1. Scan (plugin)

At `kDataLoaded`, on a background thread, `chim.dll`:

1. Lists `Data/SKSE/Plugins/CHIM/Extensions/*.chimext` with the rules in
   [package.md](package.md#where-the-file-goes).
2. Reads each archive's `extension.json` from the zip central directory. An archive it cannot read
   still goes in the list, with `"error": "bad_archive"` or `"bad_manifest"`, so the player sees it.
3. Takes the SHA-256 from a hash cache keyed by (full path, size, last-write time). It hashes only
   on a cache miss. The cache file is `chim_extension_hashes.json` in the SKSE log folder
   (`Documents/My Games/Skyrim Special Edition/SKSE/`). A missing or unreadable cache is rebuilt.
4. Checks `requires.plugins` against the loaded plugin list and `requires.skse` with SKSE's plugin
   info. Misses go in `missing`.
5. Skips archives whose `runs_on` lacks `chevo`. They get status 4, reason `wrong_host`, locally.

The scan runs once per game session. A changed archive needs a game restart, as for any mod file.

## 2. When sync is sent

- Health must report `server.capabilities.extension_sync: true` on the current connection.
  Capabilities are JSON booleans, as all chevo capabilities.
- Sync is queued on the ordered request queue right after `POST /api/v1/plugins/manifest`, on the
  same triggers: data loaded, and every socket reconnect. It is not one-shot.
- If the scan is still running, sync waits for it.
- If the capability is missing, there is no sync. Every scanned extension gets status 4, reason
  `server_too_old`, and `CHIM_ExtensionsReady` is still sent.
- A sync from an older connection is dropped when its answer arrives after a reconnect.

## 3. Request

```http
POST /api/v1/extensions/sync
Content-Type: application/json
```

```json
{
  "type": "extensions.sync",
  "sync": 1,
  "profile_key": "3f9a1c0e7b2d4a55",
  "profile_name": "Default",
  "host": "chevo",
  "game_api": "1.0",
  "data_api": "1.0",
  "dll": "4.0.3",
  "extensions": [
    {"id": "ostim-scenes", "version": "1.2.0", "sha256": "9b1d…64 hex…", "size": 18342,
     "missing": [], "error": null}
  ]
}
```

| Field | Type | Rule |
|---|---|---|
| `type` | string | `"extensions.sync"` |
| `sync` | integer | Protocol, `1` |
| `profile_key` | string | First 16 lowercase hex digits of SHA-256 of the MO2 profile folder's full path, lowercased, with `\` separators. `"default"` without MO2. See [profiles](#mo2-profiles). |
| `profile_name` | string | MO2 profile folder name, at most 128 characters, display only. `""` without MO2. |
| `host` | string | `"chevo"` |
| `game_api` | string | `1.<level>` the DLL implements |
| `data_api` | string | `1.<level>` of the data layer the DLL can dispatch (declared actions) |
| `dll` | string | Plugin version, at most 64 characters |
| `extensions` | array | At most 128 entries, unique `id` |
| `extensions[].id` | string | From the manifest (equals the file name) |
| `extensions[].version` | string | From the manifest. `""` when `error` is set. |
| `extensions[].sha256` | string | 64 lowercase hex digits of the whole file |
| `extensions[].size` | integer | File size in bytes, 1 to 67,108,864 |
| `extensions[].missing` | array | Plugin or SKSE names from `requires` that are not loaded. Empty when all are present. |
| `extensions[].error` | string or null | `null`, `"bad_archive"` or `"bad_manifest"` (the plugin could not read it) |

Body at most 64 KiB. Archives skipped for `wrong_host` are not sent.

## 4. Answer

`200 OK`:

```json
{
  "type": "extensions.synced",
  "sync": 1,
  "need": ["ostim-scenes"],
  "status": {
    "ostim-scenes": {"state": "pending", "code": 1, "version": "1.2.0", "source": "mod",
                     "reason": "upload_needed", "message": ""},
    "time-awareness": {"state": "enabled", "code": 2, "version": "1.0.3", "source": "bundled",
                       "reason": null, "message": ""}
  },
  "settings": {"time-awareness": {"include_time": true}},
  "extension_api": "1.5.0",
  "data_api": "1.1"
}
```

| Field | Rule |
|---|---|
| `need` | Ids whose archive the server must receive, in install order (dependencies first). |
| `status` | One entry for every id in the request, plus every enabled `bundled` or `manual` extension. |
| `status.*.state` | A [state](#states). |
| `status.*.code` | The matching `GetExtensionStatus` code. |
| `status.*.version` | Version of the copy the state refers to. |
| `status.*.source` | `mod`, `bundled` or `manual`. |
| `status.*.reason` | A [reason](#reasons), or `null`. |
| `status.*.message` | Text for the player, at most 200 characters, or `""`. |
| `settings` | Current setting values for every enabled extension: `{id: {key: value}}`. |
| `extension_api` | chevo's `ExtensionApi::VERSION`. |
| `data_api` | Data API `1.<level>` chevo implements. |

Errors: `400` for a malformed body, `413` above 64 KiB, `500` for a server fault. Body
`{"type": "error", "error": "<code>", "message": "<text>"}`. On any error the plugin keeps every
scanned extension at status 1, logs `extension_sync_failed`, shows one HUD line and retries on the
next trigger.

### What the server does on each sync

The server serialises syncs (one at a time, under a database advisory lock). For one request:

1. Records the list in `core_extension_sources` for `profile_key` (replacing that profile's rows).
2. For each listed id, decides its state with the [transitions](#transitions) table. Ids whose
   stored copy already has this `sha256` are enabled at once, unless sticky or blocked.
3. **Full sync:** every extension with `source = mod` that is **not** in the list is disabled
   (reason `absent`). Its rows, settings, tables, store copies and NPC data are kept.
   `bundled` and `manual` extensions are never touched by sync.
4. Puts in `need` every listed id with no stored copy of that `sha256`, unless it is blocked by
   `missing`, `error`, `wrong_host` or an `api.*` range the server already knows it cannot meet.
5. Rebuilds the registry once if anything changed.

While an upgrade waits in `need`, the old copy stays enabled. Its state reads `pending`.

## 5. Upload

For each id in `need`, in order, one archive at a time:

```http
PUT /api/v1/extensions/package/<id>/<sha256>?offset=<N>
Content-Type: application/octet-stream
Content-Length: <1 to 1048576>

<raw bytes N .. N+len-1 of the .chimext file>
```

- Chunks are at most **1 MiB** (1,048,576 bytes). That stays under the default 8M `post_max_size`
  and common proxy limits.
- `offset` starts at 0 and must equal the bytes the server already holds for this `(id, sha256)`.
- The server accepts a PUT only for an `(id, sha256)` listed by the latest sync of any profile, and
  only up to the `size` that sync gave.
- Partial data lives in `/var/lib/chevo/extensions/.incoming/<id>-<sha256>.part`. A partial not
  touched for 24 hours is deleted.

Answer to a chunk that is not the last, `200`:

```json
{"type": "extensions.upload", "id": "ostim-scenes", "sha256": "…", "received": 1048576,
 "size": 18342000, "complete": false}
```

After the last chunk the server checks the hash, checks the archive and manifest, stores it and
installs it ([transitions](#transitions)) inside the same request. `200`:

```json
{"type": "extensions.upload", "id": "ostim-scenes", "sha256": "…", "received": 18342000,
 "size": 18342000, "complete": true,
 "status": {"state": "enabled", "code": 2, "version": "1.2.0", "source": "mod", "reason": null, "message": ""}}
```

A failed install is still `200` with `complete: true` and a `failed` or `incompatible` status.

Errors, body `{"type": "error", "error": "<code>", "message": "…", "received": N}`:

| HTTP | `error` | Plugin does |
|---|---|---|
| 404 | `not_requested` | Stops this archive. Status 5, reason `upload_failed`. |
| 409 | `offset_mismatch` | Resumes from `received`. This also resumes a partial left from an earlier session. |
| 413 | `too_large` | Stops this archive, reason `upload_failed`. |
| 422 | `hash_mismatch` | The server dropped the partial. Restarts once from 0, then stops with `upload_failed`. |
| 5xx or no answer | | Retries the same chunk after 1, 2 and 4 seconds, then stops with `upload_failed`. |

- Uploads run on a background worker, **not** on the ordered request queue, so dialogue requests
  never wait behind an archive.
- A socket disconnect or a new sync cancels the running upload. The next sync's `need` restarts
  it, and `409` resumes it.

## 6. Report (plugin)

When the answer has no `need`, or every upload has finished or stopped:

1. The plugin fills its status cache from the answer, then applies each upload's final `status`.
2. It sends `CHIM_ExtensionsReady` with the number of enabled extensions.
3. It shows **one** HUD summary line, for example `CHIM: 2 extensions installed, 1 needs a newer server.`
   It shows one more line per extension in state `failed`, `incompatible` or `missing_plugin`, at
   most 5, with the `message`.
4. It logs `extension_sync_done enabled=<n> failed=<n> incompatible=<n>`.

Status changes outside a sync (the player disables an extension in the chevo UI, or chevo
auto-disables one after errors) are pushed on the game socket:

```json
{"type": "notification", "data": {"type": "extensions.status",
  "status": {"ostim-scenes": {"state": "user_disabled", "code": 3, "version": "1.2.0", "source": "mod", "reason": "user", "message": ""}}}}
```

The plugin merges the entries into its cache and sends `CHIM_ExtensionsReady` again. It shows a HUD
line only for `failed`.

## States

| State | Code | Meaning |
|---|---|---|
| (not in cache) | 0 | Not in this game, and not a server-side extension. |
| `disabled` | 0 | Known to the server but not in the latest sync (reason `absent`). Reported only in notifications and the UI, since the game no longer has it. |
| `pending` | 1 | Waiting for upload or install. |
| `enabled` | 2 | Running. |
| `user_disabled` | 3 | The player disabled it in the chevo UI. Sticky: sync never re-enables it. |
| `incompatible` | 4 | Cannot run on this host as it is. |
| `failed` | 5 | Tried and failed. |
| `missing_plugin` | 6 | A required game plugin or SKSE plugin is not loaded. |

Mapping from chevo's internal `ExtensionState`:

| chevo state | Wire state |
|---|---|
| `enabled` | `enabled` |
| `disabled` with `user_disabled = true` | `user_disabled` |
| `disabled` otherwise, `missing` | `disabled` |
| `needs_upgrade` | `pending` |
| `incompatible` | `incompatible` (or `missing_plugin` when the reason is `missing_plugin`) |
| `invalid` | `failed`, reason `bad_manifest` |
| `auto_disabled` | `failed`, reason `auto_disabled` |

## Reasons

| Reason | State | Meaning |
|---|---|---|
| `upload_needed` | pending | In `need`. |
| `absent` | disabled | Not in the latest sync. |
| `user` | user_disabled | Player choice. |
| `missing_plugin` | missing_plugin | `missing` was not empty. |
| `wrong_host` | incompatible | `runs_on` lacks this host. |
| `server_too_old` | incompatible | No `extension_sync` capability (set by the plugin). |
| `needs_newer_game_api` | incompatible | `api.game` above the DLL's `game_api`. |
| `needs_newer_data_api` | incompatible | `api.data` above the host's data API. |
| `needs_newer_server_api` | incompatible | `api.chevo` above `ExtensionApi::VERSION`, or `php` not met. |
| `missing_extension` | incompatible | A `requires.extensions` entry is not enabled at a matching version. |
| `conflict` | incompatible | A `conflicts` entry is enabled at a matching version. |
| `bad_manifest` | incompatible | Manifest refused. |
| `cannot_downgrade` | incompatible | A downgrade needs a `.down.sql` that the newer copy lacks. |
| `bad_archive` | failed | Zip rules broken, or the hash did not match. |
| `bad_layout` | failed | A file in a place hosts do not read. |
| `bad_data` | failed | A `data/` file refused. |
| `upload_failed` | failed | The upload stopped (set by the plugin). |
| `install_failed` | failed | `install()` or `upgrade()` threw. |
| `migration_failed` | failed | A migration failed. The transaction was rolled back. |
| `auto_disabled` | failed | Too many runtime errors (chevo's existing rule: 5 in 10 minutes). |

## Transitions

Checked in this order for each listed id. "Install" means: check the manifest, `api.*`, `runs_on`
and `requires`, unpack to the store, run migrations in **one** transaction, call `install()` or
`upgrade($from)`, enable, rebuild the registry.

| Event | Result |
|---|---|
| `error` or `missing` set in the request | `failed` / `missing_plugin`. Not in `need`. A previous copy is disabled until fixed. |
| `user_disabled` is set | Stays `user_disabled`. Not in `need`. |
| New id, or new `sha256` with a higher version | `need`. After upload: install (forward migrations, `upgrade($from)` when a copy existed). |
| Same version, new `sha256` (a repack) | Treated as an upgrade with no version change. |
| Lower version than the active copy (rolled back in MO2) | `need` if not stored. Then run the newer copy's `.down.sql` files, newest first, from that stored copy, and switch. If one is missing: `incompatible`, `cannot_downgrade`; the newer copy stays disabled and nothing is dropped. |
| Same `sha256` as a stored copy | No upload. Enable it (after migrations if it is not the active copy). |
| `state` was `failed` with `auto_disabled` and the `sha256` is unchanged | Stays `failed`. A new `sha256` or a UI re-enable clears it. |
| Id absent from the request (`source = mod`) | `disabled`, reason `absent`. Data kept. |
| Id returns | Re-enabled. No data loss. |
| Install or migration fails | Roll back the transaction. Keep the previous copy active if there is one; the new copy is `failed` with `last_error`. With no previous copy, `failed`. |
| "Remove and delete data" in the chevo UI | `uninstall(true)` plus all `.down.sql`, store copies deleted, owned content retracted, `core_extensions` row removed. If the game still has the archive, the next sync installs it fresh. |

## Ledger

`core_extensions` is the only install ledger. New columns:

| Column | Type | Rule |
|---|---|---|
| `source` | text, not null, default `'manual'` | `mod`, `bundled` or `manual` |
| `sha256` | text, null | Active copy's hash (`mod` only) |
| `store_path` | text, null | Active copy's folder (`mod` only) |
| `user_disabled` | boolean, not null, default false | Sticky player choice |
| `state_reason` | text, null | A [reason](#reasons) |
| `last_seen_at` | timestamptz, null | Last sync that listed it |

Existing columns `last_error` and `last_error_at` keep their meaning.

New table `core_extension_sources`:

| Column | Type |
|---|---|
| `profile_key` | text, part of the primary key |
| `id` | text, part of the primary key |
| `version` | text |
| `sha256` | text |
| `size` | bigint |
| `last_seen_at` | timestamptz |

There is no other ledger: no per-package file, no package folder index, no second route.

## Store

- `/var/lib/chevo/extensions/<id>/<sha256>/`, owned by the web server user. It sits outside the
  deployed code tree, so a deploy never removes it.
- The registry points each extension at its exact `<sha256>` folder. In-flight requests finish on
  the old copy.
- chevo keeps the last **3** copies per id for rollback and down migrations and deletes older
  unreferenced ones.
- `ExtensionManager` reads this store as a second root next to `extensions/`. When both hold the
  same id, the higher version wins; on a tie the `mod` copy wins. A `mod` copy disabled as `absent`
  lets an existing `bundled` or `manual` copy run again.
- Worker recycle: the registry has a `generation` number. `ExtensionHost::shared()` checks the
  registry file once per request. Supervisor workers check between jobs and exit to be restarted
  when the generation changed.

## MO2 profiles

- `profile_key` identifies the MO2 profile the game runs in. The plugin finds the profile the way
  CHIM Turbo does: it resolves the real path of `%LOCALAPPDATA%\Skyrim Special Edition\plugins.txt`
  through the virtual file system, and accepts its parent folder as the profile when that folder
  holds `modlist.txt` and `Skyrim.ini` resolves into the same folder. Otherwise it sends `default`.
- **The enabled set follows the latest sync, whatever the profile.** Switching profiles costs a
  few enable and disable steps. An archive is installed once per hash and kept in the store.
- `core_extension_sources` records each profile's last list, for the UI and logs only.

## Duplicates and shared servers

- **Same file name in two mods:** MO2 or Vortex picks one winner. The game and server see one.
- **Same id under another file name:** ignored by the plugin (`name_mismatch`).
- **Same id bundled and from a mod:** see [Store](#store) precedence.
- **Shared or remote server:** sync is still full. The last game to sync decides the enabled set
  of `mod` extensions. This is an owner decision, not a limitation to work around.
- **Remote servers** need nothing else. Everything is plain HTTP on the existing `ApiUrl`.

## CHIM Turbo

CHIM Turbo does not transfer anything. Its worker is a local child of Skyrim, so it reads the same
`.chimext` files from the merged Data folder.

- The worker reads the archives at start. `pack_reload` reads them again.
- It records `{id, version, sha256, state, reason}` per profile workspace. That record backs
  `GetExtensionStatus` and keeps the history attribution of removed extensions.
- Absent means not loaded (status 0). Saved history keeps its attribution.
- It never reads `chevo/`. An extension with `runs_on: ["chevo"]` has status 4, `wrong_host`.
- It checks `requires`, `conflicts`, `api.game`, `api.data` and `api.turbo` itself and uses the
  same states and reasons as above.
- A failing extension turns off alone. While any extension has failed, private lore from every
  pack stays off; public content still loads.
- Limits: up to 64 extensions, 512 KiB of `data/` each. Legacy packs keep their own limits.
