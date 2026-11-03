# CHIM SkyUI settings

The optional CHIM page in SkyUI's Mod Configuration Menu uses SkyUI 5.2 SE and MCM Helper. Enable the ESL-flagged `CHIM.esp` together with `CHIM_MCMConfig.pex` and `MCM/Config/CHIM/`.

The page has six settings:

| Setting | Default |
| --- | --- |
| Prisma Chat key | F8 (66) |
| Master Menu key | Unbound; F9 remains Skyrim Quickload |
| Voice Chat key | Unbound |
| Manual AI Activate key | Unbound |
| Theme | CHIM |
| Panel opacity | 100%, adjustable from 85 to 100% |

Changes take effect after quitting Skyrim fully and starting it again. Loading a save does not apply them. MCM Helper writes changed values to `Data/MCM/Settings/CHIM.ini`; the DLL reads that file once and never writes it or `chim.ini`. A present MCM value overrides the matching `chim.ini` value. Missing MCM values retain the INI value and then the built-in default. Invalid values and key collisions use the existing refusal rules, with Chat, Menu, Voice and Manual Activation in that priority order.

The MCM displays its own saved values and defaults. Master Menu > Controls and Settings display the values actually used by the running DLL and their source. Server Url, progressive voice and every Open Mic setting remain in `chim.ini`. The page has no microphone toggle, live key registration, server request or callback into the DLL.

## Registration records

`plugin/CHIM.esp` is an authoritative source asset with only `Skyrim.esm` as a master. It contains one new quest, local FormID `000800`, editor ID `CHIM_MCMQuest`, with Start Game Enabled set and Run Once clear. Its VMAD binds `CHIM_MCMConfig`, which extends MCM Helper's `MCM_ConfigBase`. Reference alias 0, `PlayerAlias`, is forced to `Skyrim.esm:000014` and binds SkyUI's `SKI_PlayerLoadGameAlias` through the quest's VMAD alias entry. No vanilla records, dialogue, scenes or gameplay packages are changed.

The plugin was authored with the typed Mutagen.Bethesda 0.54.4 API in an isolated build tree. An independent SSEEdit 4.0.4 readback resolves both form references, shows exactly one quest and one master, and reports zero record errors. This is record validation; registration on a new or existing game save still needs an in-game check. No SEQ dialogue/scene file is needed for this script-only menu.

## Build and package

Compile `papyrus/Source/CHIM_MCMConfig.psc` with the pinned Bethesda compiler, flags and ordered official MCM Helper/SkyUI declaration imports in a dedicated build tree. Third-party SDK scripts and tools are build inputs only and are never packaged. Keep the compiled PEX outside the source checkout.

The package declaration uses `chim.package_assets/2`. The normal plugin-free package remains available. To include the MCM, request both optional components with their reviewed receipt:

```text
python tools/stage_package.py stage --build-root D:/build/chim4 --with-scripts --with-plugin --optional-receipt optional-receipt.json
```

The tool admits only the two exact `MCM/Config/CHIM/` files, the declared compiled PEX and reviewed `CHIM.esp`. Requesting only the script or only the ESP refuses. User files under `MCM/Settings/` are never staged. Preserve an installed `chim.ini` and any MCM user settings during deployment.

The implementation follows the repository's naming, comments, formatting and ownership rules. Startup file reads are bounded to the existing INI grammar and six known settings. The running input, capture, cancellation and late-result paths are unchanged. Current validation includes the static x64 build, parser probes, JavaScript syntax, JSON schema, Papyrus compilation and independent ESP readback. No game, microphone or heard-voice result is claimed.
