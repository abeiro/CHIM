# Manifest: `extension.json`

Status: the manifest chevo reads today (`ManifestReader`, extension API 1.4.0), plus the new fields
this spec adds. Each field is marked **built** or **planned (step N)**. Machine-readable form:
[extension.schema.json](extension.schema.json).

## General rules (built)

- One UTF-8 JSON object, at most 64 KiB, in `extension.json` at the folder root.
- **Unknown fields are refused** at every level that has a fixed field list. Every problem is
  reported together, so one pass fixes them all.
- A refused manifest makes the extension `invalid` in chevo, shown as `failed` with reason
  `bad_manifest` in game ([sync.md](sync.md#states)).

## Fields

| Field | Type | Required | Status | Rule |
|---|---|---|---|---|
| `$schema` | string | no | planned (step 2) | Any text. Ignored by chevo. Lets editors find [extension.schema.json](extension.schema.json). |
| `id` | string | yes | built | See [id](#id). |
| `name` | string | yes | built | 1–100 characters. |
| `version` | string | yes | built | SemVer, at most 64 characters, for example `1.2.0`. |
| `description` | string | no | built | At most 500 characters. |
| `authors` | array | no | built | A list. Each entry `{"name", "email"?, "url"?}` by convention. |
| `license` | string | no | built | At most 100 characters. |
| `homepage` | string | no | built | At most 500 characters. |
| `api` | string | yes | built | A [range](versioning.md#ranges) against chevo's `ExtensionApi::VERSION`, for example `^1.4`. |
| `php` | string | no | built | A range against the server's PHP version. |
| `requires` | object | no | built; `plugins` and `skse` planned (step 1) | See [requires](#requires-and-conflicts). |
| `conflicts` | object | no | built | `{"<id>": "<range>"}`. |
| `entry` | string | yes | built | Fully qualified class implementing `ExtensionInterface`, inside an `autoload` namespace. At most 255 characters. |
| `autoload` | object | yes | built | Exactly `{"psr-4": {"Vendor\\Name\\": "src/"}}`. Prefixes end with `\`. `Chevo\` is reserved. Folders must exist inside the extension. |
| `hooks` | array of strings | no | built | Every hook the extension uses ([server-api.md](server-api.md#hooks)). Using an unlisted hook stops the extension. |
| `provides` | object | no | built | See [provides](#provides). |
| `permissions` | array of strings | no | built | See [permissions](#permissions). |
| `settings` | object | no | built | See [settings](#settings). |
| `event_types` | object | no | built (API 1.1) | See [event types](#event-types). |
| `actions` | object | no | planned (step 3) | See [actions](#actions). |
| `pages` | array | no | planned (step 2) | See [pages](#pages). |

### `id`

- Lowercase words of letters and digits joined by single hyphens, starting with a letter:
  `^[a-z][a-z0-9]*(-[a-z0-9]+)*$`. At most 64 characters.
- Equals the folder name.
- `plugins` and `skse` are refused as ids from step 1, because they are reserved keys in
  `requires`.

Derived names:

| Name | Rule | `shrine-blessings` gives |
|---|---|---|
| Snake form | Hyphens become underscores | `shrine_blessings` |
| Table prefix (recommended) | `ext_<snake>_` | `ext_shrine_blessings_` |
| Event type | `ext.<id>.<name>` | `ext.shrine-blessings.prayed` |
| Action id (server) | `<id>/<WireName>` | `shrine-blessings/GrantBlessing` |
| Route | `/api/v1/ext/<id>/<path>` | `/api/v1/ext/shrine-blessings/blessings` |
| Page | `/ui/ext/<id>/<page>` | `/ui/ext/shrine-blessings/blessings` |
| Mod event | `CHIM_Ext_<snake>_<name>` | `CHIM_Ext_shrine_blessings_blessed` |

### `requires` and `conflicts`

| Key | Type | Status | Rule |
|---|---|---|---|
| `requires.<id>` | string | built | Another extension that must be enabled at a version in the range. It loads first. |
| `requires.plugins` | array of strings | planned (step 1) | Game plugin files that must be active, for example `"OStim.esp"`. Matched without case. Each ends in `.esp`, `.esm` or `.esl`. At most 32. |
| `requires.skse` | array of strings | planned (step 1) | SKSE plugin names as SKSE reports them (not DLL file names). At most 16. |
| `conflicts.<id>` | string | built | While that extension is enabled at a version in the range, this one cannot be enabled. |

Only the game knows its plugins, so the game checks `requires.plugins` and `requires.skse` during
the scan. A miss gives state `missing_plugin`, and the extension is not uploaded.

### `provides`

Lists that tell chevo what the extension registers. Registering something not listed stops the
extension.

| Key | Status | Rule |
|---|---|---|
| `context_sections` | built | Section names, lowercase snake_case. |
| `response_fields` | built | Extra reply fields added by `dialogue.response.schema`. |
| `actions` | built (API 1.2) | Action wire names, `^[A-Za-z][A-Za-z0-9_]{0,63}$`. At most 64 from step 3. |
| `routes` | built | `"METHOD path"`, for example `"GET blessings/{id}"`. Needs `http.routes`. |
| `workers` | built | Worker names, lowercase words joined by hyphens. |
| `entities` | built | Doctrine entity classes. Needs `storage.tables`. |
| `context_event_types` | built (API 1.1) | Must list every name in `event_types`. |
| `llm_drivers`, `tts_drivers`, `prompt_templates`, `editable_entities` | accepted but unused today; **refused from step 2** | Nothing reads them. TTS and STT drivers from extensions are a later item. |

### `permissions`

From `ExtensionApi::PERMISSIONS`: `llm.call`, `tts.call`, `storage.tables`, `npc.extensions_data`,
`http.routes`, `http.outbound`.

- Permissions are labels shown on the Extensions page. They are not a sandbox.
- chevo checks `npc.extensions_data` for `npcData()`, `storage.tables` for `database()` and
  `http.routes` for routes (built). From step 2 it also checks `llm.call` for `llm()`.

### `settings`

An object of setting name to declaration (built). Names are `^[a-z][a-z0-9_]{0,63}$`.

| Field | Status | Rule |
|---|---|---|
| `type` | built | `string`, `text`, `integer`, `number`, `boolean`, `enum`, `llm_connector`, `tts_connector` |
| `default` | built | Matches the type. Connector types take a connector id, 0 for none. |
| `label`, `description` | built | Shown in the settings dialog. |
| `options` | built | For `enum`: the allowed strings. |
| `per_npc` | accepted today but ignored; **wired in step 2** | The value can be overridden per NPC. Read it with `setting(name, characterId)`. |
| `per_profile` | accepted today but ignored; **refused from step 2** | Deferred. No add-on needs it. |

From step 2 the settings dialog shows connector settings as a picker of the user's connectors
([ui-pages.md](ui-pages.md#settings-dialog)).

### Event types

Built in API 1.1. Each entry declares a context event type the game may send as
`ext.<id>.<name>` ([core-events.md](core-events.md#extension-event-types)).

```json
"event_types": {
  "prayed": {
    "description": "The player prayed at a shrine.",
    "fields": {
      "deity": {"type": "string", "description": "The god of the shrine."}
    },
    "roles": ["worshipper"],
    "visible_to_npcs": true,
    "lifetime_hours": 48
  }
}
```

| Rule | Value |
|---|---|
| Name | `^[a-z][a-z0-9_]{0,31}$` |
| Types per extension | At most 16 |
| `description` | Required, at most 500 characters |
| `fields` | At most 16. Types `string`, `integer`, `number`, `boolean`, `enum`. `text` is always there and is not declared. |
| `roles` | At most 8, `^[a-z][a-z_]{0,31}$` |
| `lifetime_hours` | Above 0, at most 744 |
| Switch setting | Each type needs a boolean setting `include_<name>` |
| Listing | Each name must also be in `provides.context_event_types` |

### Actions

Planned (step 3). Extra behaviour for the actions listed in `provides.actions`. Each key must be a
listed wire name. The action's description and arguments still come from its PHP provider
([server-api.md](server-api.md#actions)).

```json
"actions": {
  "GrantBlessing": {
    "cooldown_seconds": 600,
    "available_to": ["follower", "npc"],
    "confirmation": "prisma_action",
    "game": {"script": "ShrineBlessingsChim"}
  }
}
```

| Field | Type | Default | Rule |
|---|---|---|---|
| `cooldown_seconds` | integer | 0 | 0–86,400. Real seconds per acting NPC. During the cooldown the action is not offered to that NPC. |
| `available_to` | array | `["npc", "follower"]` | Who may be offered it: `npc` (not following the player), `follower`, `narrator`. Unique, at least one. |
| `confirmation` | string | `none` | `none`, or `prisma_action`: the player sees Allow and Cancel in game before it runs. Same flow as core actions. |
| `game.script` | string | none | A Papyrus script with a global `OnChimAction` function ([game-api.md](game-api.md#actions-run-in-game)). When set, the action runs in game after the server handler. |

An extension may declare at most 64 actions.

### Pages

Planned (step 2). Pages in chevo's web UI ([ui-pages.md](ui-pages.md)).

```json
"pages": [
  {"id": "blessings", "title": "Blessings", "template": "blessings.twig", "icon": "✨"}
]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `id` | string | yes | `^[a-z][a-z0-9-]{0,31}$`, unique in the extension. The URL is `/ui/ext/<id>/<page id>`. |
| `title` | string | yes | 1–60 characters. Shown in the Settings menu's Plugins section. |
| `template` | string | yes | A Twig file path inside `ui/`. |
| `icon` | string | no | One emoji, as chevo's menus use. Default `🧩`. |
| `in_game` | boolean | no | Later: lists the page in the in-game browser. Accepted and ignored in step 2. |

At most 8 pages per extension.

## Example

The full sample manifest is
[examples/shrine-blessings/.../extension.json](examples/shrine-blessings/SKSE/Plugins/CHIM/Extensions/shrine-blessings/extension.json).
The bundled chevo extension `extensions/time-awareness/extension.json` is a small built example.
