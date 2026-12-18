# Sync and lifecycle

How CHIM installs, updates and removes plugins, and what the player sees. Sync protocol 1.

When Skyrim connects, `chim.dll` tells chim which game it is, and which plugin folders the game has. chim asks for the
files it lacks, installs each plugin, runs its migrations and turns it on. **Sync is always full:** a
plugin that came from a mod and is missing from the game is turned off.

## Lifecycle

| What happens | Result |
|---|---|
| Mod added | Uploaded, installed, migrated and enabled on the next connect |
| Mod updated | Changed files uploaded, new migrations run, `upgrade($from)` called. Requests already running finish on the old copy. |
| Mod rolled back to an older version | The newer copy's `.down.sql` files run for the migrations the older one lacks. A missing `.down.sql` refuses it (`cannot_downgrade`) and the newer copy keeps running. |
| Mod removed | Turned off at the next connect (reason `absent`). Data kept. The game half gets `CHIM_PluginRemoved` once. |
| Mod returns | Turned on again. No data lost. |
| User turns it off on Server Plugins | Stays off. Sync never turns it on. A new version is still installed. |
| chim switches it off (5 failures in 10 minutes) | Stays off (`auto_disabled`) until the user turns it on. |
| User uninstalls it on Server Plugins | Removed. With "also delete its data": `uninstall()`, every `.down.sql`, and the `plugin_<snake>__` tables dropped. If the mod is still installed, the next connect installs it again, so Server Plugins suggests Disable instead. |
| chim redeployed | Untouched: installed copies live outside chim's code, in `/var/lib/chim/plugins/<id>/<folder hash>/`. |
| MO2 profile switched | Sync follows the profile that connected last. Each copy is uploaded once, so switching back uploads nothing unless files changed. |

The game scans the folders once per game session. A file changed while Skyrim runs is seen after a
restart. For fast edits, use dev mode ([author-kit.md](author-kit.md#link-dev-mode)).

## Steps

```text
data loaded      scan Data/CHIM/Plugins/*/, hash every file, build each file list (background thread)
connected        GET /api/v1/health shows capabilities.plugin_sync
                 POST /api/v1/plugins/sync                       {id, version, folder_hash, files, size, missing, error} per folder
answer.need      for each id the server needs:
                   PUT .../upload/<id>/<hash>?path=checksums.sha256   the file list; answer: the files the server lacks
                   PUT .../upload/<id>/<hash>?path=<file>&offset=<n>  each file, in 1 MiB chunks
                   POST .../upload/<id>/<hash>/install                the final status
problems         POST /api/v1/plugins/sync/problem               one per folder that failed after the sync
done             status cache, HUD lines, CHIM_PluginsReady
```

- The scan reads `plugin.json`, checks the [layout and limits](layout.md#limits), checks
  `requires.game_files`, `requires.skse` and `requires.game_api_level`, and builds the
  [file list and folder hash](layout.md#file-list-and-folder-hash). File hashes are cached in
  `chim_plugin_hashes.json` in the SKSE log folder.
- The sync request also sends `game_api` and `game_api_level`, plus `game` (the game key, `skyrim`)
  and `host` (the game client id, `chim4`). A request without them counts as `skyrim` and `chim4`.
- A `game` chim does not serve refuses the whole sync with HTTP 409, error `wrong_game`. The game
  shows the failed-sync line.
- A folder with a scan problem is reported, not uploaded. A copy already running keeps running.
- A copy chim refused once (bad manifest, newer `api`, failed install, refused downgrade) is
  remembered by its folder hash, so it is not uploaded again until something changes.
- Without the `plugin_sync` capability there is no sync: every plugin waits with reason
  `server_too_old`.

## What the player sees

After a sync the game shows one summary line, such as `CHIM: 3 plugins running, 1 needs attention.`,
then one line per plugin that was installed, updated or has a problem, at most 5. More become
`CHIM: <n> more plugin messages - see Settings > Server Plugins`. A failed sync shows
`CHIM: plugin sync failed, it will retry on the next connect.`

### HUD lines

| When | Line |
|---|---|
| Installed | `<name> <version> installed` |
| Another version ran before | `<name> updated to <version>` |
| `missing_game_file` | `<name> needs <file>, <file>, <file> and <n> more` |
| `needs_newer_game_api` | `<name> needs a newer CHIM 4 - update CHIM` |
| `server_too_old`, `needs_newer_server_api` | `<name> needs a newer CHIM server - update DwemerDistro` |
| `built_for_older_plugin_api` | `<name> was made for an older CHIM plugin API - update the mod` |
| `cannot_downgrade` | `<name>: newer version already installed - reinstall the newer mod` |
| `missing_plugin` | `<name> needs another CHIM plugin first - see Settings > Server Plugins` |
| `conflict` | `<name> conflicts with another CHIM plugin - see Settings > Server Plugins` |
| `wrong_game` | `<name> — Made for another game.` |
| Any other `incompatible` | `<name> cannot run on this server - see Settings > Server Plugins` |
| `auto_disabled` | `<name> was switched off after repeated errors - see Settings > Server Plugins` |
| Any other `failed` | `<name> could not be installed - see Settings > Server Plugins` |

- `<name>` is the manifest `name`, or the id.
- A plugin that runs as before, waits, or was turned off by the user gets no line.
- Each line shows once per game session. Lines are plain ASCII, because the HUD font may lack dashes.
- "Updated to" needs the version that ran before. The game keeps it in `chim_plugins_installed.json`
  in the SKSE log folder. The removals it already announced are in `chim_plugins_removed.json` there.
- Status changes outside a sync (the user turns a plugin off, chim switches one off) arrive as a
  `plugins.status` push. The game shows a line only for `failed`.

### Server Plugins

The Server Plugins page in chim lists every plugin with its version, state, source (`Game mod`,
`Bundled`, `Dev (linked folder)`), last error and the problems the game reported for its folder. A
folder that never installed gets a "Not installed" card. **Open** shows the plugin's page.

## States and reasons

| State | Code | Meaning |
|---|---|---|
| (unknown) | 0 | Not in this game and not on the server |
| `disabled` | 0 | Known to the server but not in the last sync (`absent`), or `unlinked` |
| `pending` | 1 | Waiting for upload or install |
| `enabled` | 2 | Running |
| `user_disabled` | 3 | The user turned it off. Sticky. |
| `incompatible` | 4 | Cannot run as it is |
| `failed` | 5 | Tried and failed, or switched off after errors |
| `missing_game_file` | 6 | A required game file or SKSE plugin is not loaded |

| Reason | State | Meaning |
|---|---|---|
| `server_too_old` | incompatible | The server has no plugin sync |
| `needs_newer_server_api` | incompatible | `api` is above the server's plugin API, or `php` does not match |
| `built_for_older_plugin_api` | incompatible | `api` names an older major than the server's plugin API |
| `missing_plugin` | incompatible | A plugin in `requires` is not enabled at a matching version |
| `conflict` | incompatible | A plugin in `conflicts` is enabled |
| `wrong_game` | incompatible | `games` does not list the game this chim serves |
| `cannot_downgrade` | incompatible | A downgrade needs a `.down.sql` the newer copy lacks |
| `bad_manifest` | failed | `plugin.json` refused |
| `bad_layout` | failed | A bad path, or paths that differ only in case |
| `too_large` | failed | Over a [limit](layout.md#limits) |
| `needs_newer_game_api` | failed | `requires.game_api_level` is above the game's level |
| `upload_failed` | failed | The upload stopped |
| `install_failed`, `migration_failed` | failed | `install()`, `upgrade()` or a migration threw; a previous copy stays active |
| `auto_disabled` | failed | 5 failures in 10 minutes |
| `absent` | disabled | Not in the last sync |
| `unlinked` | disabled | Dev mode ended and no other copy took over |

## Same id from two places

| Case | Winner |
|---|---|
| Bundled in chim's `plugins/` and from a mod | The higher version; on a tie the mod copy |
| Linked in dev mode and from a mod | The linked copy. Sync never uploads over it. |
| In two mods | One merged folder ([layout.md](layout.md#two-mods-in-one-folder)) |

## Health

`GET /api/v1/health` has `server.capabilities.plugin_sync`, `plugin_game` and
`plugin_turn_requests`; `plugin_api` with the version; and `plugins`: `{"<id>": {version, state,
source}}`.

## Send All Factions (CHIM MCM)

Not a plugin feature, but it shares the connect: the MCM Status page has **Send All Factions**. It
sends every faction of the load order to chim's Factions page in batches of 200, so the player can
name, describe or hide a faction before meeting its members. It never overwrites the user's names,
descriptions or visibility.

- After a load, `chim.dll` asks the server once and runs the export by itself when the server never
  had a complete one or the load order changed. `[Utilities] AutoSyncFactions=0` in `chim.ini` turns
  that off; the MCM button works either way.
- A load stops an automatic export quietly; a manual one keeps going.
- Details: [../design/faction-export.md](../design/faction-export.md).
