# Sample: Shrine Blessings (two halves)

Status: **server half built and run; game half compiled.** The server half was linked in dev mode on
chevo extension API 1.8.2 and every handler ran (prayer stored, prompt section, comment prompt,
action follow-up, save rewind, page, asset and route). `ShrineBlessingsChim.psc` compiles against
[CHIM_API.psc](../../CHIM_API.psc) with 0 errors and 0 warnings. There is no ESP in this folder, so
the sample has not been played in game; [The ESP](#the-esp) says exactly what to make.

It was started from the [scaffold](../../author-kit.md#scaffold):

```text
php bin/extensions.php new shrine-blessings --with section,action,page,event,papyrus
```

then filled in: the scaffold's `noticed` event became `prayed`, its action `ShrineBlessingsAction`
became `GrantBlessing` (`src/GrantBlessingAction.php`), its notes table became
`ext_shrine_blessings_log`, its `main` page became `blessings`, and its Quest script became a player
alias script.

## What it does

1. The player prays at a vanilla shrine. The Papyrus half sends `ext.shrine-blessings.prayed` and
   asks the nearest NPC for a comment.
2. The server half stores the prayer in its own table and writes the comment's prompt.
3. Every NPC prompt shows recent blessings in a `recent_blessings` section.
4. An NPC may choose `GrantBlessing`. The player confirms it, Papyrus casts the blessing, and the NPC
   says one line about it.
5. A Blessings page in chevo lists them. Loading an older save removes blessings from the future.

## Files

The folder mirrors the mod's `Data` folder, plus the scaffold's `build.ps1`:

| File | Half | Shows |
|---|---|---|
| `ShrineBlessings.esp` (not included) | game | The records listed below |
| [Scripts/Source/ShrineBlessingsChim.psc](Scripts/Source/ShrineBlessingsChim.psc) | game | `SendContextEvent`, `RequestComment`, `OnChimAction`, `CompleteRequest`, `CHIM_ExtensionsReady`, `IsExtensionEnabled` |
| [extension.json](SKSE/Plugins/CHIM/Extensions/shrine-blessings/extension.json) | server | Manifest with event types, settings, actions, pages and `requires.plugins` |
| [src/ShrineBlessingsExtension.php](SKSE/Plugins/CHIM/Extensions/shrine-blessings/src/ShrineBlessingsExtension.php) | server | Entry class: deferred event, comment filter, prompt section, action follow-up, save rewind, route, page data |
| [src/GrantBlessingAction.php](SKSE/Plugins/CHIM/Extensions/shrine-blessings/src/GrantBlessingAction.php) | server | A versioned action whose outcome data goes to Papyrus |
| [migrations/0001_create_log.sql](SKSE/Plugins/CHIM/Extensions/shrine-blessings/migrations/0001_create_log.sql) and [.down.sql](SKSE/Plugins/CHIM/Extensions/shrine-blessings/migrations/0001_create_log.down.sql) | server | Own table, with a down migration so downgrades work |
| [ui/blessings.twig](SKSE/Plugins/CHIM/Extensions/shrine-blessings/ui/blessings.twig) | server | A page in chevo's shell, opening with `page_head` |
| [assets/blessings.css](SKSE/Plugins/CHIM/Extensions/shrine-blessings/assets/blessings.css) | server | A served asset |
| [build.ps1](build.ps1) | both | Runs `pack` in WSL, can compile the script (`-Compile`), copies the mod into an MO2 mod folder and can zip it (`-Zip`) |

## The ESP

Make `ShrineBlessings.esp` in the Creation Kit, with `Skyrim.esm` as its only master:

1. **FormList** `ShrineBlessingsEffects`: the nine vanilla shrine blessing magic effects, in this
   order: Akatosh, Arkay, Dibella, Julianos, Kynareth, Mara, Stendarr, Talos, Zenithar.
2. **FormList** `ShrineBlessingsSpells`: the matching nine vanilla shrine blessing spells, in the same
   order.
3. **Quest** `ShrineBlessingsQuest`: Start Game Enabled, Run Once off. Its FormID must end in
   `000D62`, because `OnChimAction` finds it with
   `GetFormFromFile(0x00000D62, "ShrineBlessings.esp")`. If yours differs, change that number in the
   script too.
4. On the quest, **Alias** 0: Specific Reference, the player (`PlayerRef`). Attach the script
   `ShrineBlessingsChim` to the alias and fill its properties:
   - `BlessingEffects` = `ShrineBlessingsEffects`
   - `BlessingSpells` = `ShrineBlessingsSpells`
   - `DeityNames` = the nine names above, in the same order.

## Build and install

1. Compile the script. The import folders must include the script's own folder,
   [docs/extensions](../..) (for `CHIM_API.psc`), and the Skyrim and SKSE script sources.
   `build.ps1 -Compile` does it (it adds `Scripts\Source` itself):

   ```text
   .\build.ps1 -ModFolder "<MO2 folder>\mods\Shrine Blessings" -Compile
     -CompilerPath "<Skyrim>\Papyrus Compiler\PapyrusCompiler.exe"
     -ImportDirs "<CHIM_4>\docs\extensions;<Skyrim>\Data\Scripts\Source;<Skyrim>\Data\Source\Scripts"
   ```

   Or by hand:

   ```text
   PapyrusCompiler.exe ShrineBlessingsChim.psc -f=TESV_Papyrus_Flags.flg -o=Scripts
     -i=Scripts\Source;<CHIM_4>\docs\extensions;<Skyrim>\Data\Scripts\Source;<Skyrim>\Data\Source\Scripts
   ```

   Do not ship `CHIM_API.pex`.
2. Put `ShrineBlessings.esp` next to `build.ps1`, then run
   `.\build.ps1 -ModFolder "<MO2 folder>\mods\Shrine Blessings"`. It checks the server half with
   `pack` (manifest, layout and `php -l`) and copies the ESP, `Scripts\ShrineBlessingsChim.pex` and
   the extension folder. Add `-Zip ShrineBlessings.zip` for a release zip.
3. Start the game. CHIM uploads and enables the extension on connect.

## Develop it without the game

Link the server half in dev mode and edit it in place
([author-kit.md](../../author-kit.md#dev-mode)):

```text
php bin/extensions.php link /mnt/c/<path>/shrine-blessings/SKSE/Plugins/CHIM/Extensions/shrine-blessings
php bin/extensions.php unlink shrine-blessings
```

## Try it

- Pray at a shrine with a follower nearby. The follower comments.
- Ask the follower for a blessing. Confirm it. The blessing is cast and the follower says a line.
- In chevo, open Settings > Server Plugins and press **Open** on Shrine Blessings. The page lists
  the blessings and has the plugin's settings form.
- Load an earlier save and open the page again. Later blessings are gone.
