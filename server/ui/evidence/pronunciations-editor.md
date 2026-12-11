# Dedicated global Pronunciations editor

`/ui/tts-studio/pronunciations` is linked from the existing TTS Studio and back
to its voice samples/audition. It keeps the shared shell and selected Studio
navigation. Root and nested mounts use their own edit API/assets paths.

The native global portion of donor `ui/tmpl/tts_pronunciations.php` is now
implemented: add/edit/enable/disable/remove custom terms, local filtering and
clear controls for both lists, built-in spellings, global defaults and pure
draft-text preview. These do not accept the donor's NPC/race/Oghma-tag scope.
That runtime-scope decision remains pending; full donor parity is not claimed.
The existing saved-rule audio audition stays in TTS Studio; draft audio is not
implemented. See `pronunciations.md` for the complete contract boundaries.

## Settings and drafts

Initial loading reads only the two individual config keys and fixed catalog.
The rules and defaults switch have independent Inherit/Override modes and Save
buttons; there is no implied atomic two-key Save All. Every write sends the
reviewed presence/value as its expected state. An unchanged choice sends no write.
Native validation handles normalization, duplicates, Unicode and size limits.
Unsupported saved rule shapes refuse the editor rather than stripping fields.

Built-in copy makes a custom draft. Exact existing sources focus that row;
normalized duplicates are still checked by the server. Disabling the custom
same-source rule suppresses its default; removing it restores that default when
defaults are enabled. The constants are never physically edited/deleted. The
256-rule bound disables new additions. Filtered rows remain in the complete
saved/previewed draft, rather than disappearing from its payload.

Pending saves freeze the affected inputs and duplicate Save. A confirmed reply
updates only that setting; unrelated drafts remain. Validation errors retain an
editable draft. Stale/unknown/malformed replies block another save. The user must
read saved state, compare it with the copyable draft and explicitly adopt the
reviewed expectation or discard the draft. Reads do not silently rebase a draft,
and failed reviews cannot unblock writes. Discard requires confirmation. Pending,
dirty or unresolved settings trigger the existing beforeunload warning pattern.
Draft recovery is copyable JSON in the current page, not persistent browser storage.

## Preview and lifecycle

Preview uses the complete draft list and defaults choice, or each server default
when its mode is Inherit. It delegates matching to the pure native endpoint;
there is no JavaScript matching implementation or automatic provider request.
Edits clear old output and retire pending preview responses. Unchanged output
explains the native output-length fallback. Labels and output use escaped markup
or textContent. No preview HTML is executed. Disposal prevents new writes/preview
requests and ignores late replies. Browser behavior is still an acceptance gate.

## Verification

External controller artifacts: `artifacts/chevo-web-pronunciation-editor` in CHIM.

- 18 simulated DOM groups cover initial bounded reads, all 48 built-ins, local
  filters, copy/edit/enable/remove, guarded independent saves and inheritance,
  unchanged suppression, stale/network/server/malformed/wrong-key responses,
  recovery read/adopt/discard, pending duplicate suppression, unrelated drafts,
  beforeunload, preview races, literal output, 256 rules, disposal, read retry,
  failed review and unsupported saved scope keys. Forms/focus are simulated.
- Five actual DOM-to-HTTP groups use a uniquely owned PostgreSQL schema on a
  temporary server: rules change/reverse, defaults override/inherit and native
  draft preview. The client verifies the unique fixture before every one of the
  four writes. Rules values and override absence are restored; the owned setting's
  update timestamp changes as expected. Every shared config field is unchanged.
  Five fixture checks confirm scope, cleanup and stopped server/dropped schema.
- 21 root/nested HTTP checks verify the dedicated route, exact scripts/styles,
  original Studio link/client, individual key reads and fixed catalog. Script
  syntax, changed PHP lint and diff checks pass. No repository tests/dependencies
  added. No shared config mutation, provider, sample or audio-cache operation.

Claude quota was unavailable; authorized Codex fallback used. Independent review,
real-browser responsive layout, keyboard/focus, unload confirmation and link/
reload acceptance remain open under the recorded Windows URL-policy gate.
No production deployment, merge, heard-audio or native-game evidence.
