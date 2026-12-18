# Author kit

Tools for building, testing and shipping a plugin. Commands run in the DwemerDistro WSL distro, where
chim lives at `/opt/chim`:

```text
wsl -d DwemerAI4Skyrim3
php /opt/chim/bin/plugins.php help
```

Below, `php bin/plugins.php` is short for `php /opt/chim/bin/plugins.php`.

## Commands

| Command | What it does |
|---|---|
| `new <id> [--with <parts>] [<folder>]` | Writes a working skeleton ([below](#new)) |
| `pack <plugin folder>` | Checks a folder the way the game will, and prints its folder hash ([below](#pack)) |
| `link <plugin folder>`, `unlink <id>` | Dev mode: runs a plugin from your folder ([below](#link-dev-mode)) |
| `list` | Every installed plugin with its state, source and last error |
| `enable <id>`, `disable <id>` | Turns a plugin on or off |
| `settings <id> [name=<json> …]` | Shows or changes settings, such as `keep_days=30` |
| `uninstall <id> [--delete-data]` | Removes a disabled plugin; `--delete-data` also drops its tables and data |
| `events`, `retry-events [<id>]` | Deferred events waiting or given up; makes given-up events run again |
| `scan`, `upgrade <id>`, `rebuild` | For bundled plugins in chim's own `plugins/` folder, and the registry cache |

## `new`

```text
php bin/plugins.php new my-mod --with section,action,page,event,worker,papyrus /mnt/c/Mods
```

Writes `/mnt/c/Mods/my-mod/` (the current folder when no folder is given). It needs no database, and it
refuses an existing folder.

| Part | Adds |
|---|---|
| (always) | `plugin.json`, the entry class, `assets/cover.png`, `README.md` and `build.ps1` |
| `section` | A prompt section with `promptSection()`: the `prompt_line` setting and the newest notes |
| `action` | An action NPCs may pick, with a 60-second cooldown |
| `page` | The plugin's page, `web/index.php` in chim's page shell, with the settings form and a `GET notes` route |
| `event` | Event type `noticed`, stored as a note in `game.event.recorded` |
| `worker` | Worker `<id>-tidy`, every hour, deleting old notes |
| `papyrus` | `Scripts/Source/<Name>Chim.psc` with `SendContextEvent` and `OnChimAction`; brings `event` along |

The notes table (`migrations/0001_init.sql`) and its `save.loaded` cleanup come only with the parts
that keep notes: `event`, `page` and `worker`. A section-only skeleton is just a manifest and an entry
class.

```text
my-mod/
  CHIM/Plugins/my-mod/   the server half (plugin.json, src/, migrations/, web/, assets/, README.md)
  Scripts/Source/        Papyrus, with --with papyrus
  build.ps1              builds the mod
```

Before you publish, set `homepage` and replace `assets/cover.png`.
[examples/shrine-blessings](examples/shrine-blessings/README.md) is a finished plugin started from
this skeleton.

## `pack`

```text
php bin/plugins.php pack /mnt/c/Mods/my-mod/CHIM/Plugins/my-mod
```

- Reads `plugin.json` with chim's own checks, checks the [layout limits](layout.md#limits) and runs
  `php -l` on every PHP file. Any problem fails it.
- Prints the [file list](layout.md#file-list-and-folder-hash) and a JSON line with the folder hash
  and `warnings`.
- **Hook check:** chim loads your entry class and calls only `register()`, then compares the hooks it
  used with the manifest `hooks`. A hook used but not listed fails `pack`, because chim would stop the
  plugin when it loads it: `Undeclared hooks: The entry class registers hook "<hook>", which plugin.json
  does not declare. ... add "<hook>" to "hooks" in plugin.json.` A hook listed but never used is only a
  warning: chim prepares its value for nothing. `"warnings": []` means they match. `link` reports both
  as warnings.

Compare the folder hash with the game's log line `plugin_scanned … folder_hash=` to see whether the
game has your latest files.

## `link` (dev mode)

```text
php bin/plugins.php link /mnt/c/Mods/my-mod/CHIM/Plugins/my-mod
php bin/plugins.php unlink my-mod
```

Give the plugin folder itself (named after the id). `link` installs it at once (migrations, then
`install()` or `upgrade()`) and enables it unless you turned it off. While linked:

- chim runs it straight from your folder. Server Plugins shows it as **Dev (linked folder)**.
- PHP and web files are read fresh on every request.
- When the manifest changes or a migration is added, the next request links it again: new migrations
  run, then `upgrade()`.
- Sync never uploads over it.
- `unlink` goes back to a bundled copy if there is one. Otherwise the plugin waits (`unlinked`) and
  the next game connect installs the mod's copy. Data stays.

For Papyrus, recompile and reload the save as usual.

## Build a plugin with the assistant

The CHIM 4 assistant can build a content-only plugin for you. Ask it something like "make a plugin
where guards remark on stolen goods". It writes a draft, checks it, switches it on and gives you a
download link.

A draft ships only [content](layout.md#content): lore, NPC biographies, world rules and data-only
actions. It never holds PHP. Data-only actions still need your own Papyrus script
([actions.md](actions.md)).

The assistant uses these routes through `chim_api`. You can call them yourself too:

| Route | What it does |
|---|---|
| `GET /api/v1/plugins/drafts` | Lists the drafts |
| `POST /api/v1/plugins/drafts` | Creates one from `{"id", "name", "description"}` |
| `GET /api/v1/plugins/drafts/<id>` | Describes one, with every problem |
| `PUT /api/v1/plugins/drafts/<id>/files` | Writes `{"path", "content"}`: `plugin.json` or a `.json`/`.md` file under `assets/` |
| `GET /api/v1/plugins/drafts/<id>/check` | `{"ok", "problems"}`, checked like any installed plugin |
| `POST /api/v1/plugins/drafts/<id>/enable`, `/disable` | Runs it in place, or switches it off |
| `POST /api/v1/plugins/drafts/<id>/from-library` | Copies the assistant's saved NPC scripts and triggers in: `{"scripts": [names], "triggers": [trigger ids], "include_dependencies"?: true}` |
| `POST /api/v1/plugins/drafts/<id>/to-library` | Saves the draft's scripts as the assistant's own: `{"scripts"?: [names], "replace"?: false}` |
| `GET /api/v1/plugins/drafts/<id>/export` | Downloads a mod-manager zip with `CHIM\Plugins\<id>\…` at its root |
| `DELETE /api/v1/plugins/drafts/<id>` | Uninstalls it (data kept) and deletes the draft |

While enabled, Server Plugins shows the draft as **Assistant draft**. A file written to an enabled
draft that checks out is used at once. Sync and scan leave it alone, so install the exported zip in
your mod manager and delete the draft to switch to the mod's copy.

### NPC scripts and triggers (automations)

Build and test an NPC script with the assistant first: it saves the script (`npc_script save`) and
adds its triggers (`npc_trigger add`) in your save. Then ask "turn my tavern brawl and its trigger
into a plugin". The assistant creates a draft and calls `from-library`:

- The scripts go to `assets/scripts.json` and the triggers to `assets/triggers.json`, in the
  [`content.scripts` and `content.triggers`](layout.md#content) formats. `plugin.json` names both.
- A trigger's script, and the script a `script_finished` trigger watches, come along too. With
  `"include_dependencies": false` the copy is refused instead and names the missing script.
- A trigger keeps only what `npc_trigger add` takes: each save looks its NPCs and places up again.
- Names stay the same. Once enabled, a script runs as `<plugin id>.<name>`.
- Copying again replaces a script of the same name and skips a trigger the draft already holds.
- Only the assistant's own scripts and triggers can go in, not another plugin's.

The answer holds the draft's problems, like `check`. Enable the draft to test it and export it as
usual. `to-library` goes the other way: it saves the draft's scripts as the assistant's own, so it
can change them and copy them back.

## `build.ps1`

```text
.\build.ps1 -ModFolder "<MO2 folder>\mods\My Mod"
    [-Compile -CompilerPath "<Skyrim>\Papyrus Compiler\PapyrusCompiler.exe"
              -ImportDirs "<CHIM_4>\client\docs\plugins;<Skyrim>\Data\Scripts\Source;<Skyrim>\Data\Source\Scripts"]
    [-Zip my-mod-1.0.0.zip] [-Distro DwemerAI4Skyrim3] [-Chim /opt/chim]
```

- Runs `pack` in WSL first. A problem stops the build; hook warnings are printed.
- `-Compile` compiles `Scripts\Source\*.psc` into `Scripts\`. `-ImportDirs` lists the folders with
  `CHIM_API.psc`, the Skyrim and SKSE script sources and `TESV_Papyrus_Flags.flg`. Without it, the
  `.pex` files already in `Scripts\` are copied.
- Copies the plugin folder, the `.pex` files and any `.esp` next to `build.ps1` into the mod folder.
- `-Zip` zips the built mod folder (without MO2's `meta.ini`) for a release.

## Tests

No new harness is needed. In order of cost:

1. **Manifest:** your editor checks `plugin.json` against the [schema](#schema-in-your-editor); `pack`
   runs chim's checks.
2. **Syntax and hooks:** `pack`.
3. **Handlers:** extend `Chim\Testing\PluginTestCase` in PHPUnit, with a chim checkout that has
   its dev dependencies. It runs your plugin on a real plugin host with an in-memory context, no
   database:

   ```php
   final class MyModTest extends PluginTestCase {
       public function testTheSectionShowsTheLine(): void {
           $this->loadPlugin(__DIR__ . '/../CHIM/Plugins/my-mod', ['prompt_line' => 'Hi']);
           $sections = $this->filter(Hooks::DIALOGUE_CONTEXT_SECTIONS, $this->contextSections());
           self::assertSame(['Hi'], $sections->pluginSections()[0]['lines']);
       }
   }
   ```

   - Run handlers: `filter()`, `notify()`, `deliver()` (deferred events), `route()`, `runWorker()`.
   - Build payloads: `contextSections()`, `gameEventRecorded()`, `turnRequested()`, `saveLoaded()`,
     `actionCompleted()`, `replyCompleted()`, `actionCall()`.
   - `useService('database', $stub)` gives `database()`, `game()` or `tts()` a test double.
   - Not covered: action cooldowns, and saves do not cut `saveStore()`.
4. **Live:** link the folder, play, and read the logs.

## Logs

| Where | What |
|---|---|
| chim's log in WSL | Your `$context->log()` lines under `Plugin:<id>`, and `[Plugins]` lines: hook errors, the reason a plugin was switched off, handlers over 50 ms |
| Server Plugins | State, last error and the problems the game found with the folder |
| `php bin/plugins.php list` | State, source and last error |
| `chim.dll` log (SKSE log folder) | `plugin_scanned`, `plugin_ignored`, `plugin_sync_done` |
| Papyrus log | Your `Debug.Trace` lines |

## Schema in your editor

The scaffold writes
`"$schema": "https://raw.githubusercontent.com/RANGROO/CHIM_4/unstable/client/docs/plugins/plugin.schema.json"`.
The repository is private for now, so that address answers 404 without access. Point your editor at a
clone instead. In VS Code `settings.json`:

```json
"json.schemas": [
  {"fileMatch": ["**/CHIM/Plugins/*/plugin.json"],
   "url": "file:///C:/<your clone>/CHIM_4/client/docs/plugins/plugin.schema.json"}
]
```

Keep the `$schema` line as the scaffold wrote it.

## Publish

The plugin browser on Server Plugins lists GitHub repositories.

1. A **public GitHub repository**, not a fork and not archived.
2. The topic **`chim4-plugin`** on the repository (About > Topics).
3. **`homepage`** in `plugin.json` set to exactly `https://github.com/<owner>/<repo>`. Installed cards
   then get a **Download** button, `Latest <tag>` and an **Update available** badge.
4. A **GitHub release** per version, tagged `v1.2.3` or `1.2.3`, with the mod zip attached
   (`build.ps1 -Zip`). The zip holds `CHIM\Plugins\<id>\…` at its root, plus `Scripts\*.pex` and your
   `.esp`. Drafts and pre-releases do not count as the latest.
5. **`image`** in `plugin.json` for your installed card. The browser card uses the repository's social
   preview picture.

The browser caches the list and the latest tags for 6 hours.

### Release checklist

1. Raise `version` in `plugin.json`, matching the tag.
2. Add a migration for every schema change, with a `.down.sql` if downgrades should work.
3. Run `build.ps1 -Zip <id>-<version>.zip`.
4. Publish the release, and say on your mod page that it needs CHIM 4 with plugin API 1.x (the minor
   in your `api` range) and game API level N if you set `requires.game_api_level`.
