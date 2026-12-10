# Worked example: `ostim-scenes`

A data-only extension for a scene mod. It runs on both CHIM 4 and CHIM Turbo with no PHP.

- When a scene starts, witnesses learn about it and the partner's mouth is held.
- While it lasts, the partner's prompt shows "Busy in a scene with: the player".
- When it ends, the partner gets a private thought and may comment.
- An NPC can offer the player an embrace in dialogue.

It needs game API level 1 and data API level 1.1, because it uses live state and rules.

## Files

| File | Purpose |
|---|---|
| [extension.json](extension.json) | Manifest |
| [data/events.json](data/events.json) | `scene_started`, `scene_ended` |
| [data/comments.json](data/comments.json) | `after_scene` |
| [data/prompts.json](data/prompts.json) | Etiquette section, and a section shown while the partner is in a scene |
| [data/actions.json](data/actions.json) | `offer_embrace`, dispatched to `OStimScenesChim.OnChimAction` |
| [data/state.json](data/state.json) | `in_scene` |
| [data/rules.json](data/rules.json) | Private thought after a scene; mod event `CHIM_Ext_ostim_scenes_scene_note` at the start |
| [OStimScenesChim.psc](OStimScenesChim.psc) | The author's script. It is compiled into the mod's `Scripts/`, **not** put in the archive. |

## Build the archive

Zip `extension.json` and `data/` at the archive root, and name the file after the id:

```text
ostim-scenes.chimext
  extension.json
  data/events.json
  data/comments.json
  data/prompts.json
  data/actions.json
  data/state.json
  data/rules.json
```

## The mod the player installs

```text
OStim Scenes for CHIM/
  OStimScenesChim.esp
  Scripts/OStimScenesChim.pex
  SKSE/Plugins/CHIM/Extensions/ostim-scenes.chimext
```

## What happens

| Step | CHIM 4 | CHIM Turbo |
|---|---|---|
| First launch | `chim.dll` lists `ostim-scenes` 1.2.0. chevo answers `need`, the archive is uploaded and installed. HUD: "CHIM: 1 extension installed". `CHIM_ExtensionsReady`. | The worker reads the archive and loads it. `CHIM_ExtensionsReady`. |
| Scene starts | Event recorded with its fields. Live state shown. Mouth held. Rule sends `CHIM_Ext_ostim_scenes_scene_note`. | Event `text` remembered by witnesses. Live state shown. Mouth held. Same mod event. |
| Scene ends | Rule adds the partner's private thought. `RequestComment` uses the data-built prompt. | Same. |
| NPC offers an embrace | The model sees `ostim-scenes/offer_embrace`. `chim.dll` calls `OStimScenesChim.OnChimAction`. | Same through `[act:ostim_scenes:offer_embrace]`. |
| Author ships 1.3.0 | New hash, upgrade, enabled. | Read at next launch. |
| Player disables the mod in MO2 | Absent from sync, so disabled. Data kept. `GetExtensionStatus` returns 0. | Not loaded. |

## Adding PHP

To make the after-scene comment depend on relationship history on CHIM 4, add `chevo/src/`, a
`chevo` block and `api.chevo` ([manifest.md](../../manifest.md#chevo-block)). Keep `runs_on` as
both hosts: Turbo ignores `chevo/` and still uses the data prompt.
