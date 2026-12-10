# UI pages, assets and settings

Status: planned (step 2), except where marked built. Today an extension has no pages. The
Extensions page (built, labelled **Server Plugins** in the Settings menu,
`/ui/configuration?tab=serverplugins`) lists extensions and edits their settings.

## Plugin pages

Declare each page in the manifest [`pages`](manifest.md#pages):

```json
"pages": [{"id": "blessings", "title": "Blessings", "template": "blessings.twig", "icon": "✨"}]
```

- The page opens at `/ui/ext/<id>/<page id>`, for example `/ui/ext/shrine-blessings/blessings`.
- Enabled extensions' pages are listed in a new **Plugins** section of the **Settings** menu, next
  to the Server Plugins page. A disabled extension's pages answer 404.
- At most 8 pages per extension.

### Templates

Templates live in the extension's `ui/` folder. chevo adds that folder to Twig under the namespace
`@ext_<snake>`. A page template extends chevo's shared page shell, as every core page does (see
chevo `ui/README.md`, "Shared shell contract"):

```twig
{% extends "herika-shell.twig" %}

{% block title %}Blessings{% endblock %}

{% block styles %}
  <link rel="stylesheet" href="{{ assets_base }}blessings.css">
{% endblock %}

{% block content %}
  <h1>Blessings</h1>
  <table id="blessings"></table>
{% endblock %}

{% block scripts %}
  <script type="module" src="{{ assets_base }}blessings.js"></script>
{% endblock %}
```

- Use the shell's blocks: `title`, `styles`, `section_navigation`, `content`, `scripts`.
- Include your own partials with `{% include "@ext_shrine_blessings/parts/row.twig" %}`.
- Do not override core templates. A template outside `ui/` cannot be named.

### Variables

Every page gets:

| Variable | Value |
|---|---|
| `extension` | `{id, name, version}` |
| `page` | The manifest page entry |
| `settings` | Current setting values |
| `api_base` | `/api/v1/ext/<id>/` |
| `assets_base` | `/ui/ext/<id>/assets/` |

### Server data

A page may get more variables from PHP:

```php
$registrar->page('blessings', function (ExtensionPageRequest $request) use ($context): array {
    return ['blessings' => $context->database()->fetchAll('SELECT * FROM ' . $context->database()->table('log') . ' ORDER BY id DESC LIMIT 50')];
});
```

- `ExtensionPageRequest` has `pageId`, `query` and `method`.
- The handler returns an array of Twig variables. It runs while the browser waits.
- A throw shows an error panel and counts as a failure of the extension.

For live data, have the page's JS fetch the extension's own routes. chevo's UI has no push channel
for browsers; poll when needed.

## Assets

Files in the extension's `assets/` folder are served read-only at `/ui/ext/<id>/assets/<path>`.

- Content type from the file extension: `css`, `js`, `mjs`, `json`, `png`, `jpg`, `jpeg`, `gif`,
  `webp`, `svg`, `woff`, `woff2`, `txt`, `csv`. Other types are served as
  `application/octet-stream`.
- Responses carry an `ETag` from the file hash, so a new version is fetched after an update.
- `..` and paths outside `assets/` answer 404.
- PHP reads the same files from disk through `__DIR__`.

## Settings dialog

Built: the Extensions page has a settings dialog that renders the manifest `settings` and saves
with `PATCH /api/v1/extensions/<id>/settings`.

Planned (step 2), fixing that dialog rather than building a new page:

- `llm_connector` and `tts_connector` settings show a picker of the user's connectors, not a number
  box.
- `text` settings get a multi-line box; `enum` a select; `boolean` a switch.
- `per_npc` settings get an "NPC overrides" list: pick an NPC, set its value, remove it.
- Descriptions show under each field.

## Extensions page

Built: list, details, typed settings, enable and disable.

Planned (step 2):

| Part | Shows |
|---|---|
| List | Name, version, source (`mod`, `bundled`, `manual`, `linked`), state and reason |
| Details | Pages (links), hooks, permissions, actions, event types, workers, tables owned (`ext_<snake>_*`), README |
| Warning | "This extension turns off line streaming" for extensions that use `dialogue.reply.parsed` or `dialogue.listener.resolved` |
| Log tab | The extension's log lines (`Extension:<id>`), hook errors, the auto-disable reason and slow handlers over 50 ms. Newest first, filtered by level. |
| Buttons | Enable, Disable, Delete data. Delete data asks for confirmation and names the tables it drops. |

Enable on an `auto_disabled` or `user_disabled` extension is the only way to turn it back on.

## In-game page entry

Later (not in version 1): an "Extensions" entry in CHIM's in-game master menu opens a page whose
manifest entry has `in_game: true` in CHIM's existing in-game browser.
