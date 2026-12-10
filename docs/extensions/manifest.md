# Manifest: `extension.json`, schema 1

Status: frozen. Machine-readable form: [extension.schema.json](extension.schema.json).

`extension.json` sits at the root of the `.chimext` archive ([package.md](package.md)). It is the
only manifest and the only place a version is written.

## General rules

- UTF-8 JSON object, at most 64 KiB, at most 16 levels deep.
- **Unknown fields are refused** at every level listed below. A typo makes the extension
  `incompatible` with reason `bad_manifest`.
- Every problem is collected and reported together, not just the first.

## Fields

| Field | Type | Required | Rule |
|---|---|---|---|
| `schema` | integer | yes | Exactly `1`. |
| `id` | string | yes | See [id](#id). |
| `name` | string | yes | 1–100 characters. Display only. |
| `description` | string | no | At most 500 characters. |
| `authors` | array of objects | no | At most 16. Each `{ "name": string (1–100), "email"?: string (≤200), "url"?: string (≤500) }`. |
| `license` | string | no | At most 100 characters, for example an SPDX id. |
| `homepage` | string | no | At most 500 characters, an `http` or `https` URL. |
| `version` | string | yes | See [version](#version). |
| `api` | object | yes | See [api](#api). At least one key. |
| `runs_on` | array of strings | yes | Non-empty, unique, from `"chevo"`, `"turbo"`. |
| `requires` | object | no | See [requires](#requires-and-conflicts). |
| `conflicts` | object | no | `{ "<id>": "<range>" }`. |
| `settings` | object | no | See [settings](#settings). |
| `chevo` | object | if `chevo/` exists | See [chevo block](#chevo-block). |

### `id`

- Regex `^[a-z][a-z0-9]*(-[a-z0-9]+)*$`: lowercase words of letters and digits joined by single
  hyphens, starting with a letter.
- 1–31 characters.
- Never changes for the life of the extension. A new id is a new extension.
- Must equal the archive file name without `.chimext`.
- Reserved: `chim`, `turbo` and `core` are refused. Ids starting with `chim-` are reserved for
  extensions Dwemer Dynamics ships. Hosts do not refuse them, but third-party authors must not
  use them.

Derived names:

| Name | Rule | `ostim-scenes` gives |
|---|---|---|
| Snake form | Hyphens become underscores | `ostim_scenes` |
| Event type / comment id | `ext.<id>.<name>` | `ext.ostim-scenes.scene_started` |
| Declared action id (game) | `<snake>:<name>` | `ostim_scenes:offer_embrace` |
| Declared action name (chevo model) | `<id>/<name>` | `ostim-scenes/offer_embrace` |
| Mod event | `CHIM_Ext_<snake>_<name>` | `CHIM_Ext_ostim_scenes_scene_note` |
| chevo table prefix | `ext_<snake>_` | `ext_ostim_scenes_` |

The 31-character cap keeps the snake form a valid action namespace (1–31 characters) on both
hosts.

### `version`

- SemVer without build metadata: regex `^\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?$`, at most 64 characters.
- Compared part by part as numbers. A pre-release is lower than its release. Pre-release suffixes
  compare as described in [versioning.md](versioning.md#ranges).
- One version covers the whole archive: data, chevo code and Turbo pack.

### `api`

An object with any of these keys. Each value is a [range](versioning.md#ranges).

| Key | Required when | Checked against | Example |
|---|---|---|---|
| `game` | the extension's scripts or DLL call `CHIM_API` | the host's game API, written `1.<level>` | `"^1.0"` |
| `data` | any file in `data/` | the host's data API, written `1.<level>` | `"^1.0"` |
| `chevo` | `chevo/` exists | chevo's `ExtensionApi::VERSION` (1.4.0 when this spec froze) | `"^1.4"` |
| `turbo` | `turbo/pack.json` exists | Turbo's pack format, written `1.0` for format 1 | `"^1.0"` |

- `api.data` must be at least the level of every data file the archive holds
  ([data-layer.md](data-layer.md#levels)). Otherwise the manifest is refused (`bad_manifest`).
- A host that implements a lower level than asked reports `incompatible` with a
  `needs_newer_*` reason, not `bad_manifest`.

### `runs_on`

- `["chevo","turbo"]`: works on both hosts.
- `["chevo"]`: useless without its PHP. CHIM Turbo reports status 4 (`incompatible`, reason
  `wrong_host`).
- `["turbo"]`: CHIM 4 reports status 4, reason `wrong_host`, and never asks for the archive.

### `requires` and `conflicts`

| Field | Type | Rule |
|---|---|---|
| `requires.extensions` | object | `{ "<id>": "<range>" }`. Each id must be enabled at a version in the range. At most 16. Not its own id. |
| `requires.plugins` | array of strings | Game plugin file names that must be in the active load order, for example `"OStim.esp"`. Matched case-insensitively. 1–64 characters each, ending in `.esp`, `.esm` or `.esl`. At most 32. |
| `requires.skse` | array of strings | SKSE plugin names (as SKSE reports them, not DLL file names). Present when SKSE reports a version above 0 for that name. 1–64 characters each. At most 16. |
| `conflicts` | object | `{ "<id>": "<range>" }`. While a listed id is enabled at a version in the range, this extension stays `incompatible` (reason `conflict`). At most 16. |

The game checks `requires.plugins` and `requires.skse`, because only the game knows them
([sync.md](sync.md#3-request)). A miss gives status 6 (`missing_plugin`).

### `settings`

An object mapping a setting key to a declaration. At most 32 keys.

- Key regex: `^[a-z][a-z0-9_]{0,63}$`.

| Declaration field | Type | Required | Rule |
|---|---|---|---|
| `type` | string | yes | `string`, `text`, `integer`, `number`, `boolean`, `enum`, `llm_connector`, `tts_connector` |
| `default` | by type | yes | Must match the type. Connector types take an integer ≥ 0 (0 = none). `enum` must be one of `options`. |
| `label` | string | no | At most 100 characters. |
| `description` | string | no | At most 500 characters. |
| `options` | array of strings | for `enum` | 1–32 unique strings, 1–64 characters each. |
| `per_profile` | boolean | no | chevo only: the value can differ per NPC profile. |
| `per_npc` | boolean | no | chevo only: the value can differ per NPC. |

Host support:

- **chevo** supports every type, as its extension settings do today.
- **CHIM Turbo** shows `boolean`, `enum`, `integer`, `number` and `string`. It uses the
  default for `text`, `llm_connector` and `tts_connector`, and ignores `per_profile` and
  `per_npc`.

Required settings:

- Each event type in `data/events.json` needs a boolean setting `include_<name>`. It turns that
  event type on or off.
- A `setting` named in `data/prompts.json` must be a declared boolean setting.

### chevo block

Present only when the archive has `chevo/`. It holds chevo's existing code fields. Each field means
what it means in chevo's flat manifest today, except where noted.

| Field | Type | Required | Rule |
|---|---|---|---|
| `entry` | string | yes | Fully qualified PHP class implementing chevo's `ExtensionInterface`. At most 255 characters. Must sit under an `autoload` prefix. |
| `autoload` | object | yes | Exactly `{ "psr-4": { "<Vendor>\\<Name>\\": "chevo/src/" } }`. Prefixes end with `\` and must not start with `Chevo\`. **Paths are relative to the archive root and must start with `chevo/`.** |
| `hooks` | array of strings | no | Hook names from chevo's `Hooks::KINDS`. |
| `provides` | object | no | chevo's `provides` keys: `workers`, `context_sections`, `response_fields`, `actions`, `editable_entities`, `entities`, `routes`, `prompt_templates`, `llm_drivers`, `tts_drivers`, and from chevo API 1.6 `pages`. **`context_event_types` is refused here**: chevo derives it from `data/events.json`. |
| `permissions` | array of strings | no | From chevo's `ExtensionApi::PERMISSIONS`: `llm.call`, `tts.call`, `storage.tables`, `npc.extensions_data`, `http.routes`, `http.outbound`. |
| `php` | string | no | Range against the server's PHP version. |

- Migrations live in `chevo/migrations/` with chevo's existing naming
  (`NNNN_name.sql`, optional `NNNN_name.down.sql`) and table prefix rule (`ext_<snake>_`).
- chevo's flat field `event_types` is **not** allowed in schema 1. Use `data/events.json`.

## chevo flat manifests stay valid

A folder in chevo's `extensions/<id>/extension.json` without a `schema` field keeps today's flat
shape and rules. chevo's manifest reader picks the shape by the presence of `schema`:

| `schema` | Shape |
|---|---|
| absent | Flat (today). `api` is a string range against `ExtensionApi::VERSION`. |
| `1` | This document. The `chevo` block and root identity fields fill the same internal manifest. |
| other | Refused, `bad_manifest`. |

Only archives use schema 1. A hand-copied folder may also use it.

## Example

The full worked example is [examples/ostim-scenes/extension.json](examples/ostim-scenes/extension.json).
A manifest with PHP adds:

```json
{
  "api": { "game": "^1.0", "data": "^1.0", "chevo": "^1.4" },
  "chevo": {
    "entry": "OstimScenes\\OstimScenes",
    "autoload": { "psr-4": { "OstimScenes\\": "chevo/src/" } },
    "hooks": ["dialogue.extension_comment"],
    "permissions": ["npc.extensions_data"]
  }
}
```
