# Author kit

Tools and habits for building a plugin. Each tool is marked **built** or **later** (not in version 1).

## Commands

All run inside chevo, in WSL: `php bin/extensions.php <command>`.

| Command | Status | What it does |
|---|---|---|
| `list` | built | Every installed extension with its state |
| `scan` | built | Reads chevo's `extensions/` folder; new ones are installed disabled |
| `enable <id>`, `disable <id>` | built | Switches an extension on or off |
| `upgrade <id>` | built | Runs a waiting upgrade |
| `rebuild` | built | Rebuilds the registry cache |
| `events`, `retry-events [<id>]` | built | Shows deferred events waiting or given up; retries them |
| `settings <id> [name=value …]` | built | Reads or writes settings |
| `uninstall <id> [--delete-data]` | built | Removes a disabled extension |
| `pack <folder>` | built (step 1) | Checks the manifest and the [layout limits](layout.md#limits), and prints the folder hash |
| `new <id> [--with section,action,page,web,event,worker,papyrus] [<target>]` | built (API 1.8.2; `web` 1.9.0) | Writes a working plugin skeleton |
| `link <folder>`, `unlink <id>` | built (API 1.8.2) | Dev mode: run an extension straight from a local folder |
| `try <id> <hook> --fixture <file.json>` | later | Runs one hook with a saved payload |

## Scaffold

Built (API 1.8.2). `php bin/extensions.php new my-mod --with section,action,page,web,event,worker,papyrus
/mnt/c/Mods` writes `/mnt/c/Mods/my-mod/` (the current folder when no target is given). It needs no
database, and it refuses chevo's own `extensions/` folder, the extension store and an existing
`my-mod` folder. The skeleton loads and runs as it is:

```text
my-mod/
  SKSE/Plugins/CHIM/Extensions/my-mod/
    extension.json            with "$schema" pointing at extension.schema.json
    src/MyModExtension.php    entry class with one handler per --with part
    src/MyModAction.php       when --with action
    src/MyModWorker.php       when --with worker
    migrations/0001_init.sql  the ext_my_mod_notes table, and 0001_init.down.sql
    ui/main.twig              when --with page
    web/index.php             when --with web, with web/about.html and web/style.css
    assets/main.js
    README.md
  Scripts/Source/MyModChim.psc   when --with papyrus: OnChimAction and a SendContextEvent call
  build.ps1                 runs pack in WSL and copies the mod into an MO2 mod folder
```

| Part | Adds |
|---|---|
| always | The notes table, and a `save.loaded` handler that deletes notes after the loaded moment |
| `section` | A prompt section named after the id: the `prompt_line` setting and the newest notes |
| `action` | `MyModAction`, a versioned server action with a 60-second cooldown |
| `page` | Page `main` and route `GET notes`, with `http.routes` |
| `web` | API 1.9 (`api` becomes `^1.9`). The `web` folder and page `dashboard` (`url` `web/index.php`, frame `none`): a whole custom page with `$web->navBar()`, a form POST kept in `store()`, a `?format=json` answer, and a static `about.html` ([ui-pages.md](ui-pages.md#custom-web-pages)) |
| `event` | Context event type `noticed`, stored as a note by `game.event.recorded` |
| `worker` | Worker `my-mod-tidy`, every hour, deleting old notes |
| `papyrus` | The script; brings `event` along. With `action`, the action gets `game.script` and a follow-up line |

The command prints the `link` command for the new folder. The full reference is chevo's
`extensions/README.md`, "Author kit". [examples/shrine-blessings](examples/shrine-blessings/README.md)
is a finished plugin started from this scaffold.

## Folder hash

You ship no checksum file. The game hashes every file in the folder at load and builds the file list
itself ([layout.md](layout.md#file-list-and-folder-hash)). Any change is uploaded on the next
connect.

To compare a folder with what the game logged (`extension_scanned ... folder_hash=`) or the server
holds, print its folder hash:

```bash
php bin/extensions.php pack /path/to/my-mod
```

Until `pack` exists, or on Windows, this PowerShell prints the same hash. Run it in the extension
folder:

```powershell
$root = (Get-Location).Path
[string[]]$paths = Get-ChildItem -Recurse -File |
    ForEach-Object { $_.FullName.Substring($root.Length + 1).Replace('\', '/') } |
    Where-Object { $_ -ne 'checksums.sha256' -and $_ -notmatch '(^|/)\.' }
[Array]::Sort($paths, [StringComparer]::Ordinal)
$lines = foreach ($path in $paths) {
    '{0}  {1}' -f (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $root $path)).Hash.ToLower(), $path
}
$list = [Text.Encoding]::UTF8.GetBytes(($lines | ForEach-Object { "$_`n" }) -join '')
[BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($list)).Replace('-', '').ToLower()
```

## Dev mode

Built (API 1.8.2). Edit PHP, Twig, web files, the manifest or the migrations and see the change on the next
request, without packing or restarting Skyrim.

```bash
php bin/extensions.php link /mnt/c/Mods/my-mod/SKSE/Plugins/CHIM/Extensions/my-mod
```

Give the extension folder itself (named after the id). `link` installs it at once like a mod copy
(migrations, then `install()` or `upgrade()`) and enables it unless you switched it off.

While linked:

- chevo runs the extension straight from that folder. Its source is `dev`, shown on the Extensions
  page as **Dev (linked folder)** and in health.
- PHP and Twig files are read fresh on every request, so code edits need nothing.
- On the next request after the manifest changes or a migration file is added, chevo links the folder
  again: new migrations run, then `upgrade()`, and the registry is rebuilt. A broken manifest is
  logged and the previous state stays.
- Sync never uploads over a linked id, and a full sync does not disable it.
- `unlink <id>` goes back to chevo's bundled copy if there is one. Otherwise the extension waits,
  disabled with reason `unlinked`, and the next game connect installs the game's copy. Data stays.

For Papyrus, recompile and reload the save as usual.

## Logs

| Where | What | Status |
|---|---|---|
| `$context->log(Logger::INFO, '…')` | Writes under `Extension:<id>` in chevo's log | built |
| Extensions page, Log tab | That extension's lines, hook errors, the auto-disable reason, handlers over 50 ms | built (API 1.5, step 2) |
| `php bin/extensions.php list` | State and last error | built |
| `chim.dll` log | Sync lines: `extension_sync_done`, `extension_ignored`, `extension_sync_failed` | built (step 1) |
| Papyrus log | `CHIM_API` warnings, alias warnings (`papyrus_deprecated_call` in the `chim.dll` log) | built (step 3) |
| Hook trace (dev mode) | Per turn: extension, hook, time, changed yes or no | later |

## Testing

No new harness is required. In order of cost:

1. **Manifest:** validate `extension.json` against [extension.schema.json](extension.schema.json)
   in your editor, then `pack`, which runs chevo's own checks.
2. **Syntax:** `php -l` on every PHP file.
3. **Hooks:** extend `Chevo\Testing\ExtensionTestCase` (built, API 1.8.2) in PHPUnit, with a chevo
   checkout that has its dev dependencies. `loadExtension($folder)` loads your folder on a real
   extension host with an in-memory context; `filter()`, `notify()`, `deliver()`, `route()`,
   `page()` and `runWorker()` run your handlers and fail the test when one fails; payload builders
   such as `contextSections()` and `gameEventRecorded()` fill the fields you do not care about.
   `useService('database', $stub)` supplies the database. chevo's `extensions/README.md` lists every
   method.
4. **Live:** link the folder in dev mode, play, and read the Log tab.
5. **Deferred events:** `php bin/extensions.php events` shows what waits.

## IDE support

| Language | What to use | Status |
|---|---|---|
| JSON | `"$schema"` in `extension.json` pointing at [extension.schema.json](extension.schema.json) | built (API 1.5): chevo accepts the key |
| PHP | Add a chevo checkout to your editor's include path for autocomplete of `Chevo\Managers\ExtensionManager\Api\*` | built (works today) |
| PHP stubs | A stub package of the `Api` namespace | later |
| Papyrus | Compile against [CHIM_API.psc](CHIM_API.psc). Never ship `CHIM_API.pex`. | built (step 3) |
| C++ | Include [CHIM_API.h](CHIM_API.h) | built (game API level 1) |

## Release checklist

1. Bump `version` in `extension.json`.
2. Add a migration for every schema change, with a `.down.sql` if you want downgrades to work.
3. Run `pack`.
4. Zip the mod as usual. The extension folder ships loose inside it.
5. Say in your mod page which CHIM 4 version you need (`api` range).
