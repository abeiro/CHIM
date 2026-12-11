# Routing and character-map command contracts

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Three further command-support files are traced here, bringing the focused
dynamic-profile, maintenance, bulk-copy and routing traces to 16 distinct files
from the 41-file command inventory. Remaining files and full acceptance are open.

## Current-model toggle

The navbar GET form calls `ui/cmd/action_toogle_model.php`. It loads the
session-selected legacy profile, derives its name-based active-profile hash and
calls `DMtoggleModel()` in `lib/model_dynmodel.php`. The helper removes the
current entry from a copy of the configured connector list, takes the following
entry or wraps to the first, and writes the current-model marker. This is neither
a persisted profile connector-column edit nor a runtime default-profile switch.

Four isolated selector/toggle cases passed with fake current-model reads/writes:
advance, wrap, absent-current fallback to the first connector, and a single-entry
list returning false after removing its only entry. The original configured list
is preserved. The real setter treats an empty model as its legacy fallback;
that fallback/file operation was source-inspected rather than executed.

Native `NpcDialogueModel` instead selects standard/fast/powerful/experimental
from the global conversation mode, then resolves the matching saved profile
connector column with inheritance. The dedicated native mode setting is
supported; it is not a lossless port of the legacy cycling state.

## Global Rechat mode

`ui/cmd/action_set_rechat_mode.php` accepts only POST, normalizes the posted mode
and allows tight/conversational/group/random. It persists the general setting
and reloads global configuration before returning success. Native
`api/v1/dialogue/request.php` accepts only tight/conversational on an explicit
request, with its audience and maximum-turn validation. No global four-mode
setter or implicit audience is established by those two request-bound choices.
This refines the existing dialogue-setting consumer blocker; see
`settings-dialogue-semantics.md`.

## Regenerate character map

`ui/cmd/action_regen_charmap.php` scans matching legacy profile PHP files,
requires each file, associates its filename hash with the resulting character
name and writes character_map.json. Its success response ignores the file-write
result. Native NPC/reference identities and registration rules are not a
name-hash filesystem map. No native regeneration operation or arbitrary profile
execution is added. Existing identity/storage ownership remains required.

External `chevo-web-routing-command-contract/source-results.json` retains four
pinned source hashes; `toggle-results.json` records the extracted cases. No full
donor bootstrap, real file write, global setting change, profile execution,
provider or game operation ran. Native contracts were inspected in current
source. Independent review and browser/native acceptance remain open.
