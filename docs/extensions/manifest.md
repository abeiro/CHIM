# Manifest: `extension.json`

Status: the manifest chevo reads today (`ManifestReader`, extension API 1.15.0). Each field is marked
**built** with the API version that added it. Machine-readable form:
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
| `$schema` | string | no | built (API 1.5, step 2) | Any text. Ignored by chevo. Lets editors find [extension.schema.json](extension.schema.json). Use `https://raw.githubusercontent.com/abeiro/CHIM_4/unstable/docs/extensions/extension.schema.json`, as the scaffold does (while the repo is private, see [author-kit.md](author-kit.md#schema-while-private)). |
| `id` | string | yes | built | See [id](#id). |
| `name` | string | yes | built | 1–100 characters. |
| `version` | string | yes | built | SemVer, at most 64 characters, for example `1.2.0`. |
| `description` | string | no | built | At most 500 characters. |
| `authors` | array | no | built | A list. Each entry `{"name", "email"?, "url"?}` by convention. |
| `license` | string | no | built | At most 100 characters. |
| `homepage` | string | no | built | At most 500 characters. Your GitHub repository, exactly `https://github.com/<owner>/<repo>`, gives the card a green **Download** button (its releases page), `Latest <tag>` and an **Update available** badge, and marks the plugin browser entry as installed ([Publish your plugin](author-kit.md#publish-your-plugin)). |
| `image` | string | no | built (1.9.1) | A picture shown on Server Plugins: a `.png`, `.jpg`, `.jpeg`, `.webp` or `.gif` file under `assets/`, at most 1 MiB, inside the extension folder. Served at `/api/v1/extensions/<id>/image`. Needs `"api": "^1.9.1"`. |
| `api` | string | yes | built | A [range](versioning.md#ranges) against chevo's `ExtensionApi::VERSION`, for example `^1.14.0`. Use the lowest version whose features you use ([versioning.md](versioning.md#chevo-api-versions)). `bin/extensions.php new` writes the running server's `^<major>.<minor>.0`. |
| `php` | string | no | built | A range against the server's PHP version. |
| `requires` | object | no | built; `plugins` and `skse` built (step 1) | See [requires](#requires-suggests-and-conflicts). |
| `suggests` | object | no | built (API 1.14) | `{"<id>": "<range>"}`: optional extensions. See [suggests](#requires-suggests-and-conflicts). |
| `conflicts` | object | no | built | `{"<id>": "<range>"}`. |
| `entry` | string | yes | built | Fully qualified class implementing `ExtensionInterface`, inside an `autoload` namespace. At most 255 characters. |
| `autoload` | object | yes | built | Exactly `{"psr-4": {"Vendor\\Name\\": "src/"}}`. Prefixes end with `\`. `Chevo\` is reserved. Folders must exist inside the extension. |
| `hooks` | array of strings | no | built | Every hook the extension uses ([server-api.md](server-api.md#hooks)). Using an unlisted hook stops the extension. List only hooks you register: a listed hook acts even with no handler, and `pack` and `link` warn about it (API 1.10, [author-kit.md](author-kit.md#hook-warnings)). |
| `provides` | object | no | built | See [provides](#provides). |
| `permissions` | array of strings | no | optional and ignored (API 1.10) | Leave it out. See [permissions](#permissions). |
| `settings` | object | no | built | See [settings](#settings). |
| `event_types` | object | no | built (API 1.1) | See [event types](#event-types). |
| `actions` | object | no | built (API 1.6, step 3) | See [actions](#actions). |
| `pages` | array | no | built (API 1.5, step 2) | See [pages](#pages). |
| `workers` | object | no | built (API 1.8.0) | See [workers](#workers). |
| `content` | object | no | built (API 1.8.0 `lore`, 1.8.1 `bios`) | See [content](#content). |
| `web` | string | no | built (API 1.9.0) | See [web](#web). |

### `id`

- Lowercase words of letters and digits joined by single hyphens, starting with a letter:
  `^[a-z][a-z0-9]*(-[a-z0-9]+)*$`. At most 64 characters.
- Equals the folder name.
- `plugins`, `skse`, `sync`, `upload` and `scan` are refused as ids (built, step 1): the first two
  are reserved keys in `requires`, the others are route names.

Derived names:

| Name | Rule | `shrine-blessings` gives |
|---|---|---|
| Snake form | Hyphens become underscores | `shrine_blessings` |
| Table prefix (recommended) | `ext_<snake>_` | `ext_shrine_blessings_` |
| Event type | `ext.<id>.<name>` | `ext.shrine-blessings.prayed` |
| Action id (server) | `<id>/<WireName>` | `shrine-blessings/GrantBlessing` |
| Route | `/api/v1/ext/<id>/<path>` | `/api/v1/ext/shrine-blessings/blessings` |
| Page | `/ui/ext/<id>/<page>` | `/ui/ext/shrine-blessings/blessings` |
| Web folder (API 1.9) | `/ui/ext/<id>/web/<path>` | `/ui/ext/shrine-blessings/web/index.php` |
| Mod event | `CHIM_Ext_<snake>_<name>` | `CHIM_Ext_shrine_blessings_blessed` |

### `requires`, `suggests` and `conflicts`

| Key | Type | Status | Rule |
|---|---|---|---|
| `requires.<id>` | string | built | Another extension that must be enabled at a version in the range. It loads first. Needed to use its [services](#provides) (API 1.8.0). |
| `requires.plugins` | array of strings | built (step 1) | Game plugin files that must be active, for example `"OStim.esp"`. Matched without case. Each ends in `.esp`, `.esm` or `.esl`. At most 32. |
| `requires.skse` | array of strings | built (step 1) | SKSE plugin names as SKSE reports them (not DLL file names). At most 16. |
| `suggests.<id>` | string | built (API 1.14) | An optional extension. Its absence, being switched off or being outside the range never blocks installing or enabling this one, and switching it off is never refused because this one suggests it. When it is enabled, this one loads after it. `service()` returns its service, or null when it is missing ([server-api.md](server-api.md#services-between-extensions)). An id may not be in both `requires` and `suggests`. Older servers refuse the key, so use `"api": "^1.14.0"`. |
| `conflicts.<id>` | string | built | While that extension is enabled at a version in the range, this one cannot be enabled. |

Only the game knows its plugins, so the game checks `requires.plugins` and `requires.skse` during
the scan. A miss gives state `missing_plugin`, and the extension is not uploaded.

### `provides`

Lists that tell chevo what the extension registers. Registering something not listed stops the
extension.

Since API 1.10 three lists are optional. Leave them out and chevo takes them from the keys of their
detailed object:

| List | Taken from |
|---|---|
| `context_event_types` | [`event_types`](#event-types) |
| `actions` | [`actions`](#actions) |
| `workers` | [`workers`](#workers) |

A list you do give keeps the old rules, so older manifests keep loading: `context_event_types` must
list exactly the `event_types` names, and every `actions` or `workers` key must be in its list. An
action or worker with no detailed entry still needs its `provides` list, or an empty entry such as
`"MyAction": {}`.

| Key | Status | Rule |
|---|---|---|
| `context_sections` | built | Section names, lowercase snake_case. |
| `response_fields` | ignored (API 1.10) | Accepted, but nothing reads it. `withField()` in `dialogue.response.schema` works without it. Leave it out. |
| `actions` | built (API 1.2); optional (API 1.10) | Action wire names, `^[A-Za-z][A-Za-z0-9_]{0,63}$`. At most 64 (API 1.6). |
| `routes` | built | `"METHOD path"`, for example `"GET blessings/{id}"`. Always listed: routes have no detailed object. |
| `workers` | built; optional (API 1.10) | Worker names, lowercase words joined by hyphens. |
| `entities` | built | Doctrine entity classes. |
| `context_event_types` | built (API 1.1); optional (API 1.10) | When given, must list exactly the names in `event_types`. |
| `services` | built (API 1.8.0) | Service names offered with `$registrar->service()`, lowercase snake_case `^[a-z][a-z0-9_]{0,63}$`. Others get them with `context()->service(<id>, <name>)` ([server-api.md](server-api.md#services-between-extensions)). |
| `llm_drivers`, `tts_drivers`, `prompt_templates`, `editable_entities` | **refused** (built, API 1.5) | Nothing reads them. TTS and STT drivers from extensions are a later item. |

### `permissions`

Optional and ignored since API 1.10. Plugins are trusted, so no service, route or table needs a
permission. Leave the key out.

- Older manifests that list permissions still load.
- A list may name only `llm.call`, `tts.call`, `storage.tables`, `npc.extensions_data`,
  `http.routes` and `http.outbound`. Any other name is refused as a likely typo.
- Before 1.10, chevo threw `\LogicException` when a service ran without its permission. A plugin
  that must also run on chevo older than 1.10 keeps its list.

### `settings`

An object of setting name to declaration (built). Names are `^[a-z][a-z0-9_]{0,63}$`.

| Field | Status | Rule |
|---|---|---|
| `type` | built | `string`, `text`, `integer`, `number`, `boolean`, `enum`, `llm_connector`, `tts_connector`; `secret` (API 1.14, [below](#secret-settings)) |
| `default` | built | Matches the type. Connector types take a connector id, 0 for none. |
| `label`, `description` | built | Shown in the settings form on the plugin's page. |
| `options` | built | For `enum`: the allowed strings. |
| `per_npc` | built (API 1.5, step 2) | The value can be overridden per NPC. Read it with `setting(name, characterId)`. |
| `per_profile` | **refused** (built, API 1.5) | Deferred. No add-on needs it. |

Users change settings on the plugin's own page. Include chevo's settings form there (built, API
1.9.2, [ui-pages.md](ui-pages.md#settings-form)); it shows connector settings as a picker of the
user's connectors.

#### Secret settings

Built (API 1.14, capability `secret_settings`). For an API key or a token:

```json
"settings": {"api_key": {"type": "secret", "default": "", "label": "API key"}}
```

- The default must be `""`, and a secret cannot be `per_npc`.
- Your PHP reads it with `context()->setting('api_key')`.
- It never leaves the server in clear. `GET /api/v1/extensions/<id>` (and the answer to a settings
  change) gives `"value": null` and `"is_set": true|false`. The sync answer and status pushes leave it
  out, so the game half never sees it: `GetExtensionSetting` returns `""`.
  `php bin/extensions.php settings <id>` prints only `secrets_set`.
- The settings form shows a password field: an empty field keeps the saved value; "Clear the saved
  value" stores `""`. A `PATCH /api/v1/extensions/<id>/settings` that sends `""` clears it.
- A whole-database backup still holds it, as it holds every API key in chevo's own settings.
- Older servers refuse the type, so use `"api": "^1.14.0"`.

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
| Listing | Since API 1.10, `provides.context_event_types` may be left out. When given, it must list every name |

### Actions

Built (API 1.6, step 3). Extra behaviour for actions. Each key is a wire name. Since API 1.10 the
keys are the action list when `provides.actions` is left out; when it is given, each key must be in
it. The action's description and arguments still come from its PHP provider
([server-api.md](server-api.md#actions)).

```json
"actions": {
  "GrantBlessing": {
    "cooldown_seconds": 600,
    "cooldown_scope": "actor",
    "available_to": ["follower", "npc"],
    "confirmation": "prisma_action",
    "game": {"script": "ShrineBlessingsChim"}
  }
}
```

| Field | Type | Default | Rule |
|---|---|---|---|
| `cooldown_seconds` | integer | 0 | 0–86,400. Real seconds. During the cooldown the action is not offered. |
| `cooldown_scope` | string | `actor` | Built (API 1.8.0). `actor`: the cooldown counts per acting NPC. `all`: it counts across every NPC, so one use hides the action from everyone. |
| `available_to` | array | `["npc", "follower"]` | Who may be offered it: `npc` (not following the player), `follower`, `narrator`. Unique, at least one. |
| `confirmation` | string | `none` | `none`, or `prisma_action`: the player sees Allow and Cancel in game before it runs. Same flow as core actions. |
| `game.script` | string | none | A Papyrus script with a global `OnChimAction` function ([game-api.md](game-api.md#actions-run-in-game)). When set, the action runs in game after the server handler. |

An extension may declare at most 64 actions.

### Pages

Built (API 1.5, step 2). Pages in chevo's web UI ([ui-pages.md](ui-pages.md)). Since API 1.9 a page
can instead open a file in the extension's [web](#web) folder.

```json
"pages": [
  {"id": "blessings", "title": "Blessings", "template": "blessings.twig", "icon": "✨"}
]
```

Or, with a [web](#web) folder:

```json
"pages": [
  {"id": "dashboard", "title": "Shrine Map", "url": "web/index.php", "frame": "nav", "icon": "🗺️"}
]
```

| Field | Type | Required | Rule |
|---|---|---|---|
| `id` | string | yes | `^[a-z][a-z0-9-]{0,31}$`, unique in the extension. `web` and `assets` are reserved (API 1.9). The URL is `/ui/ext/<id>/<page id>`. |
| `title` | string | yes | 1–60 characters. The page name: the browser tab title, and the heading of the `shell` frame and the error page (`page.title` in Twig). |
| `template` | string | one of `template` or `url` | A Twig file path inside `ui/`. |
| `url` | string | one of `template` or `url` | Built (API 1.9). A file or folder inside the web folder, written from the extension's root: `"web/index.php"`, `"web/about.html"` or `"web"` (the folder's index file). Needs `web`. |
| `frame` | string | no | Built (API 1.9). What chevo draws around a `url` page: `none` (default), `nav` or `shell` ([ui-pages.md](ui-pages.md#frames)). A `template` page is always `shell`; any other value is refused. |
| `icon` | string | no | One emoji, as chevo's menus use. Default `🧩`. |
| `in_game` | boolean | no | Later: lists the page in the in-game browser. Accepted and ignored. |

- A page gives either `template` or `url`, never both.
- A `url` page's `/ui/ext/<id>/<page id>` redirects to its URL in the web folder. **Open** on
  Server Plugins loads that URL straight away.
- `$registrar->page()` handlers apply to `template` pages only.

**One page per plugin.** **Open** on Server Plugins shows only the first page, so make one page
with tabs inside it. Extra pages are not shown on Server Plugins; reach them only through your own
links. Up to 8 are still accepted, for older plugins.

### Web

Built (API 1.9.0). A folder inside the extension whose files chevo serves at `/ui/ext/<id>/web/`:
static files, and PHP files that answer any request ([ui-pages.md](ui-pages.md#custom-web-pages)).

```json
"web": "web"
```

- A plain relative path such as `"web"`: letters, digits, `_`, `-` and `.`, no `..`, no hidden
  names. Leading and trailing `/` are ignored.
- The folder must exist inside the extension. A link that leads outside it is refused.
- Without `web`, no `url` page is allowed and `/ui/ext/<id>/web/` answers 404.

### Workers

Built (API 1.8.0). Run settings for workers. Since API 1.10 the keys are the worker list when
`provides.workers` is left out; when it is given, each key must be in it.

```json
"workers": {"my-mod-tidy": {"interval_seconds": 3600}}
```

| Field | Type | Rule |
|---|---|---|
| `interval_seconds` | integer | 5–86,400. The worker runs on this interval, whatever its last run found. Without it the worker keeps the supervisor's usual wait. |
| `kind` | string | Built (API 1.14). `scheduled` (the default: bounded runs the supervisor plans) or `persistent`: one long process the supervisor keeps running and restarts ([server-api.md](server-api.md#persistent-workers)). A persistent worker takes no `interval_seconds`. Older servers refuse the field, so use `"api": "^1.14.0"`. |

No other field is allowed.

```json
"workers": {"irc": {"kind": "persistent"}}
```

`context()->wakeWorker(name)` runs a worker sooner ([server-api.md](server-api.md#workers)).

### Content

Built. Data files the extension ships in `assets/`, used while it is enabled. No PHP is needed.

```json
"content": {"lore": "assets/lore.json", "bios": "assets/bios.json"}
```

| Kind | Status | File |
|---|---|---|
| `lore` | built (API 1.8.0) | Oghma articles |
| `bios` | built (API 1.8.1) | NPC biographies |

Each path is a `.json` file under `assets/` (no `..`), at most 2 MiB. Any other kind is refused.

#### `lore`

```json
{"articles": [{"topic": "the shrine of mara", "basic_text": "…", "basic_tags": "riften",
               "advanced_text": "…", "advanced_tags": "priests_of_mara"}]}
```

- At most 500 articles. Each follows the rules of typed Oghma additions: topic up to 128
  characters, text up to 20,000, tags.
- While the extension is enabled its articles are stored as Custom Oghma entries it owns. A topic
  of an existing stock article becomes an addition to it; any other topic is its own article.
- Disabling, removing or uninstalling the extension deletes them; enabling adds them back. They
  follow every registry rebuild, so a new version's file replaces the old text.
- A topic that already has typed, uploaded or another extension's additions is skipped and logged.
  The user's entry wins.
- Edits made to an extension's article in the library are replaced on the next rebuild. Oghma
  exports leave these rows out.
- Nothing is stored until the Oghma catalog is imported.

#### `bios`

```json
{"npcs": [{"plugin": "Skyrim.esm", "formid": "0001A694",
           "core": "A smith who works the forge outside Dragonsreach.",
           "occupation": "Blacksmith"}]}
```

- One entry per base NPC record. `plugin` is its plugin file name (any case). `formid` is its FormID
  local to that plugin: up to 8 hex digits, optional `0x` (`0001A694` and `1A694` are the same). An
  NPC spawned while the game runs is matched by the record it was made from.
- Text fields, each optional, up to 8,000 characters; an entry needs at least one: `core` ("Who they
  are"), `npc_static_bio` (background), `personality`, `occupation`, `appearance`, `speechstyle`.
- At most 2,000 entries. Every entry is checked when the manifest is read. A broken or repeated
  entry makes the manifest invalid, naming it.
- Nothing is written into the NPC profile. While the extension is enabled, the prompt uses a field
  only where the NPC's own profile field is empty. Text the user typed or imported always wins.
  Disabling, removing or uninstalling the extension takes the text away at once.
- The profile editor, biography templates, profile imports and exports never see this text.
  `core()->npcs()` and the in-game NPC view do.
- Two enabled extensions with text for the same field of the same NPC: the first in load order wins.
- A few raw readers still use only the stored profile: the individual memory bank and dynamic
  biography workers, and other NPCs' public summaries.
- The texts are compiled on every registry rebuild, so a new version's file applies once it is
  installed or enabled.

## Example

The full sample manifest is
[examples/shrine-blessings/.../extension.json](examples/shrine-blessings/SKSE/Plugins/CHIM/Extensions/shrine-blessings/extension.json).
