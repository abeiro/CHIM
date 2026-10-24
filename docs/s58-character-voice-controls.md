# S58 character-voice settings controls

The global web form now offers **Read dialogue and narration in character voice**
alongside Off and Show as text only. It uses the existing stored
`character_voice` value and revisioned minimal PATCH. Selecting a mode does not
save it automatically. No default, baseline, profile or per-NPC override changes.

The help describes one audio clip in the assigned character voice. Without an
assigned character voice, or with speech off, narration falls back to unvoiced
asides; this does not rewrite the saved mode. Dialogue follows its existing speech
rules. A supported structured provider and usable speech configuration are still
required. No per-segment timing or partial-completion behavior is promised.

The native read-only settings page keeps the saved mode separate from its current
availability. Assigned voice in single mode is supported. Missing voice and
speech-off show text-only narration fallback; a missing speech connection is
unavailable. With no known NPC selected, the view asks the user to select one to
check its voice. Progressive narration and default narrator remain unavailable.
The native page has no editing callback or new protocol field.

## Targeted offline checks

The exact web assets were checked against a disposable editor API: keyboard
selection, Save/reload, minimal changed keys, unrelated edits, stale-revision draft
retention/reload, preserved disabled default-narrator value, cancelled reset and
confirmed reset to the recorded installation baseline. Module/API checks pass
11/11 each; baseline and character/profile preservation checks pass21/21.

Actual native settings API responses pass45/45. The current compiled reader and
snapshot renderer pass37/37, including immutable local single/progressive mode and
refusal of an editing command. Exact menu assets display the resulting snapshots
for assigned/missing voice, speech-off, unusable connection, global-only view,
Off, text-only, default narrator and progressive restrictions. Desktop and390px
views were inspected without page overflow or editable settings controls.

These are offline UI/API and browser-preview checks, not Skyrim or heard-voice
proof. S57 synthesis qualification remains separately scoped and synthetic-only.
No real provider call, deployment, package, installed setting or laptop change.
The S57 DLL is unchanged; this batch changes settings assets and documentation.

## Evidence integrity

Discovered2026-10-23:23 current S53 native log/result/control artifacts are invalid
as original receipts after a copied S57 runner wrote to the wrong stage root.
Paired S53 documentation and campaign references now mark that limitation.
S57's final ten-case matrix replaces functional coverage on newer source/new
capability; it does not restore original S53 raw receipt provenance. No broad
historical rerun or fabricated restoration is claimed. A resolved output-root guard
now rejects cross-stage runner/setup writes before execution.

Coding standards check: existing form and renderer paths, safe textContent/Option
rendering, explicit unavailable/fallback states, no extra helper layer or runtime
route, and unchanged ownership/revision rules. Syntax and repository whitespace
checks accompany the bounded UI review. Claude was usage-limited earlier in the
task; the established Codex fallback implemented and inspected this UI pass.
