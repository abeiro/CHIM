# UI pages, assets and settings

Status: built (API 1.5, step 2; custom web pages API 1.9.0). The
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
- A page uses either a Twig `template` (below) or, since API 1.9, a `url` in the extension's own
  web folder ([custom web pages](#custom-web-pages)).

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

## Custom web pages

Built (API 1.9.0). An extension can serve its own pages at its own URLs, as old CHIM plugins did:
its own HTML, CSS, JavaScript, layout and server-side PHP. Declare a [`web`](manifest.md#web)
folder and point pages at it:

```json
{
  "api": "^1.9",
  "web": "web",
  "pages": [
    {"id": "dashboard", "title": "My Mod", "url": "web/index.php", "frame": "none", "icon": "🌐"}
  ]
}
```

### URLs

The web folder is served at `/ui/ext/<id>/web/`:

| Request | Serves |
|---|---|
| `/ui/ext/<id>/web` | Redirect (302) to `/ui/ext/<id>/web/`, query kept |
| `/ui/ext/<id>/web/` | `web/index.php`, else `web/index.html`, else `web/index.htm`, else 404 |
| `/ui/ext/<id>/web/<path>` | The file `web/<path>`, at any depth |
| `/ui/ext/<id>/web/<folder>` | Redirect (302) to `<folder>/`, which serves that folder's index file |
| Anything else | 404, also when the extension is disabled or has no `web` |

- Each path segment holds letters, digits, `_`, `-` and `.`, and does not start with `.`. `..`,
  hidden files, backslashes and encoded separators answer 404. The real path of the file must lie
  inside the web folder, so a link cannot lead outside it.
- `.php` files run (below). Every other file is sent as it is, GET and HEAD only (other methods
  answer 405), with an `ETag` of its SHA-256 and the type of its extension: `html`, `htm`, `css`,
  `js`, `mjs`, `json`, `map`, `xml`, `txt`, `csv`, `png`, `jpg`, `jpeg`, `gif`, `webp`, `svg`,
  `ico`, `woff`, `woff2`, `ttf`, `otf`, `mp3`, `ogg`, `wav`, `mp4`, `webm`, `wasm`. Anything else
  is `application/octet-stream`.
- Relative links work as on any web server. From `web/index.php`, `style.css` is `web/style.css`
  and `../assets/logo.png` is the extension's `assets/` folder.
- The other URLs stay: Twig pages at `/ui/ext/<id>/<page id>`, assets at `/ui/ext/<id>/assets/`,
  routes at `/api/v1/ext/<id>/`. A web page's `/ui/ext/<id>/<page id>` redirects to its `url`. That
  is why the page ids `web` and `assets` are reserved.
- Linked (dev mode) and mod-synced copies serve their own folder. Files are read on every request,
  so an edit shows on the next reload.

### Frames

A page's `frame` sets what chevo draws around it:

| Frame | What the browser gets |
|---|---|
| `none` (default) | Exactly what the file answers. The page is the whole document. |
| `nav` | chevo's top bar, then the page's HTML. The page writes only the content of `<body>`. No other chevo styling applies. |
| `shell` | The page shell with its compact page head (page title, extension name and installed version), then the page's HTML, as a Twig page is shown. The page writes a body fragment. |

- The frame belongs to the page whose `url` leads to the file. Every other file in the web folder
  has the frame `none`.
- Only a `200` answer whose `Content-Type` is HTML (or not set) is framed. Redirects, JSON, errors
  and other files pass unchanged.
- A framed page gets `window.chimExtension` before its HTML:
  `{id, name, version, base, api_base, assets_base, ui_base}`.

### PHP files

A `.php` file runs for any method (GET, POST, PUT, PATCH, DELETE), with its own folder as the
current directory, like a page on a web server.

- It can echo HTML, read `$_GET`, `$_POST`, `$_FILES` and `$_COOKIE`, call `header()`,
  `setcookie()` and `http_response_code()`, and `return` early. chevo turns the output, status and
  headers into the answer, so a redirect after a form POST or a JSON answer works as usual.
- It may instead `return` a PSR-7 `ResponseInterface`, which is sent as it is.
- The extension registers first, as before a route, so its `src/` classes autoload.
- An extension that cannot load answers 503 with the error panel. A file that throws answers 500
  with the error panel and counts as a failure of the extension; the Log tab shows it.
- Plugins are trusted code. A PHP file has the same power as the entry class.

Two variables are set:

| Variable | Gives |
|---|---|
| `$context` | The extension's `ExtensionContext`, the same one its routes get: `setting()`, `store()`, `saveStore()`, `database()`, `core()`, `game()`, `llm()`, `tts()`, `service()` and the rest, with the same permission checks ([server-api.md](server-api.md#extensioncontext-services)). |
| `$web` | `Chevo\Managers\ExtensionManager\Api\ExtensionWebRequest` (below). |

| `$web` member | Gives |
|---|---|
| `extensionId`, `extensionName`, `version` | The extension's id, name and installed version |
| `path` | The file's path below the web folder, such as `index.php` |
| `page` | The manifest page this URL opens (`id`, `title`, `url`, `frame`, …), or `null` |
| `request` | The PSR-7 `ServerRequestInterface` |
| `method()` | The request method |
| `context()` | The same `ExtensionContext` as `$context` |
| `baseUrl` | `/chevo/ui/ext/<id>/web/` |
| `apiBase` | `/chevo/api/v1/ext/<id>/` |
| `assetsBase` | `/chevo/ui/ext/<id>/assets/` |
| `uiBase` | `/chevo/ui` |
| `urls()` | `{id, name, version, base, api_base, assets_base, ui_base}`, the same shape as `window.chimExtension`. For a page script: `<script>const ext = <?= json_encode($web->urls()) ?>;</script>` |
| `navBar()` | chevo's top bar as HTML, with its own stylesheets and script, for a `none` page that wants it. Echo it first inside `<body>`. It styles only its own elements. |

Example `web/index.php` (`new --with web` writes a fuller one):

```php
<?php
declare(strict_types=1);

/** @var Chevo\Managers\ExtensionManager\Api\ExtensionWebRequest $web */
/** @var Chevo\Managers\ExtensionManager\Api\ExtensionContext $context */

if ($web->method() === 'POST') {
    $context->store()->set('message', (string) ($_POST['message'] ?? ''));
    header('Location: ' . $web->baseUrl, true, 303);
    return;
}
?>
<!DOCTYPE html>
<html lang="en">
<head><meta charset="utf-8"><link rel="stylesheet" href="style.css"></head>
<body>
<?= $web->navBar() ?>
<h1><?= htmlspecialchars($web->extensionName) ?> <?= htmlspecialchars($web->version) ?></h1>
<form method="post"><input name="message"><button>Save</button></form>
</body>
</html>
```

### Twig page or web page

| Want | Use |
|---|---|
| A page that looks like the rest of chevo, with server data from `page()` | A Twig `template` |
| Your own layout, CSS and scripts, or a port of an old CHIM plugin's `index.php` | A `url` with frame `none` or `nav` |
| Your own HTML inside chevo's page shell, without Twig | A `url` with frame `shell` |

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

Built (API 1.5), fixing that dialog rather than building a new page:

- `llm_connector` and `tts_connector` settings show a picker of the user's connectors, not a number
  box.
- `text` settings get a multi-line box; `enum` a select; `boolean` a switch.
- `per_npc` settings get an "NPC overrides" list: pick an NPC, set its value, remove it.
- Descriptions show under each field.

## Extensions page

Built: list, details, typed settings, enable and disable, and (API 1.5):

| Part | Shows |
|---|---|
| List | Plugin, description, installed version, status, a Plugin Page button and Uninstall |
| Details | Status with source (`mod`, `bundled`, `manual`, `dev`) and installed version, pages (links), hooks, permissions, actions, event types, workers, tables owned (`ext_<snake>_*`), README |
| Warning | "This extension turns off line streaming" for extensions that use `dialogue.reply.parsed` or `dialogue.listener.resolved` |
| Log tab | The extension's log lines (`Extension:<id>`), hook errors, the auto-disable reason and slow handlers over 50 ms. Newest first, filtered by level. |
| Buttons | Enable, Disable, Delete data. Delete data asks for confirmation and names the tables it drops. |

Enable on an `auto_disabled` or `user_disabled` extension is the only way to turn it back on.

The page does not check for updates and has no Upgrade button (chevo #785). It shows only the
installed version. A plugin updates when the game syncs a newer copy from its mod
([sync.md](sync.md)). Scan Extensions Folder is only for bundled or hand-copied folders. A changed
folder stops an enabled extension and shows in its status. The `upgrade` command
([author-kit.md](author-kit.md#commands)) and the server's upgrade route are unchanged.

## In-game page entry

Later (not in version 1): an "Extensions" entry in CHIM's in-game master menu opens a page whose
manifest entry has `in_game: true` in CHIM's existing in-game browser.
