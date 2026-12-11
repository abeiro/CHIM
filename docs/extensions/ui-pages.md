# UI pages, assets and settings

Status: built (API 1.5, step 2; custom web pages API 1.9.0; settings form API 1.9.2). The
**Server Plugins** page (Settings menu, `/ui/configuration?tab=serverplugins`) lists plugins as
cards. Each plugin's own page is its control panel: settings, logs and data go there.

## Plugin pages

Declare each page in the manifest [`pages`](manifest.md#pages):

```json
"pages": [{"id": "blessings", "title": "Blessings", "template": "blessings.twig", "icon": "✨"}]
```

- The page opens at `/ui/ext/<id>/<page id>`, for example `/ui/ext/shrine-blessings/blessings`.
- **Open** on the plugin's Server Plugins card shows its **first** page inside Server Plugins
  (`?tab=serverplugins&plugin=<id>`), in a frame that grows with the page. There is no menu entry
  per plugin. A disabled extension's pages answer 404.
- Make one page and use tabs inside it. The manifest allows 8 pages, but only the first opens from
  the card; link any others from it.
- A page uses either a Twig `template` (below) or, since API 1.9, a `url` in the extension's own
  web folder ([custom web pages](#custom-web-pages)).

### Templates

Templates live in the extension's `ui/` folder. chevo adds that folder to Twig under the namespace
`@ext_<snake>`. A page template extends chevo's shared page shell, as every core page does (the
contract is in chevo's `ui/README.md`, readable at `/opt/chevo/ui/README.md` in the DwemerDistro
WSL install):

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
  with the error panel and counts as a failure of the extension. The chevo log has the details
  (`[Extensions]` lines naming the id), and the Server Plugins card shows the last error.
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

## Settings form

Built (API 1.9.2). There is no settings dialog. A plugin's settings change on its own page, with
chevo's settings form. Include it once in the page:

- Twig page: `{{ include('components/extension-settings.twig') }}`.
- Web folder page: the element and the script below (`$h` is `htmlspecialchars`, as in the scaffold).

```php
<section data-chim-settings data-api-base="<?= $h($web->apiBase) ?>"></section>
<script src="<?= $h($web->uiBase) ?>/assets/extension-settings.js"></script>
```

The form (chevo's `ui/assets/extension-settings.js`):

- Lists every setting the manifest declares, with its `label` and `description`.
- `boolean` is a checkbox, `text` a multi-line box, `enum` a select, and `llm_connector` and
  `tts_connector` a picker of the user's connectors ("Global default" is `0`). Other types are
  text or number boxes.
- **Save settings** sends only the changed values with `PATCH /api/v1/extensions/<id>/settings`.
- `per_npc` overrides are not in the form. Set them with `PATCH /api/v1/extensions/<id>/npc-settings`
  from your own page, or leave them out.

The `new` scaffold's `page` and `web` parts already include it. `php bin/extensions.php settings`
does the same from the command line.

## Server Plugins page

Built (chevo #785–#796). Installed plugins show as cards, up to four per row.

| Part | Shows |
|---|---|
| Picture | The manifest [`image`](manifest.md#fields), or the plugin's initial |
| Version line | `Installed <version>`; `Latest <tag>` and an **Update available** badge when `homepage` is a GitHub repository with releases; the source when it is not `mod` (for example **Dev (linked folder)**) |
| Notes | The state and its reason, the last error, "Turns off line streaming" for `dialogue.reply.parsed` or `dialogue.listener.resolved`, and any problem the game reported about the mod folder (below) |
| **Open** | The plugin's first page, inside Server Plugins. Only while enabled. |
| **Download** | Green button to `https://github.com/<owner>/<repo>/releases`, when `homepage` is a GitHub repository |
| **Enable** / **Disable** | Switches it. Enable is the only way back for a plugin the user or chevo switched off. |
| **Uninstall…** | Only while disabled. Asks first, with an option to also delete its data. |

- **Uninstall comes back.** While the plugin's mod is installed, the next Skyrim launch installs
  it again, switched on. To keep it off, Disable it, or remove the mod in MO2 or Vortex first.
- **Problems from the game** (API 1.9.2). A bad manifest, a bad layout, a folder that is too big, a
  missing game plugin or a failed upload shows on the card. A plugin that never installed gets a
  **Not installed** card of its own ([sync.md](sync.md#54-problem-report-api-192)).
- **No updates here.** There is no Upgrade button. A plugin updates when the game syncs a newer
  copy from its mod ([sync.md](sync.md)). A changed folder stops an enabled extension and shows in
  its status. The `upgrade` command ([author-kit.md](author-kit.md#commands)) and the server's
  upgrade route are unchanged.
- **Scan server folder (advanced)…** under the cards reads chevo's own `extensions/` folder, for
  bundled or hand-copied plugins only.
- **Plugin browser** below the cards: public GitHub repositories with the topic `chim4-plugin`
  (the **CHIM 4** tab) or `chim-plugin` (the **CHIM** tab, old CHIM plugins that need porting).
  See [Publish your plugin](author-kit.md#publish-your-plugin).
- The cards do not show the README, permissions or logs. Put what users need on your page.

## In-game page entry

Later (not in version 1): an "Extensions" entry in CHIM's in-game master menu opens a page whose
manifest entry has `in_game: true` in CHIM's existing in-game browser.
