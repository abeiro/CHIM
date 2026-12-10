# Data layer: `data/`, data API 1

Status: frozen. Both hosts read this layer. Neither host needs PHP to honour it.

The data layer declares things and reacts to them with **literal text and fixed outcomes**.
Anything that has to compute, query, store or call a model belongs in `chevo/` PHP and runs only on
CHIM 4.

- **chevo** implements the data layer in core, as a built-in adapter. It turns each enabled
  extension's `data/` files into the same hook handlers a PHP extension would register. An
  extension may have both layers, and both apply.
- **CHIM Turbo** translates the files into its existing catalog types.

## Levels

The data API is versioned `1.<level>` ([versioning.md](versioning.md)). Each file belongs to one
level. `api.data` in the manifest must be at least the highest level of any file the archive holds.

| Level | Files and fields | Planned build phase |
|---|---|---|
| 1.0 | `events.json`, `comments.json`, `prompts.json` (without `when_state`), `actions.json` | 1 |
| 1.1 | `rules.json`, `state.json`, `prompts.json` field `when_state`, `content/lore.json`, `content/actors.json` | 2–3 |
| later | `lang/` translations, rules on core events, `idle_topics` | not frozen |

`data/lang/` is reserved. A host at level 1.0 or 1.1 ignores it.

## Common rules

- Each file is a JSON array of objects. An empty array is the same as a missing file.
- Unknown fields are refused (`failed`, reason `bad_data`). The error names the file, the index and
  the field.
- **Names** (`name` fields): regex `^[a-z][a-z0-9_]{0,31}$`, unique within the file. Action names
  are 1–31 characters: `^[a-z][a-z0-9_]{0,30}$`.
- **Literal text only.** No templates, no `{placeholders}`, no includes, no credentials. Text is
  shown as written. Structured values travel as labelled fields, never spliced into text.
- **Byte limits** count UTF-8 bytes. **Character limits** count Unicode code points.
- Total size of all `data/` files: at most 512 KiB uncompressed.

## `events.json` (1.0)

Context event types. The full type is `ext.<id>.<name>`. Same rules as chevo's `event_types`
today.

```json
[{
  "name": "scene_started",
  "description": "The player and an NPC started a private scene.",
  "fields": {
    "scene": { "type": "string", "description": "Scene name." },
    "intensity": { "type": "integer", "required": false }
  },
  "roles": ["partner"],
  "visible_to_npcs": true,
  "lifetime_hours": 24
}]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `name` | string | yes | Name rule. |
| `description` | string | yes | 1–500 characters. |
| `fields` | object | no | At most 16. Key: name rule, not `text`. Value: `{type, required?, description?, options?}`. |
| `fields.*.type` | string | yes | `string`, `integer`, `number`, `boolean`, `enum` |
| `fields.*.required` | boolean | no | Default `false`. |
| `fields.*.description` | string | no | At most 300 characters. |
| `fields.*.options` | array | for `enum` | 1–32 strings, 1–64 characters each. |
| `roles` | array | no | At most 8. Each `^[a-z][a-z_]{0,31}$`. |
| `visible_to_npcs` | boolean | no | Default `true`. |
| `lifetime_hours` | number | no | Above 0 and at most chevo's `EventTypeDefinition::MAX_LIFETIME_HOURS`. |

- At most **16** event types.
- `text` is always present and never declared. Every event carries `text`, 1–512 bytes, the line
  the prompt shows.
- The manifest must declare a boolean setting `include_<name>` for each type. When it is `false`,
  the host drops events of that type.
- **chevo:** records the event as it records `event_types` events today.
- **Turbo:** accepts only declared types and keeps `text` as a world observation. Other fields are
  validated, then dropped.

## `comments.json` (1.0)

Prompts for `CHIM_API.RequestComment`. The comment id is `ext.<id>.<name>`.

```json
[{
  "name": "after_scene",
  "instruction": "React briefly and in character to what just happened with the player.",
  "situation": "A private moment with the player has just ended.",
  "max_words": 25,
  "details": ["scene", "mood"]
}]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `name` | string | yes | Name rule. |
| `instruction` | string | yes | 1–600 bytes. What the NPC should do. |
| `situation` | string | no | At most 400 bytes. What just happened. |
| `max_words` | integer | no | 1–60. Default 25. |
| `details` | array | no | At most 8 names (name rule). Only these keys of `detailsJson` reach the model, as labelled lines `<key>: <value>`. Others are dropped. |

- At most **16** comments.
- **chevo:** the adapter answers `dialogue.extension_comment` for the id with
  `withPrompt(instruction, situation, max_words)` and the allowed details. A PHP filter on the same
  hook runs after the adapter and may change or skip it.
- **Turbo:** builds its comment prompt from `instruction`, `situation` and the labelled details.
  The 600 + 400 byte caps keep the result inside Turbo's 1,024-byte prompt.

## `prompts.json` (1.0)

Static prompt sections.

```json
[{
  "id": "etiquette",
  "text": "Do not describe intimate scenes explicitly; refer to them discreetly.",
  "applies_to": "speaker",
  "setting": "include_etiquette"
}]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `id` | string | yes | Name rule. |
| `text` | string | yes | 1–1,024 bytes. |
| `applies_to` | string | yes | `speaker`: the speaking NPC's prompt. `listeners`: prompts of NPCs who hear the line. `all`: both. |
| `setting` | string | no | A declared boolean setting. The section is included only while it is `true`. |
| `when_state` | string | no (1.1) | A key from `state.json`. The section is included only while the speaker has that live state. |

- At most **16** sections.
- Sections are placed after the host's own character sections, ordered by extension id, then file
  order. Authors cannot choose another place in 1.x.
- **chevo:** a static section provider. **Turbo:** maps to `sections` with `access: "public"`.

## `actions.json` (1.0)

Declared actions. The host offers them without any `RegisterAction` call and runs them by calling
the author's script.

```json
[{
  "name": "offer_embrace",
  "kind": "dialogue",
  "description": "Offer the player an embrace.",
  "targets": ["living_actor"],
  "item": "forbidden",
  "value": { "min": 0, "max": 0, "whole": true },
  "harmful": false,
  "dispatch": { "script": "OStimScenesChim", "function": "OnChimAction" }
}]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `name` | string | yes | `^[a-z][a-z0-9_]{0,30}$`. The game id is `<snake>:<name>`. |
| `kind` | string | yes | `dialogue` (an NPC may choose it while talking), `interact` (the player may choose it from Interact), `both`. |
| `description` | string | yes | 1–240 bytes. Shown to the model or the player. |
| `targets` | array | yes | Non-empty, unique, from `living_actor`, `dead_actor`, `object`. Same meaning as `targetFlags` 1, 2, 4. `dialogue` and `both` need `living_actor`. |
| `item` | string | no | `optional`, `required`, `forbidden`. Default `forbidden`. `dialogue` and `both` cannot use `required`. |
| `value` | object | no | `{min, max, whole}`. Numbers within ±1,000,000, `min` ≤ `max`. Default `{0, 0, true}`. |
| `harmful` | boolean | no | Default `false`. `true` marks it hostile, with the same meaning as `SetActionHarmful` (game level 1). A host without harmful support ignores it. |
| `dispatch.script` | string | yes | Papyrus script name, 1–64 characters, `^[A-Za-z_][A-Za-z0-9_]*$`. |
| `dispatch.function` | string | yes | A Global function with the dispatch signature below. Same name rule. |

- At most **16** declared actions per extension.
- Declared and dynamic actions share one id space. A dynamic `RegisterAction` with a declared id
  returns -7 (owned by another handler).
- Dispatch signature, fixed for game API 1:

```papyrus
Function OnChimAction(String requestId, String actionId, Actor akActor, ObjectReference akTarget, Form akItem, Float afValue) Global
```

| Argument | Value |
|---|---|
| `requestId` | Opaque, at most 64 bytes. Pass it to `CHIM_API.CompleteRequest`. |
| `actionId` | `<snake>:<name>`, lowercase. |
| `akActor` | The NPC who acts for `dialogue`, the player for `interact`. |
| `akTarget` | The chosen target, or `None`. |
| `akItem` | The chosen base item, or `None`. |
| `afValue` | The chosen value, rounded when `whole`. |

- The host calls the function with `DispatchStaticCall` on the game thread. The script must call
  `CHIM_API.CompleteRequest` within **15 seconds** of unpaused game time. After that the outcome is
  `expired`.
- One declared action runs at a time per host. At most 10 start per minute.
- **chevo:** offers dialogue actions to the model as `<id>/<name>`. When the model picks one, chevo
  sends the existing `dialogue.action` with `result.action: "plugin_action"` and
  `plugin_action: {"id": "<snake>:<name>", "rev": 0, "target_rid": ..., "value": ...}`. Revision
  `0` marks a declared action. The plugin reports the outcome on the existing action receipt.
- **Turbo:** offers them through its `[act:<snake>:<name>]` path.

## `rules.json` (1.1)

Small reactions to the extension's own events.

```json
[{
  "on": "ext.ostim-scenes.scene_ended",
  "match": { "scene": "embrace" },
  "then": "private_thought",
  "to_role": "partner",
  "text": "That was a moment I will remember."
}]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `on` | string | yes | `ext.<id>.<name>` of an event in this extension's `events.json`. |
| `match` | object | no | `{field: literal}`. Each field is a declared field of that event. Literal equality, strings case-sensitive. All must match. |
| `then` | string | yes | `private_thought`, `narration`, `notify`, `mod_event` |
| `text` | string | for `private_thought`, `narration`, `notify` | 1–512 bytes. For `notify`, at most 160 characters. |
| `to_role` | string | for `private_thought` | A role declared by that event. |
| `mod_event` | string | for `mod_event` | Name rule. Sends `CHIM_Ext_<snake>_<mod_event>`. |

Outcomes:

| `then` | Effect |
|---|---|
| `private_thought` | Each actor in `to_role` remembers `text` privately. |
| `narration` | Every witness of the event gets `text` as a narration note. |
| `notify` | One HUD notification with `text` ([push.md](push.md)). |
| `mod_event` | Sends the mod event to the extension's own scripts and C++ listeners. `strArg` is a JSON object with the event's `text` and declared fields. `numArg` is 0. |

- At most **32** rules. One outcome per rule. An outcome never fires another rule.
- Rules on core events (location, combat, death) are a later level.
- **chevo:** a small engine on `game.event.recorded`. **Turbo:** maps to its triggers plus the
  two new outcomes `notify` and `mod_event`. A rule still never changes the game itself; only the
  author's script can.

## `state.json` (1.1)

Live-state keys for `CHIM_API.SetActorState`. Live state is not history: the prompt shows it only
while it is fresh.

```json
[{ "key": "in_scene", "label": "Busy in a scene with", "applies_to": "actor", "ttl_max_seconds": 600 }]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `key` | string | yes | Name rule. |
| `label` | string | yes | 1–64 characters. Shown before the value. |
| `applies_to` | string | yes | `actor` (any NPC) or `player`. |
| `ttl_max_seconds` | integer | yes | 1–3,600. A longer TTL in a call is cut to this. |

- At most **16** keys.
- The value set by a call is a JSON object with `text`, 1–160 characters. The prompt shows
  `<label>: <text>`. That fits chevo's 160-character custom-state cap.
- A key not declared here is refused by `SetActorState`.

## `content/lore.json` (1.1)

```json
[{ "id": "embrace_custom", "title": "Embraces in Skyrim", "text": "...", "aliases": ["hug"], "access": "public" }]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `id` | string | yes | 1–48 characters, `^[a-z0-9][a-z0-9_.-]*$`. Unique in the file. |
| `title` | string | yes | 1–120 characters. |
| `text` | string | yes | 1–1,024 bytes. |
| `aliases` | array | no | At most 12 strings, 1–64 characters each. |
| `access` | string | no | `public` (default) or `private`. Private lore follows each host's private-content rules. |

At most **256** entries.

## `content/actors.json` (1.1)

```json
[{ "plugin": "MyMod.esp", "local_hex": "000D62", "bio": "...", "speech_style": "...",
   "form_of_address": "friend", "reply_language": "English" }]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `plugin` | string | yes | Plugin file name that owns the NPC base record. |
| `local_hex` | string | yes | The FormID inside that plugin with load-order digits removed: 1–6 hex digits (1–3 for a light plugin). |
| `bio` | string | no | At most 1,024 bytes. |
| `speech_style` | string | no | At most 256 bytes. |
| `form_of_address` | string | no | At most 64 characters. |
| `reply_language` | string | no | At most 32 characters. |

At least one of the optional fields must be present. At most **512** entries.

## Owned content

Every row a host imports from `content/` carries the extension id and version.

- Removing the extension in chevo with "Remove and delete data" retracts its rows.
- An upgrade replaces the rows of the old version.
- Imported rows never overwrite a profile or bio the player edited.
- Turbo keeps its provenance receipts `{pack, revision, definition}` with the extension id as
  `pack`.

## `turbo/pack.json`

A native Turbo content pack, format 1, as Turbo documents it. Two extra rules:

- Its `pack` id must equal the extension `id`.
- It is loaded as if it were a file in `CHIMTurbo/content/`, and counts against Turbo's limits for
  extensions, not for legacy packs.
