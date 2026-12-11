# Author kit

Tools and habits for building a plugin. Each tool is marked **built** or **later** (not in version 1).

## Commands

All run inside the DwemerDistro WSL distro, where chevo lives at `/opt/chevo`:

```text
wsl -d DwemerAI4Skyrim3
php /opt/chevo/bin/extensions.php help
```

The tables below write `php bin/extensions.php` for short.

| Command | Status | What it does |
|---|---|---|
| `list` | built | Every installed extension with its state |
| `scan` | built | Reads chevo's `extensions/` folder; new ones are installed disabled |
| `enable <id>`, `disable <id>` | built | Switches an extension on or off |
| `upgrade <id>` | built | Runs a waiting upgrade |
| `rebuild` | built | Rebuilds the registry cache |
| `events`, `retry-events [<id>]` | built | Shows deferred events waiting or given up; retries them |
| `settings <id> [name=<json value> …]` | built | Reads or writes settings, for example `keep_days=30` |
| `uninstall <id> [--delete-data]` | built | Removes a disabled extension |
| `pack <folder>` | built (step 1); `php -l` (API 1.9.2); hook warnings (API 1.10) | Checks the manifest, the [layout limits](layout.md#limits) and every PHP file with `php -l`, and prints the folder hash and [hook warnings](#hook-warnings). A syntax error fails it; a warning does not. |
| `new <id> [--with section,action,page,web,event,worker,papyrus] [<target>]` | built (API 1.8.2; `web` 1.9.0) | Writes a working plugin skeleton |
| `link <folder>`, `unlink <id>` | built (API 1.8.2); hook warnings (API 1.10) | Dev mode: run an extension straight from a local folder. `link` also prints [hook warnings](#hook-warnings). |
| `help` | built (API 1.9.2) | Every command in plain words |
| `try <id> <hook> --fixture <file.json>` | later | Runs one hook with a saved payload |

## Scaffold

Built (API 1.8.2). `php bin/extensions.php new my-mod --with section,action,page,web,event,worker,papyrus
/mnt/c/Mods` writes `/mnt/c/Mods/my-mod/` (the current folder when no target is given). It needs no
database, and it refuses chevo's own `extensions/` folder, the extension store and an existing
`my-mod` folder. The skeleton loads and runs as it is:

```text
my-mod/
  SKSE/Plugins/CHIM/Extensions/my-mod/
    extension.json            "$schema", api ^<running major.minor>.0, and homepage and image stubs
    src/MyModExtension.php    entry class with one handler per --with part
    src/MyModAction.php       when --with action
    src/MyModWorker.php       when --with worker
    migrations/0001_init.sql  the ext_my_mod_notes table, and 0001_init.down.sql
    ui/main.twig              when --with page and not --with web
    web/index.php             when --with web, with web/about.html and web/style.css
    assets/main.js
    assets/cover.png          placeholder picture for the Server Plugins card
    README.md
  Scripts/Source/MyModChim.psc   when --with papyrus: OnChimAction and a SendContextEvent call
  build.ps1                 runs pack in WSL and copies the mod into an MO2 mod folder;
                            -Compile compiles the Papyrus scripts, -Zip writes a release zip
```

| Part | Adds |
|---|---|
| always | The notes table, and a `save.loaded` handler that deletes notes after the loaded moment |
| `section` | A prompt section named after the id: the `prompt_line` setting and the newest notes |
| `action` | `MyModAction`, a versioned server action with a 60-second cooldown |
| `page` | Page `main` with the [settings form](ui-pages.md#settings-form), and route `GET notes`. With `web` too, only the route: the web page is the plugin's one page |
| `web` | The `web` folder and page `dashboard` (`url` `web/index.php`, frame `none`): a whole custom page with `$web->navBar()`, a form POST kept in `store()`, a `?format=json` answer, the settings form, and a static `about.html` ([ui-pages.md](ui-pages.md#custom-web-pages)) |
| `event` | Context event type `noticed`, stored as a note by `game.event.recorded` |
| `worker` | Worker `my-mod-tidy`, every hour, deleting old notes |
| `papyrus` | The script; brings `event` along. With `action`, the action gets `game.script` and a follow-up line |

The scaffold writes **one page** (API 1.10). With both `page` and `web`, the web page `dashboard`
is that page, and `page` adds only its route. Put tabs inside the one page: **Open** shows only the
first page.

Since API 1.10 the skeleton's manifest has no `permissions` and no `provides` lists for actions,
event types or workers. Its `api` range is the running server's major and minor version, such as
`^1.15.0` on chevo 1.15 (older servers wrote `^1.10.0`). Lower it to
the oldest version whose features you use ([versioning.md](versioning.md#chevo-api-versions)). chevo takes those from the `actions`, `event_types` and `workers` objects
([manifest.md](manifest.md#provides)).

The command prints, in plain words, the new folder and the `link` command to try it. Before you
publish, set `homepage` to your GitHub repository and replace `assets/cover.png`. The full
reference is chevo's `extensions/README.md`, "Author kit" (at `/opt/chevo/extensions/README.md` in
WSL). [examples/shrine-blessings](examples/shrine-blessings/README.md) is a finished plugin started
from this scaffold.

### build.ps1

```text
.\build.ps1 -ModFolder "<MO2 folder>\mods\My Mod"
    [-Compile -CompilerPath "<Skyrim>\Papyrus Compiler\PapyrusCompiler.exe"
              -ImportDirs "<folder with CHIM_API.psc>;<Skyrim>\Data\Source\Scripts"]
    [-Zip my-mod.zip]
```

- Runs `pack` in WSL first. A manifest, layout or PHP syntax problem stops the build. Hook
  warnings are printed but do not stop it.
- `-Compile` compiles `Scripts\Source\*.psc` into `Scripts\` with the Creation Kit's
  PapyrusCompiler. `-ImportDirs` lists the folders with `CHIM_API.psc`, the Skyrim and SKSE script
  sources and `TESV_Papyrus_Flags.flg`. Without `-Compile`, the `.pex` files already in `Scripts\`
  are copied.
- Copies the extension folder, the `.pex` files and any `.esp` next to `build.ps1` into the mod
  folder.
- `-Zip` zips the built mod folder (without MO2's `meta.ini`) for a release.

### Hook warnings

Built (API 1.10). `pack` and `link` print a `"warnings": [...]` list in their JSON. A warning never
fails the command. To find them, chevo loads your entry class with every hook allowed and only calls
`register()`. No handler runs and no database is used.

| Warning | Why it matters |
|---|---|
| A hook in `hooks` that the entry class never registers | It still acts. Core prepares its value, and a declared `dialogue.reply.parsed` or `dialogue.listener.resolved` still turns off line streaming for every NPC. Remove it from `hooks`, or register it. |
| A hook the entry class registers that `hooks` leaves out | chevo stops the plugin when it loads. Add it to `hooks`. |
| A declared `dialogue.reply.parsed` or `dialogue.listener.resolved` | It turns off line streaming ([server-api.md](server-api.md#keep-line-streaming)). `listener.resolved` is also deprecated. |
| The entry class cannot register outside chevo | The error is shown. Its hooks could not be checked. |

An empty list (`"warnings": []`) means the hooks match.

## Folder hash

You ship no checksum file. The game hashes every file in the folder at load and builds the file list
itself ([layout.md](layout.md#file-list-and-folder-hash)). Any change is uploaded on the next
connect.

To compare a folder with what the game logged (`extension_scanned ... folder_hash=`) or the server
holds, print its folder hash:

```bash
php bin/extensions.php pack /path/to/my-mod
```

On Windows without WSL, this PowerShell prints the same hash. Run it in the extension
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

- chevo runs the extension straight from that folder. Its source is `dev`, shown on its Server
  Plugins card as **Dev (linked folder)** and in health.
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
| chevo's log, `/opt/chevo-runtime/log/php-errors.log` in WSL | Your `Extension:<id>` lines, and `[Extensions]` lines: hook errors, the auto-disable reason, handlers over 50 ms | built |
| Server Plugins card | State, last error, and problems the game found with the mod folder | built (API 1.9.2) |
| `php bin/extensions.php list` | State, source and last error | built |
| `chim.dll` log | Sync lines: `extension_sync_done`, `extension_ignored`, `extension_sync_failed` | built (step 1) |
| Papyrus log | `CHIM_API` warnings, alias warnings (`papyrus_deprecated_call` in the `chim.dll` log) | built (step 3) |
| Hook trace (dev mode) | Per turn: extension, hook, time, changed yes or no | later |

## Testing

No new harness is required. In order of cost:

1. **Manifest:** validate `extension.json` against [extension.schema.json](extension.schema.json)
   in your editor, then `pack`, which runs chevo's own checks and prints
   [hook warnings](#hook-warnings).
2. **Syntax:** `pack` runs `php -l` on every PHP file.
3. **Hooks:** extend `Chevo\Testing\ExtensionTestCase` (built, API 1.8.2) in PHPUnit, with a chevo
   checkout that has its dev dependencies. `loadExtension($folder)` loads your folder on a real
   extension host with an in-memory context; `filter()`, `notify()`, `deliver()`, `route()`,
   `page()` and `runWorker()` run your handlers and fail the test when one fails; payload builders
   such as `contextSections()` and `gameEventRecorded()` fill the fields you do not care about.
   `useService('database', $stub)` supplies the database. chevo's `extensions/README.md` lists every
   method.
4. **Live:** link the folder in dev mode, play, and read chevo's log ([Logs](#logs)).
5. **Deferred events:** `php bin/extensions.php events` shows what waits.

## IDE support

| Language | What to use | Status |
|---|---|---|
| JSON | `"$schema"` in `extension.json` pointing at [extension.schema.json](extension.schema.json) | built (API 1.5): chevo accepts the key. While the repo is private, see [Schema while private](#schema-while-private) |
| PHP | Add a chevo checkout, or `\\wsl$\DwemerAI4Skyrim3\opt\chevo`, to your editor's include path for autocomplete of `Chevo\Managers\ExtensionManager\Api\*` | built (works today) |
| PHP stubs | A stub package of the `Api` namespace | later |
| Papyrus | Compile against [CHIM_API.psc](CHIM_API.psc). Never ship `CHIM_API.pex`. | built (step 3) |
| C++ | Include [CHIM_API.h](CHIM_API.h) | built (game API level 1) |

### Schema while private

The scaffold writes
`"$schema": "https://raw.githubusercontent.com/abeiro/CHIM_4/unstable/docs/extensions/extension.schema.json"`.
That is the right address, but the repo is private for now, so editors get 404 without a GitHub
token. With repo access, point your editor at your clone instead. In VS Code `settings.json`:

```json
"json.schemas": [
  {"fileMatch": ["**/SKSE/Plugins/CHIM/Extensions/*/extension.json"],
   "url": "file:///C:/<your clone>/CHIM_4/docs/extensions/extension.schema.json"}
]
```

Leave the `$schema` line as the scaffold wrote it; it starts working when the docs go public.

## Release checklist

1. Bump `version` in `extension.json` for every release.
2. Raise `api` when you use a newer call ([versioning.md](versioning.md)).
3. Add a migration for every schema change, with a `.down.sql` if you want downgrades to work.
4. Run `build.ps1 -Zip <id>-<version>.zip` (it runs `pack`).
5. Publish it ([below](#publish-your-plugin)), and say on your mod page which CHIM 4 version you
   need (`api` range).

## Publish your plugin

The plugin browser on Server Plugins lists GitHub repositories. To appear there and get update
badges:

1. **Public GitHub repository**, not a fork and not archived.
2. **Topic `chim4-plugin`** on the repository (About > Topics). It lists your plugin on the
   **CHIM 4** tab. The **CHIM** tab lists the old CHIM topic `chim-plugin`; do not use it for a
   CHIM 4 plugin.
3. **`homepage`** in `extension.json` set to exactly `https://github.com/<owner>/<repo>`. Installed
   cards then get the green **Download** button (your releases page), `Latest <tag>`, and an
   **Update available** badge when your newest release is higher than the installed `version`. The
   browser entry shows **Installed**.
4. **A GitHub release** for each version, tagged like `v1.2.3` (or `1.2.3`), with the mod zip
   attached. The zip holds the MO2 mod layout: `SKSE\Plugins\CHIM\Extensions\<id>\…` at its root,
   plus `Scripts\*.pex` and your `.esp` when you have them. `build.ps1 -Zip` makes it. Drafts and
   pre-releases do not count as the latest.
5. **`image`** in `extension.json`: a picture under `assets/` for your installed card. The browser
   card uses the repository's own social preview picture (Settings > Social preview).
6. **Bump `version`** for each release, matching the tag, or the badge cannot tell it is newer.

The browser list and the latest tags are cached for 6 hours, so a new repository or release can
take that long to show.
