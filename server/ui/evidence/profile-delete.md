# Profile deletion guard

The user selected blocking deletion of referenced profiles instead of clearing
assignments or attempting to restore them under a new profile ID.

The edit API now refuses the configured default profile and profiles referenced
by any current NPC or profile rule, including disabled rules. It holds a profile
row lock through the reference checks and deletion. PostgreSQL foreign-key
assignment locks serialize concurrent NPC/rule assignments against this lock.
The database schema and assignment writers are unchanged.

## Donor nested Delete & Replace

Pinned `ui/core/core_profiles.php` at HerikaServer
`748f62d48dfcc9519320bcfd9a585cb1cc23a4ab` has a separate default-profile
replacement picker. A numeric replacement must be positive, different and
readable. The handler promotes the replacement for each applicable default role
before deleting the original. It redirects on promotion/deletion failure and
contains no surrounding transaction or compensating promotion call. This is
handler-level ordering, not proof of the transitive methods' rollback behavior.

Three extracted fake-method checks passed: same-ID refusal before method calls,
both promotion calls before a narrator-promotion failure stops deletion, and
successful promotion calls preceding deletion refusal without compensation in
this handler. External `chevo-web-profile-replacement-contract` retains the
pinned hash, branch and `results.json`. No actual default or deletion changed.

The native port preserves the user's block-references/default policy. It does
not offer Delete & Replace, bulk reassignment, default promotion or recreation
recovery. Runtime default switching remains its separately pending ownership
decision; this nested action is not silently counted as ported by Delete.

## Runtime evidence

Focused checks ran against the isolated migrated PostgreSQL database and real
DELETE endpoint. Production data and services were untouched.

- Default, NPC-referenced and disabled-rule-referenced profiles returned 409.
- An unreferenced disposable profile returned 200 and was removed.
- Assignment first: an independent SQL transaction assigned the profile to an
  NPC and paused before commit. Endpoint deletion waited, then returned 409.
- Deletion first: a disposable database trigger paused the endpoint deletion
  after the guard. A concurrent NPC assignment waited, then failed its foreign
  key check after deletion committed. The NPC retained its previous assignment.
- The pause trigger/function were removed. The disposable NPC assignment was
  restored to null and the probe's profile rules were removed.

Results: `D:/build/chevo-web-profile-delete-guard/results.json`.
PHP lint and diff checks passed. No new test files or schema migrations.

## Scope and limits

This protects the edit API, including the existing generic editor. Direct SQL
deletion retains the database's existing SET NULL behavior. The race probes
used PostgreSQL, not another database engine. No full test-suite run is claimed.
The guard performs two existence queries and holds one profile row lock for the
delete transaction; no provider or worker path changes. No scale benchmark ran.

## Dedicated Profiles action

The port now has Delete beside its existing sidebar actions. A native dialog
names the saved profile and ID, explains permanence and reference guards, and
warns when unsaved edits would be discarded. Cancel has initial focus and Escape
closes the dialog. A refused deletion keeps the draft and allows correction.
Pending deletion locks page controls and duplicate submission; an unknown
outcome keeps editing/deletion paused until the saved list is checked. Success
clears the deleted record's drafts and returns to the profile list, with a list
link retained if automatic navigation is unavailable.

Browser checks used the integrated isolated runtime:

- Default-profile refusal showed the server error. Cancelling kept the exact
  prompt draft and restored editable controls. Escape cancellation also passed.
- The user explicitly approved permanent deletion of disposable profile 4.
  Its confirmation fit 390px: width 356px at x=17, with no page overflow.
- Confirming deletion returned to Profiles; the deleted profile was absent and
  the editor showed the first remaining profile. Browser error logs were empty.
- Screenshots are under `D:/build/chevo-web-profile-delete-ui/browser/`.

Exact-handler probes separately exercised refused, unknown and successful
responses, duplicate suppression and pending-control locks. These were VM
probes, not browser/network-fault tests. Syntax and diff checks passed. Browser
network-loss and slow-request keyboard checks remain unverified. The final
unknown-outcome copy was simplified after browser checks; that branch was
validated by the handler probe only.
