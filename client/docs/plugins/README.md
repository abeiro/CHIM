# CHIM 4 plugins

Plugin API 2.0, game API 2 level 0. These docs are private for now.

A CHIM 4 plugin is a normal Skyrim mod that adds behaviour to CHIM. It has two halves:

- **Server half (required):** a PHP folder in `Data/CHIM/Plugins/<id>/`. When Skyrim connects, CHIM
  uploads it to the CHIM server (chim), which installs it, runs its database migrations and turns it
  on. It runs inside chim, so it can change prompts, make NPCs speak, add actions and keep data.
- **Game half (optional):** an ESP, Papyrus scripts or an SKSE DLL that call `CHIM_API`, the game API
  in `chim.dll`.

"Plugin" always means this whole mod. Skyrim's own `.esp`, `.esm` and `.esl` files are called
**game files** here.

## Read these

| Doc | What it covers |
|---|---|
| This page | What a plugin is, the version numbers and a quick start |
| [layout.md](layout.md) | The mod's folders and every field of `plugin.json` ([plugin.schema.json](plugin.schema.json)) |
| [server-api.md](server-api.md) | The PHP API: one way per job, hooks and services |
| [game-api.md](game-api.md) | `CHIM_API` for Papyrus and C++, mod events and the Interact chooser |
| [actions-csv.md](actions-csv.md) | NPC actions from a CSV file or `content.actions`, run by your own Papyrus script, without PHP |
| [sync.md](sync.md) | How CHIM installs, updates and removes plugins, and what the player sees |
| [author-kit.md](author-kit.md) | `new`, `link`, `pack`, `build.ps1`, tests and publishing |
| [CHANGELOG.md](CHANGELOG.md) | What changed in each plugin API version |

A finished example is [examples/shrine-blessings](examples/shrine-blessings/README.md): both halves,
a prompt section, an event, a turn the game asks for, an action run in game and a page.

## Version numbers

You need two numbers:

| Number | What you write |
|---|---|
| Plugin API | `"api": "^2.0"` in `plugin.json`. A server whose plugin API is outside the range does not load the plugin. |
| Game API level | Check `CHIM_API.GetApiLevel()` in Papyrus before you call a function added after level 0, or set `requires.game_api_level` in `plugin.json`. |

Your own `version` in `plugin.json` is your release number. Raise it for every release.

`CHIM_API.GetApiVersion()` returns 2 for game API 2. It changes only when the game API breaks.

## Quick start

All commands run in the DwemerDistro WSL distro, where chim lives at `/opt/chim`:

```text
wsl -d DwemerAI4Skyrim3
```

1. **Write the skeleton.** Pick the parts you need (see [author-kit.md](author-kit.md#new)):

   ```text
   php /opt/chim/bin/plugins.php new my-mod --with section,page /mnt/c/Mods
   ```

   This writes `/mnt/c/Mods/my-mod/CHIM/Plugins/my-mod/` with `plugin.json`, an entry class and a page.

2. **Fill in `plugin.json`.** Set `name`, `description`, `version` and `homepage`. Keep
   `"api": "^2.0"`. List in `hooks` every hook your code uses.

3. **Write the handler.** The entry class registers what the plugin does. This adds one line to
   every NPC prompt:

   ```php
   public function register(PluginRegistrar $registrar): void {
       $context = $registrar->context();
       $registrar->promptSection('my_mod', fn (ContextSectionsPayload $turn): array => [
           (string) $context->setting('prompt_line'),
       ], after: 'world');
   }
   ```

4. **Run it without packing.** Dev mode runs the folder in place, so edits show on the next request:

   ```text
   php /opt/chim/bin/plugins.php link /mnt/c/Mods/my-mod/CHIM/Plugins/my-mod
   ```

   Open **Settings > Server Plugins** in chim. Your plugin is listed as **Dev (linked folder)**.
   **Open** shows your page.

5. **Build the mod.** From Windows, `build.ps1` checks the folder with `pack` and copies it into an
   MO2 mod folder:

   ```text
   .\build.ps1 -ModFolder "<MO2 folder>\mods\My Mod"
   ```

   Run `php /opt/chim/bin/plugins.php unlink my-mod`, enable the mod in MO2 and start Skyrim. CHIM
   uploads and enables the plugin on connect.

## Rules that hold everywhere

- **One way per job.** [server-api.md](server-api.md#one-way-per-job) lists it. Nothing else is
  supported.
- **Plugins are trusted.** The server half runs inside chim's PHP process with full access.
- **The id never changes.** A new id is a new plugin with new data.
- **Character ids, not names.** The server API names NPCs by chim character id. Find one with
  `core()->npcs()->byRid()` or `byName()`.
- **Saves rewind.** `saveStore()` and `npcData()` follow saves by themselves. Your own tables do not:
  remove what a loaded save made untrue on `save.loaded`.
- **Never ship `CHIM_API.pex`.** The CHIM 4 mod ships it. Compile against
  [CHIM_API.psc](CHIM_API.psc).
