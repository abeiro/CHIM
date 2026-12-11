# Sample: Shrine Blessings

A finished plugin with both halves, on plugin API 2.0 and game API 2.

Status: the server half passes `pack` with no warnings on chevo `codex/plugin-api-2`, and
`ShrineBlessingsChim.psc` compiles against [CHIM_API.psc](../../CHIM_API.psc) with 0 errors and 0
warnings. There is no ESP in this folder, so it has not been played in game; [The ESP](#the-esp) says
what to make.

It was started from the [skeleton](../../author-kit.md#new):

```text
php bin/plugins.php new shrine-blessings --with section,action,page,event,papyrus
```

then filled in: the `noticed` event became `prayed`, the action became `GrantBlessing`, the notes
table became `plugin_shrine_blessings_log`, and the Quest script became a player alias script.

## What it does

1. The player prays at a vanilla shrine. The Papyrus half sends `plugin.shrine-blessings.prayed` and
   asks the nearest NPC for a turn with `CHIM_API.RequestTurn`.
2. The server half stores the prayer in its own table, and answers the turn with one short line.
3. Every NPC prompt shows recent blessings in a `recent_blessings` section.
4. An NPC may choose `GrantBlessing`. The player confirms it, Papyrus casts the blessing, and the NPC
   says one line about it.
5. A Blessings page in chevo lists them. Loading an older save removes blessings from the future.

## Files

The folder mirrors the mod's `Data` folder, plus `build.ps1`.

| File | Half | Shows |
|---|---|---|
| `ShrineBlessings.esp` (not included) | game | The records below |
| [Scripts/Source/ShrineBlessingsChim.psc](Scripts/Source/ShrineBlessingsChim.psc) | game | `SendContextEvent`, `RequestTurn`, `OnChimAction`, `CompleteRequest`, `CHIM_PluginsReady`, `IsPluginEnabled` |
| [plugin.json](CHIM/Plugins/shrine-blessings/plugin.json) | server | Event type, settings, action, page and `requires.game_files` |
| [src/ShrineBlessingsPlugin.php](CHIM/Plugins/shrine-blessings/src/ShrineBlessingsPlugin.php) | server | `promptSection()`, a deferred event, `plugin.turn.requested`, an action follow-up, save rewind and a route |
| [src/GrantBlessingAction.php](CHIM/Plugins/shrine-blessings/src/GrantBlessingAction.php) | server | An action whose outcome data goes to Papyrus |
| [migrations/0001_create_log.sql](CHIM/Plugins/shrine-blessings/migrations/0001_create_log.sql) and [.down.sql](CHIM/Plugins/shrine-blessings/migrations/0001_create_log.down.sql) | server | Own table, with a down migration so downgrades work |
| [web/index.php](CHIM/Plugins/shrine-blessings/web/index.php) and [web/style.css](CHIM/Plugins/shrine-blessings/web/style.css) | server | The page, in chevo's page shell, with the settings form |
| [build.ps1](build.ps1) | both | Runs `pack`, can compile the script (`-Compile`), copies the mod into an MO2 mod folder and can zip it (`-Zip`) |

## The ESP

Make `ShrineBlessings.esp` in the Creation Kit, with `Skyrim.esm` as its only master:

1. **FormList** `ShrineBlessingsEffects`: the nine vanilla shrine blessing magic effects, in this
   order: Akatosh, Arkay, Dibella, Julianos, Kynareth, Mara, Stendarr, Talos, Zenithar.
2. **FormList** `ShrineBlessingsSpells`: the matching nine blessing spells, in the same order.
3. **Quest** `ShrineBlessingsQuest`: Start Game Enabled, Run Once off. Its FormID must end in
   `000D62`, because `OnChimAction` finds it with `GetFormFromFile(0x00000D62, "ShrineBlessings.esp")`.
   If yours differs, change that number in the script.
4. On the quest, **Alias** 0: Specific Reference, the player. Attach the script `ShrineBlessingsChim`
   and fill its properties:
   - `BlessingEffects` = `ShrineBlessingsEffects`
   - `BlessingSpells` = `ShrineBlessingsSpells`
   - `DeityNames` = the nine names above, in the same order.

## Build and install

1. Put `ShrineBlessings.esp` next to `build.ps1`, then run:

   ```text
   .\build.ps1 -ModFolder "<MO2 folder>\mods\Shrine Blessings" -Compile
     -CompilerPath "<Skyrim>\Papyrus Compiler\PapyrusCompiler.exe"
     -ImportDirs "<CHIM_4>\docs\plugins;<Skyrim>\Data\Scripts\Source;<Skyrim>\Data\Source\Scripts"
   ```

   It checks the server half with `pack`, compiles the script and copies the ESP, the `.pex` and the
   plugin folder. Add `-Zip shrine-blessings-2.0.0.zip` for a release zip. Do not ship `CHIM_API.pex`.
2. Start the game. CHIM uploads and enables the plugin on connect.

To work on the server half without the game, link it in dev mode
([author-kit.md](../../author-kit.md#link-dev-mode)):

```text
php bin/plugins.php link /mnt/c/<path>/shrine-blessings/CHIM/Plugins/shrine-blessings
```

## Try it

- Pray at a shrine with a follower nearby. The follower says a line about it.
- Ask the follower for a blessing and confirm it. The blessing is cast and the follower says a line.
- In chevo, open **Settings > Server Plugins** and press **Open** on Shrine Blessings. The page lists
  the blessings and has the settings form.
- Load an earlier save and open the page again. Later blessings are gone.
