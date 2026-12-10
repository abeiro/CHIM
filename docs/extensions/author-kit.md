# Author kit

Tools and habits for building a plugin. Each tool is marked **built** or **planned (step N)**.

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
| `new <id> [--with section,action,page,event,worker,papyrus]` | planned (step 4) | Writes a working plugin skeleton |
| `link <folder>`, `unlink <id>` | planned (step 4) | Dev mode: run an extension straight from a local folder |
| `try <id> <hook> --fixture <file.json>` | later | Runs one hook with a saved payload |

## Scaffold

Planned (step 4). `php bin/extensions.php new my-mod --with section,action,page,papyrus` writes:

```text
my-mod/
  SKSE/Plugins/CHIM/Extensions/my-mod/
    extension.json          with "$schema" pointing at extension.schema.json
    src/MyModExtension.php  entry class with one handler per --with part
    migrations/0001_init.sql
    ui/main.twig            when --with page
    assets/main.js
    README.md
  Scripts/Source/MyModChim.psc   when --with papyrus: OnChimAction and a SendContextEvent call
  build.ps1                 runs pack and copies the folder into an MO2 mod folder
```

Without the command, copy [examples/shrine-blessings](examples/shrine-blessings/README.md) and
rename.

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

Planned (step 4). Edit PHP, Twig or the manifest and see the change on the next request, without
packing or restarting Skyrim.

1. Set `CHEVO_EXTENSIONS_DEV=1` in chevo's environment.
2. Run `php bin/extensions.php link /mnt/c/Mods/my-mod/SKSE/Plugins/CHIM/Extensions/my-mod`.

While linked:

- chevo runs the extension straight from that folder. Its source is `linked`.
- The registry is rebuilt when the manifest's modification time changes. PHP is read fresh on every
  request, so code edits need nothing.
- Sync never uploads over a linked id.
- Migrations do not rerun on their own. Run `php bin/extensions.php upgrade <id>` after adding one.
- `unlink <id>` goes back to the synced copy.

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
3. **Hooks:** call your handler from a small PHP script with a payload you build by hand, for
   example `new ContextSectionsPayload('pt-1', 12, 1000, null, [])`.
4. **Live:** link the folder in dev mode, play, and read the Log tab.
5. **Deferred events:** `php bin/extensions.php events` shows what waits.

Later: `Chevo\Testing\ExtensionTestCase` with payload builders and an in-memory store.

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
