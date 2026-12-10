# Package: the `.chimext` file

Status: frozen, schema 1. Applies to CHIM 4 (`chim.dll` with the chevo server) and CHIM Turbo
(`CHIMTurbo.dll` with its local worker).

An extension is **one zip file**. It ships inside a normal Skyrim mod, next to the author's plugin
(ESP, ESM or ESL) and scripts.

## Where the file goes

```text
Data/
  MyMod.esp
  Scripts/MyModChim.pex
  SKSE/Plugins/CHIM/Extensions/
    my-mod.chimext
```

Rules:

| Rule | Detail |
|---|---|
| Folder | `Data/SKSE/Plugins/CHIM/Extensions/`. Only files directly in this folder are read. Sub-folders are ignored. |
| File name | Exactly `<id>.chimext`, where `<id>` is the manifest `id` ([manifest.md](manifest.md#id)). The extension `.chimext` is lowercase. |
| Name check | A host reads `extension.json` and compares its `id` with the file name. A mismatch is ignored and logged as `extension_ignored reason=name_mismatch`. |
| Other files | Any other file in the folder (for example `my-mod.chimext.bak`, `my-mod (1).chimext`, `readme.txt`) is ignored and logged once per load as `extension_ignored reason=bad_name`. |
| Loose only | The file must be loose. A file packed inside a BSA is not seen. |
| Count | A host reads at most **128** `.chimext` files, in ASCII order of file name. The rest are ignored and logged as `extension_ignored reason=too_many`. |
| One winner per id | Because the name is fixed, MO2 or Vortex picks one winning file per id. Their conflict view shows the overlap. |

Authors do not ship `CHIM_API.pex`. The CHIM 4 and CHIM Turbo mods ship it.

## Zip rules

| Rule | Value |
|---|---|
| Format | Standard zip. Entries are stored or Deflate-compressed. No encryption, no multi-disk archives, no Zip64 needed. |
| Archive size | At most **64 MiB** (67,108,864 bytes). |
| Entries | At most **5,000**, counting directory entries. |
| Uncompressed size | At most **256 MiB** in total. Each `data/` file and `extension.json` at most **512 KiB** uncompressed. |
| Paths | Relative, `/` as the separator, UTF-8. No leading `/`, no drive letter (`C:`), no `\`, no `.` or `..` segment, no empty segment, no control characters. Each path is at most 240 bytes. |
| Case | Paths are matched exactly as written. The fixed names below are lowercase. |
| Duplicates | Two entries with the same path make the archive invalid. |
| Links | Symbolic links and other special entries make the archive invalid. |

An archive that breaks a zip rule is **invalid** as a whole. Its status is `failed` with reason
`bad_archive` ([sync.md](sync.md#states)).

## Layout

```text
extension.json                 required: the only manifest
data/                          shared declarative layer, read by both hosts
  events.json                  context event types
  comments.json                extension comment prompts
  prompts.json                 static prompt sections
  rules.json                   event-to-outcome rules
  actions.json                 declared actions dispatched to Papyrus
  state.json                   live-state keys
  content/lore.json            lore entries
  content/actors.json          per-NPC bios and speech hints
  lang/                        reserved for translations (a later data level); ignored in 1.x
chevo/                         optional, CHIM 4 only
  src/                         PSR-4 PHP classes
  migrations/NNNN_name.sql     PostgreSQL migrations, with optional NNNN_name.down.sql
  ui/                          reserved for extension pages (chevo API 1.6); ignored before that
turbo/                         optional, CHIM Turbo only
  pack.json                    a native Turbo content pack, format 1
assets/                        optional files the layers above refer to
README.md                      optional, shown on chevo's Extensions page
```

- Every file except `extension.json` is optional. A missing file means "none".
- Hosts read only the paths above. Any other path at the top level, or any other file name
  directly under `data/` or `data/content/`, makes the archive invalid (`failed`,
  `bad_layout`). This catches misplaced files.
- `chevo/src/`, `chevo/migrations/`, `chevo/ui/` and `assets/` may hold any files and
  sub-folders.
- CHIM Turbo never reads `chevo/`. chevo never reads `turbo/`.
- Each data file is described in [data-layer.md](data-layer.md).

### Folder and manifest must agree

| Folder present | Manifest must have |
|---|---|
| any file in `data/` | `api.data` |
| `chevo/` | `api.chevo` and the `chevo` block |
| `turbo/pack.json` | `api.turbo` |

A missing `api.*` entry makes the extension `incompatible` with reason `bad_manifest`.

## Text encoding

- All JSON files are UTF-8 without a byte-order mark. A BOM is refused.
- JSON follows RFC 8259. Comments and trailing commas are refused.
- Object keys are case-sensitive and snake_case.

## Hashing

The archive's identity is the lowercase hex SHA-256 of the whole `.chimext` file. A host never
hashes individual entries. Two files with the same bytes are the same package. A repack with the
same version but different bytes is a new package ([sync.md](sync.md#transitions)).
