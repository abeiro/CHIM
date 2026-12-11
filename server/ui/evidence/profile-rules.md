# Profile Rules dialog evidence

Profiles > Rules now opens a native dialog with the rule list, New Rule,
editing, Delete and in-dialog Restore. Rules use the existing
`/api/v1/edit/npc-profile-rule` API. The existing rule editor remains linked.

Supported fields are label, enabled, priority, target profile, race, gender,
class, base/template plugin and local FormID. Lists follow priority descending,
then ID ascending. All target profiles are paged in. Saved and missing profile
IDs remain explicit. No registration, memory, gameplay or worker code changed.

The dialog states that rules affect only newly registered NPCs and that all
filled conditions must match. Updates send changed fields only. Inputs lock
during writes, failed validation retains drafts, and unknown outcomes prevent
retry. Closing or changing rules asks before discarding drafts or in-dialog
recovery. Disposal invalidates late responses; asynchronous rule reads do not
replace a newer selection.

Delete now submits all nine reviewed fields to the dedicated atomic
`/npc-profile-rule/{id}/reviewed` DELETE route. A conditional SQL statement
refuses changed or missing rules without deleting them; the earlier separate
browser check/delete race is closed. This is a current-value guard, not a
revision model or guarded rule save; see `profile-rule-delete-guard.md`. Restore
recreates the known-deleted rule through normal validation with a new ID, so
priority ties may change. Recovery exists only until this dialog is left or
closed, and the UI warns before discarding it. Unknown delete/restore outcomes
require checking the saved state; no automatic retry or duplicate restore.

Validation used the isolated migrated database and disposable rules. Create,
normalization, partial update, invalid-combination rejection, delete/read-404,
restore under a new ID, exact restored fields and unchanged existing NPC
records passed. Exact callback VM probes with form doubles covered untouched
saves, dirty-only bodies, pending input locking, unknown draft retention/no
retry, changed-record deletion refusal and delete/restore without the old ID.
Existing settings binding probes passed. Twelve HTTP route/byte comparisons
passed at root and two nested prefixes, plus JavaScript/PHP syntax/whitespace.
No new test files were committed.

These are not browser or DOM tests. Native dialog focus, Escape, keyboard,
backdrop, responsive layout and donor visual comparison remain unverified.
Donor regex, multiple alternatives per field, NPC-name/faction matching and
metadata actions have no CHIM 4 registration equivalent. The dialog identifies
those gaps; it does not translate them into different matching semantics.
No deployment, provider calls, in-game verification or full parity claimed.

## Bounded rule navigation

The original dialog requested at most 500 rules and offered no next page. Its
list now requests 50 rows with explicit offset and descending priority; the
existing edit API appends ascending ID order for ties. Previous/Next and Refresh
List update only the list, preserving the same open editor, dirty state,
unknown-write state and temporary deleted-rule recovery. Pending writes disable
list actions; paging itself performs no write or discard confirmation.

Page responses validate total/offset/limit, complete bounded row count, unique
IDs and required scalar metadata. Refused/malformed reads retain the previous
page and editor. Removing the last row on the last page repositions to the last
remaining page, with at most one reposition retry if concurrent changes shrink
the store again. Empty stores reset navigation. Closed/replaced dialogs ignore
late pages; disposal also stops further initial profile-choice reads.

External evidence under `chevo-web-profile-rule-pages/` in the controller's CHIM
artifacts:

- 18 full-module DOM scenarios cover beyond-500 reachability, exact detail IDs,
  full dirty-form preservation, deletion/recovery on the last page, read failures,
  invalid pages, duplicate/pending locks, late close/reopen responses, unknown
  writes/deletes, disposal, empty/shrinking stores and existing dirty-only/stale
  delete guards. A PostgreSQL-serialized page renders exact identities; a live
  nested-mount read/refresh performs no writes. Other mutations are mocked.
- 23 PostgreSQL checks against the existing EntityEditor in an owned temporary
  schema page all 701 rules in 15 reads, compare every ID to SQL priority/ID
  order, verify repeat tied-page order, out-of-range/empty responses and unchanged
  rule data. The shared browser fixture remains unchanged. The schema is dropped
  in cleanup. The 15 page reads took about 20 ms in this fixture, not a production
  capacity benchmark.
- 15 read-only HTTP route/asset/page checks pass at root, `/chevo` and nested
  mounts. JavaScript syntax and diff checks pass. No new test files, dependencies,
  schema, registration workers or API behavior are committed.

DOM focus, select, form and dialog behavior is simulated. Real-browser layout,
keyboard/Escape and network fault acceptance remain blocked by the Windows
browser URL-policy gate. Claude quota remains unavailable; the authorized Codex
fallback was used, with no independent-review claim. Profiles sidebar pagination
was delivered separately; the profile-choice follow-up is below. No production
deployment or merge.

## Bounded profile choices

The Rules dialog no longer downloads every profile before opening. It loads the
rule page first and reads only 50 profiles, ordered by ID, for the current form.
Previous/Next Profiles can reach the full catalog; Refresh Profiles starts at
the first page. Changing rule-list pages keeps the same editor and choice page.

The current selected ID stays pinned when outside the choice page. This is not
proof that an off-page profile exists, and it is not labeled missing. Paging
does not change any draft field, dirty state, saved assignment or recovery data.
Choice selection is captured when a read completes, preserving user changes
made during that read. A blank choice stays blank, with no automatic assignment.
The selected option is deduplicated when it enters the current page.

The client checks exact page shape, identities, labels and stable ID order before
replacing choices. Read failure retains prior options/selection and permits retry.
Pending reads suppress duplicate requests; replaced/closed/disposed forms ignore
late replies. Pending writes and deleted-rule recovery lock choice navigation.
One removed-last-page reposition is allowed. There is no API/schema, registration
or existing-NPC reassignment change, and no new dependency or test file.

External evidence: `artifacts/chevo-web-rule-profile-picker-pages` in CHIM.
Twenty-five full-module DOM scenarios pass: the existing 18 rule-list/save/delete/
recovery scenarios plus seven picker scenarios using 701 profiles. Coverage
includes off-page selection, literal labels, complete navigation, draft retention,
unrelated-field PATCH without reassignment, later-page selection saved by exact
ID, blank selection, invalid/failed reads and late old-form responses. Writes are
mocked; the existing live nested native read/refresh remains read-only.
Twelve HTTP checks verify the actual Profiles route, exact served script and
native 50-row profile-page metadata at root and nested mounts. JavaScript syntax
and diff checks pass. DOM select/focus/form behavior remains simulated; browser
acceptance and independent review remain open. The recorded browser URL-policy
gate and Claude quota fallback are unchanged. No production deployment or merge.

The later NPC assigned-profile filter found that native profile labels may be
null. Both choice pickers now accept that valid shape and display Profile #ID
instead of refusing the whole page. The 25-scenario Rules regression passes
with a null label among 701 choices; see `npc-actions.md` and controller
`artifacts/chevo-web-npc-profile-filter/rules-regression-dom.json`.
