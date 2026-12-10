# Versioning and deprecation

Status: frozen.

## What carries a version

| Thing | Form | Where |
|---|---|---|
| An extension | SemVer `X.Y.Z[-pre]` | manifest `version`, the only version record |
| Manifest format | integer | manifest `schema` (1) |
| Game API | major + level, written `1.<level>` | script name `CHIM_API` (major 1), `CHIM_API.GetApiLevel()` |
| Data API | major + level, written `1.<level>` | the host; the sync answer's `data_api` |
| chevo extension API | SemVer | `ExtensionApi::VERSION` (1.4.0 when this spec froze; 1.5.0 adds push) |
| Turbo pack format | integer, written `<n>.0` | Turbo's `format` (1) |
| C++ interface | struct version | `ChimApiV1`, then `ChimApiV2` |
| Sync protocol | integer | `sync` field (1) |

## Ranges

Every `api.*`, `requires.extensions`, `conflicts` and `chevo.php` value uses chevo's existing range
syntax:

| Form | Meaning |
|---|---|
| `*` | Any version |
| `1.2.3` or `=1.2.3` | Exactly |
| `>=1.2`, `>1.2`, `<=1.2`, `<1.2` | Comparisons |
| `^1.2` | `>=1.2.0 <2.0.0`. The first non-zero part may not change: `^0.3` is `<0.4.0`, `^0.0.3` is `<0.0.4`. |
| `~1.2.3` | `>=1.2.3 <1.3.0`. `~1.2` and `~1` allow minor changes: `<2.0.0`. |
| `A B` or `A, B` | Both must hold |
| `A \|\| B` | Either |

- Missing parts count as 0, so `1.3` is `1.3.0`.
- Pre-release suffixes compare as PHP's `version_compare()` compares them, which is what chevo
  does today. Other hosts must match it. Authors should use only `-alpha.N`, `-beta.N` and `-rc.N`,
  where that order agrees with SemVer.
- A range is at most 200 characters.
- Game and data levels compare as `1.<level>.0`. So `"game": "^1.3"` means major 1, level 3 or
  higher.

## Game API rules

- **Major** is in the script name. A breaking change means a new script, `CHIM_API2`, and a new
  `ChimApiV2`. The old script keeps working for at least two product release cycles after that.
- **Level** goes up by 1 in each release that adds functions or mod events. Within a major,
  nothing is removed and no signature or meaning changes.
- A host reports only a level it implements fully. A half-built level is not reported.

## Data API rules

- Same rule as the game API: levels only add files and fields.
- Within a supported level, unknown fields are refused. That catches typos.
- An extension asking for a higher level than the host has gets `incompatible`,
  `needs_newer_data_api`, shown as "needs a newer CHIM", never "invalid".

## chevo API

Unchanged: `ExtensionApi::VERSION` with additive minor versions. This spec relies on:

| Version | Adds |
|---|---|
| 1.5.0 | `HostContext::game()` push, `extension.action.completed`, `client_rpc` actions, `actorState()` |
| 1.6.0 | `npc.idle.turn`, `saveStore()`, extension pages (`chevo.provides.pages`) |
| 1.7.0 | `core()` read-only queries |

Only 1.5.0 is specified here ([push.md](push.md)). 1.6 and 1.7 are named so manifests can ask for
them; their contents are frozen when they ship.

## Publishing levels

Each host states the levels it implements in its release notes and in the parity table of its
repository: game API level, data API level, and for chevo `ExtensionApi::VERSION`.

| Host | Game API | Data API |
|---|---|---|
| CHIM 4 (chim.dll + chevo) | `1.0` after build phase 1, `1.1` after phase 3 | `1.0` after phase 1, `1.1` after phase 3 |
| CHIM Turbo | same | same |

## Deprecation

- Old calls stay as aliases ([game-api.md](game-api.md#old-calls-kept-as-aliases)). Each logs one
  warning per load, naming the new call.
- An alias is removed no sooner than game API 2. The removal release is written in the alias table
  before it happens.
- chevo's flat manifest shape stays supported for hand-copied and bundled extensions. It is not
  deprecated.
- Old CHIM `Data/CHIM/server-plugins/*.dwpkg` packages are not read by CHIM 4.

## Parity check

`CHIM_4/docs/extensions/` is the source of truth. chevo and chim-turbo each keep a copy of the
shared files and run a parity check in their build:

| File | Check |
|---|---|
| `CHIM_API.psc` | Byte-identical after turning CRLF into LF |
| `CHIM_API.h` | Byte-identical after turning CRLF into LF |
| `extension.schema.json` | Byte-identical after turning CRLF into LF. Each repo validates its sample manifests with it. |

- Each repo records the CHIM_4 commit its copy came from.
- A difference fails the build. The fix is to copy the spec version, never to edit the copy.
- A spec change lands in CHIM_4 first, then in the copies.
