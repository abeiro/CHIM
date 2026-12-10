# Layout: the mod and the extension folder

Status: planned (step 1). Today chevo reads extensions only from its own `extensions/` folder.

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
  checksums.sha256     required for sync: hash of every other file (below)
  src/                 PHP classes, PSR-4, named in "autoload"
  migrations/          NNNN_name.sql, with optional NNNN_name.down.sql
  ui/                  Twig templates for pages (ui-pages.md)
  assets/              images, CSS, JS, prompt files, CSV or JSON content
  vendor/              optional Composer packages, mapped in "autoload"
  README.md            optional, shown on the Extensions page
```

| Path | Status | Notes |
|---|---|---|
| `extension.json` | built (API 1.0) | Same file chevo reads today. |
| `src/` | built (API 1.0) | Any folder named in `autoload.psr-4` works. `src/` is the convention. |
| `migrations/` | built (API 1.0) | Rules in [server-api.md](server-api.md#own-tables-and-migrations). |
| `checksums.sha256` | planned (step 1) | Written by `bin/extensions.php pack`. |
| `ui/` | planned (step 2) | Read only for templates named in `pages`. |
| `assets/` | planned (step 2) | Served read-only at `/ui/ext/<id>/assets/<path>`. |
| `README.md` | planned (step 2) | Shown as plain text. |

Any other file or folder is allowed and is uploaded with the rest. PHP may read it through
`__DIR__`.

### Ignored files

The game does not hash or upload:

- any path with a segment that starts with `.`, such as `.git/` or `.vs/`;
- Windows links and junctions;
- files packed in a BSA. Only loose files are seen.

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

## `checksums.sha256`

The file lists every other file in the folder with its SHA-256 hash:

```text
3f0c…64 hex…  README.md
9b1d…64 hex…  extension.json
c4e2…64 hex…  migrations/0001_create_blessings.sql
```

- One line per file: 64 lowercase hex digits, two spaces, the relative path with `/` separators.
- Sorted by path, byte order. LF line ends. UTF-8 without a byte-order mark.
- It does not list itself or [ignored files](#ignored-files).
- This is the format `sha256sum` writes, so `sha256sum -c checksums.sha256` checks a folder.

The SHA-256 of `checksums.sha256` itself is the **folder hash**. It identifies one exact copy of the
extension on the wire and in the server's store ([sync.md](sync.md)).

## Two mods writing into one folder

Loose files from several mods merge into one `Data` folder. Two mods can therefore put files into
the same `Extensions/<id>/` folder, for example a patch that adds a template, or two versions of the
same plugin. MO2 shows this as a file conflict, but the game only sees the merged result.

The game checks the merged folder against `checksums.sha256` before it sends anything:

| Found | Reason | What happens |
|---|---|---|
| A listed file is missing | `files_missing` | Extension `failed`. Nothing is uploaded. |
| A file's hash differs from its line | `files_changed` | Extension `failed`. Nothing is uploaded. |
| A file is not listed | `files_extra` | Extension `failed`. Nothing is uploaded. |

- The HUD line and the Extensions page name up to 3 of the paths and say: "Two mods may be writing
  into the same CHIM extension folder, or a file was edited. Reinstall the mod or fix the conflict
  in your mod manager."
- An older copy already installed on the server stays as it was. It keeps running if it was
  enabled.
- A patch that must add files to someone else's extension cannot. It should be its own extension,
  with `requires` on the first one.
- Dev mode skips this check ([author-kit.md](author-kit.md#dev-mode)).

## MO2 and Vortex notes

- Install the plugin as one mod. Do not split the extension folder across mods.
- The `Extensions` folder holds only extension folders. Loose files directly in it are ignored.
- **Profiles.** Sync always follows the profile that connected last. Switching profiles enables
  and disables extensions to match. Each copy is uploaded once and kept on the server, so a switch
  back does not upload again unless files changed.
- **Changed files.** The game scans the folder once per game session. A file changed while Skyrim
  runs is seen after a restart.
- **Removing the mod** disables the extension at the next connect. Data stays until the user
  presses "Delete data" on the Extensions page.
