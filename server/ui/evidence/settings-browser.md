# Profiles and Global Settings browser evidence

Supported in-app browser checks used the integrated port and disposable database
on ports 55983/55982. No provider requests or production writes were made.

## Verified workflows

- New created profile 1 and opened its editor. Name and prompt plus a numeric
  zero override saved through Save All: the result reported two changes saved.
  Reload preserved the name, prompt and explicit zero.
- Blank guidance and boolean false overrides saved as profile values.
- Clone created profile 2 from saved values. Opening it confirmed the original
  prompt and explicit zero, blank and false overrides.
- Global reply-word target saved as 42 and survived reload. Profile zero still
  overrode it; saving Inherit resolved to 42 from global scope. The global
  setting was restored to Inherit, resolving to its original default zero.
- An attempted link navigation with an unsaved prompt left the editor and draft
  in place. The browser API exposed no dialog handle, so explicit confirmation
  choices are not certified by this check.

## Correction and recheck

Saving a profile rename updated the editor heading but left the sidebar label
stale. Update that label from the successful write response without rebuilding
the editor. The browser then showed the same renamed label in both places while
another unsaved guidance draft remained intact. Restoring that draft to blank
left the saved override unchanged. An independent profile API read confirmed
the renamed label, original prompt and exact zero/blank/false metadata values.

Browser error logs were empty. Screenshot:
`D:/build/chevo-web-profile-save-refresh/browser/renamed-profile.jpg`.

## Limits

These checks do not certify every settings action. Concurrent-write conflicts,
partial failures, unknown outcomes and explicit unsaved-navigation choices still
need browser acceptance. The prior focused API/VM evidence remains separate.

## File transfer follow-up

- Export downloaded a real profile JSON file. Re-import created profile 3;
  opening it confirmed the exported name and prompt. The file contained the
  exact zero/blank/false overrides, with no credentials.
- A profile file with connector ID 99999 opened an explicit mapping selector.
  Submission without a mapping stayed in the dialog with an invalid required
  selector. Selecting local connector 1 produced a server refusal: its driver
  was unavailable in the isolated fixture. The dialog retained the selection
  and allowed correction. Explicit Inherit then created profile 4; an API read
  confirmed its connector was null and all three overrides were preserved.
- A global file preview showed numeric 17, blank guidance and false comments.
  Apply to draft updated the controls. An independent API read still showed
  the original defaults, proving that applying did not save. Save All reported
  three changes saved. Restoring all three to Inherit also reported three saved.
- Browser error logs were empty. Draft screenshot:
  `D:/build/chevo-web-settings-transfer/browser/global-import-draft.jpg`.

This proves explicit Inherit remapping and retained server-refusal state. A
successful mapping to a configured supported provider connector remains untested.

The user selected an atomic server guard that blocks deletion of referenced
profiles. That guard, race checks and dedicated deletion UI were subsequently
implemented in #121–122; see [deletion evidence](profile-delete.md). No deletion
action was added by this earlier transfer slice.

## Profile sidebar pagination follow-up

The sidebar previously requested only 500 profiles, with larger stores redirected
to the existing editor. It now reads 50 profiles in ascending ID order and exposes
Previous/Next/Refresh List. Only the sidebar is replaced: core/connector/setting
forms and draft bindings remain mounted. Record links and history retain the
profile offset and selected editor ID, including when that profile is off-page.
Invalid offsets fall back to zero; a stale last page repositions at most once.
Malformed/failed reads keep the previous page and editor. Late disposed reads
cannot repaint. Save/create/delete control state is preserved, including Save All
unlocking and the existing unknown-deletion pause.

The four slot labels no longer depend on a partial profile page. Each uses an
existing filtered one-row read and its exact total; duplicate assignments are
explicit. A failed slot is unavailable rather than empty. Initial reads, explicit
list refresh and saved label/slot changes update those labels, with late older
responses retired. Saving an off-page selected profile safely updates the header
and cached saved record without assuming an active card exists in the sidebar.

External evidence: `chevo-web-profile-sidebar-pages/` in the controller's CHIM
artifacts. This follow-up has no real-browser acceptance claim:

- 21 full settings/transfer/rules module DOM scenarios cover beyond-500 access,
  exact core/setting draft preservation, offset/selected-ID history and links,
  off-page saving, slot/duplicate/error/late-refresh behavior, failed/malformed
  pages, disposal, pending saves, Save All, empty/shrinking stores and existing
  create/delete handoff/refusal/unknown guards. Live nested Profiles and Global
  Settings mount with read-only native APIs; all mutations are mocked.
- 21 PostgreSQL checks page every one of 701 profiles in 15 bounded reads, verify
  slot assignments beyond row 500 and exact duplicate/empty counts, and prove
  unchanged temporary/shared fixture rows. The owned schema is dropped in cleanup.
  The page/slot checks took about 21 ms in this fixture, not a capacity benchmark.
- 15 HTTP root/nested page/asset/schema checks, JavaScript syntax and diff checks
  pass. Initial sidebar data is bounded to 50 records plus four one-row slot
  queries; paging does not eagerly fetch remaining profiles or slots. No polling,
  new dependency, committed test file, API/schema or runtime-worker change.

DOM select/focus/dialog/history behavior is simulated. Real-browser layout,
keyboard, reload/Back and network faults remain unverified due to the Windows
browser URL-policy gate. Claude quota remains unavailable; the authorized Codex
fallback was used without claiming independent review. No production deployment
or merge. Existing preset/default-switch decisions remain open.
