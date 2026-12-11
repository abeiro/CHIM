# NPC assigned-profile name picker

The pinned donor `ui/core/npc_master.php` has an assigned-profile select at
lines 2896 onward. Native NPCs already have nullable profile_id and the generic
record update supports assignment; the form previously offered its numeric ID.
The editor now adds a name picker beside that same submitted control.

## Behavior and native boundary

The chooser stays collapsed until opened. It uses the existing 50-row profile
pages ordered by ID, with Previous/Next and first-page Refresh. No complete
catalog is loaded merely to open an NPC or change a tab. The lookup select has
no name, so it cannot add a second field to the record payload. Choosing a profile
updates the existing numeric control and its ordinary dirty state; only the
record's Save writes the assignment. Saved effective settings/connectors remain
under their current saved-state contract until then.

Default profile (no assignment) explicitly clears the nullable column. It does
not pin the current default ID into the NPC. Existing/off-page IDs remain selected
without claiming they were deleted or verified by the current page. A direct ID
edit stays synchronized with one temporary pin. Blank/null labels use Profile
#ID; names render literally. The full page shape, ordered IDs and native positive
integer range are checked before replacement. Invalid/incomplete pages and read
errors retain previous choices and the assignment draft. A stale page can correct
once to the current last page. There is no lookup polling.

The list-filter picker and record picker share their existing bounded reader;
their empty choices remain distinct (Any profile vs no assignment). During a
record save, a late lookup cannot re-enable controls or change the submitted
choice. Save failure restores picker controls. A choice made during an ordinary
pending read is retained; responses for a retired form are ignored. Create can
use the picker over its nullable field; read-only records gain no assignment
control. This does not accept complete NPC Create parity.

Changed record IDs must be canonical positive integers within 2147483647 or
empty for default. Exponent, leading-zero, negative, zero and oversized edits
are refused before generic integer parsing, revealing General for correction.
Unchanged existing values are not normalized or rewritten.

Assignment still uses the current native record update, reference validation and
profile-deletion protection. This UI does not add expected_profile_id, an
assignment revision, a registration rule, bulk reassignment or new concurrency
guarantees for competing assignment writers. In particular, a choice-page read
does not make the assignment a compare-and-swap operation. No runtime, schema or
API change is made by this slice.

## Verification and gates

Controller artifacts: `artifacts/chevo-web-npc-assigned-profile-picker` in CHIM.

- 61 full-client simulated DOM scenarios pass: previous 49 plus twelve picker
  groups. They cover lazy/unnamed controls, all 701 profiles across fifteen pages,
  off-page/current IDs, nullable labels, exact changed-field payload, raw typing,
  selection during reads, unrelated drafts, failures/malformed pages/IDs, late
  Cancel replies, invalid edited IDs, empty catalog/default clearing, read-only/
  Create behavior and a lookup completing during a pending/refused save. Forms,
  events and focus remain simulated.
- Three actual full-client DOM-to-HTTP saves use a uniquely owned PostgreSQL
  schema: assign another profile, clear to default, and restore the original.
  Each is preceded by unique-fixture proof and contains only the typed profile_id
  (integer/null). Four fixture checks confirm identity, whole NPC restoration,
  unchanged owned profiles and unchanged shared NPC fields. Temporary server is
  stopped and schema dropped; no listener remains on its port.
- 21 read-only root/nested HTTP checks cover exact current scripts/styles,
  dependency order, native NPC reads and bounded native profile choices. Script
  syntax and diff checks pass. No repository tests or dependencies added.

Claude quota was unavailable; authorized Codex fallback used. Independent review
and actual browser select, responsive layout, keyboard/focus, Back/reload and
unsaved navigation acceptance remain open under the recorded URL-policy gate.
No merge, production deployment, provider or native-game test.
