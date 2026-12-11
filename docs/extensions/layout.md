# Layout: the mod and the extension folder

Status: built (step 1). chevo also still reads bundled extensions from its own `extensions/` folder,
and since API 1.8.2 runs a folder linked in dev mode straight from the author's disk
([author-kit.md](author-kit.md)).

## What the user installs

```text
Data/
  MyMod.esp                                  game half (optional)
  Scripts/MyModChim.pex                      Papyrus (optional)
  Scripts/Source/MyModChim.psc               Papyrus source (optional)
  SKSE/Plugins/MyMod.dll                     own SKSE DLL (optional)
  SKSE/Plugins/CHIM/Extensions/my-mod/       server half: one loose extension folder
```

- A mod may ship more than one extension folder. Each folder is one extension.
- A mod with no game half is fine. The server half alone works.
- Authors do **not** ship `CHIM_API.pex`. The CHIM 4 mod ships it ([game-api.md](game-api.md)).

## The extension folder

```text
my-mod/
  extension.json       required: the manifest (manifest.md)
  src/                 PHP classes, PSR-4, named in "autoload"
  migrations/          NNNN_name.sql, with optional NNNN_name.down.sql
  ui/                  Twig templates for pages (ui-pages.md)
  web/                 optional own pages: static files and PHP (API 1.9, ui-pages.md)
  assets/              images, CSS, JS, prompt files, CSV or JSON content (lore.json, bios.json)
  vendor/              optional Composer packages, mapped in "autoload"
  README.md            optional, for people reading the folder (chevo's admin API returns it)
```

| Path | Status | Notes |
|---|---|---|
| `extension.json` | built (API 1.0) | Same file chevo reads today. |
| `src/` | built (API 1.0) | Any folder named in `autoload.psr-4` works. `src/` is the convention. |
| `migrations/` | built (API 1.0) | Rules in [server-api.md](server-api.md#own-tables-and-migrations). |
| `ui/` | built (API 1.5, step 2) | Read only for templates named in `pages`. |
| `web/` | built (API 1.9.0) | Only when the manifest names it in [`web`](manifest.md#web). Served at `/ui/ext/<id>/web/<path>`: static files as they are, `.php` files run ([ui-pages.md](ui-pages.md#custom-web-pages)). Any folder name works; `web/` is the convention. |
| `assets/` | built (API 1.5, step 2) | Served read-only at `/ui/ext/<id>/assets/<path>`. Also holds the `content` files: lore articles (API 1.8.0) and NPC biographies (API 1.8.1), each a `.json` file of at most 2 MiB ([manifest.md](manifest.md#content)). |
| `README.md` | built (API 1.5, step 2) | Returned as plain text by `GET /api/v1/extensions/<id>`. Server Plugins does not show it. |

Any other file or folder is allowed and is uploaded with the rest. PHP may read it through
`__DIR__`.

### Ignored files

The game does not hash or upload:

- any path with a segment that starts with `.`, such as `.git/` or `.vs/`;
- Windows links and junctions;
- files packed in a BSA. Only loose files are seen.
- a file named `checksums.sha256` at the folder root. That name is reserved for the generated
  [file list](#file-list-and-folder-hash).

## Limits

| Limit | Value | Over the limit |
|---|---|---|
| Extensions per game | 128 folders, read in ASCII order | The rest are ignored and logged `extension_ignored reason=too_many`. |
| Files per extension | 5,000 | `failed`, reason `too_large` |
| One file | 16 MiB | `failed`, reason `too_large` |
| Whole folder | 64 MiB | `failed`, reason `too_large` |
| Path | 240 bytes, relative, `/` separators, UTF-8, no `..`, no empty or control characters | `failed`, reason `bad_layout` |
| Case | Two paths that differ only in letter case | `failed`, reason `bad_layout` |

The server runs on Linux, so paths are case-sensitive there. Write PHP `require` paths and template
names exactly as the files are named.

## The id and the folder name

- The folder name must equal `id` in `extension.json`. A mismatch is ignored and logged
  `extension_ignored reason=name_mismatch`.
- The id never changes. A new id is a new extension, with new data.

## File list and folder hash

Authors ship no checksum file. During the scan the game builds a file list of the folder itself,
with the SHA-256 of every file:

```text
3f0c…64 hex…  README.md
9b1d…64 hex…  extension.json
c4e2…64 hex…  migrations/0001_create_blessings.sql
```

- One line per file: 64 lowercase hex digits, two spaces, the relative path with `/` separators.
- Sorted by path, byte order. LF line ends. UTF-8 without a byte-order mark.
- It does not list [ignored files](#ignored-files).
- This is the format `sha256sum` writes. The game uploads it under the name `checksums.sha256`
  ([sync.md](sync.md#51-file-list-first)), so the server can check every file it receives.

The SHA-256 of the file list is the **folder hash**. It identifies one exact copy of the extension on
the wire and in the server's store ([sync.md](sync.md)). Any change to any file gives a new folder
hash, and the changed files are uploaded on the next connect.

## Two mods writing into one folder

Loose files from several mods merge into one `Data` folder. Two mods can therefore put files into
the same `Extensions/<id>/` folder, for example a patch that adds a template, or two versions of the
same plugin. MO2 shows this as a file conflict, but the game only sees the merged result.

- The game does not detect a mix. It hashes and uploads the merged folder as one extension. MO2's
  conflict view is where the user sees it.
- A patch that must add files to someone else's extension should be its own extension instead,
  with `requires` on the first one.

## MO2 and Vortex notes

- Install the plugin as one mod. Do not split the extension folder across mods.
- The `Extensions` folder holds only extension folders. Loose files directly in it are ignored.
- **Profiles.** Sync always follows the profile that connected last. Switching profiles enables
  and disables extensions to match. Each copy is uploaded once and kept on the server, so a switch
  back does not upload again unless files changed.
- **Changed files.** The game scans the folder once per game session. A file changed while Skyrim
  runs is seen after a restart.
- **Removing the mod** disables the extension at the next connect. Data stays until the user
  uninstalls it on Server Plugins with "also delete its data". The game half gets `CHIM_ExtensionRemoved` once
  ([game-api.md](game-api.md#mod-events-built-step-3)).
