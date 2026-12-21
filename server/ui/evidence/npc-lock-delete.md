# NPC Lock and deletion contract

> Historical development evidence. For current database setup and recovery, see [server releases](../../SERVER-RELEASES.md).

Audited against donor commit `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`
and native source `fa8a298b3d56323580b50cbb520926d1c6b5fb4e`.
This is a verified parity gap, not an implemented protection feature.

## Donor actions

In `ui/core/npc_master.php`:

- Lines 818–839 toggle `lock_profile`, optionally accepting an explicit value.
  The handler has no reviewed-value comparison.
- Card links at lines 1642 and 4765 explicitly promise that locked profiles are
  protected from history pullback when loading saves.
- The individual Delete handler at line 1087 reads the record and refuses it
  when locked. That separate read is not an atomic concurrency guarantee.
- Bulk Unlock at line 841 excludes ID 1 and normalized name The Narrator.
  Bulk Delete at line 867 excludes those identities and locked records.
- The auto-lock setting defaults on and sets the flag during profile saves.
  It is a distinct action, not merely another card toggle.

These are source observations. Donor runtime behavior was not executed here.

## Native behavior

`AbstractNpc` stores an integer `lock_profile`, default zero. The biography
importer checks it after locking the NPC row (`NpcBiographyImportDAO`, lines
211–229); registration-time reusable templates also check it
(`NpcBiographyApplicationDAO`, lines 86–92). They refuse nonzero flags.

The generic `EntityEditor::update()` does not interpret this flag as protection.
`EntityEditor::delete()` at line 1133 has profile/connector reference guards and
actor-link handling, but no NPC lock guard. The existing generic editor exposes
these native operations. No new card Lock or Delete control is added by this
audit, and existing editor behavior is unchanged.

`PlaythroughDAO::saveRows()` captures whole NPC rows. `restoreRows()` restores
saved columns without a lock predicate; `npcColumns()` includes every column
except the primary key. A locked NPC can therefore have its authored fields
restored on load. This contradicts the donor card tooltip; copying that tooltip
would claim a guarantee CHIM 4 does not provide.

Deletion is also more than removing a card. Migrations declare cascading NPC
references from actor links (`Version20261028130000`), save history
(`Version20261028150000`), Custom text (`Version20261106150000`) and biography
application receipts (`Version20261114020000`). This is source evidence of
declared dependencies, not a complete deployed-schema/cascade replay. Recreating
a profile with a new ID does not reconstruct those records or actor ownership.
The native narrator subsystem uses its own scoped identities; neither NPC ID 1
nor a display name is an authorized substitute for a native reserved identity.

## Evidence

External controller artifacts: `artifacts/chim-web-npc-lock-contract` in CHIM.
Seven checks execute current generic editor and save/load DAO paths in a uniquely
owned PostgreSQL test schema:

1. Verify the owned schema before fixture writes.
2. Read the fixture with `lock_profile=1` through the generic editor.
3. Edit its personality while the flag stays set.
4. Load its saved state and observe the original personality restored while
   the flag stays set.
5. Delete the locked fixture through the generic editor.
6. Compare every shared public NPC field and confirm no change.
7. Confirm the owned schema was dropped in cleanup.

The test schema is generated from mappings; the probe does not accept deployed
foreign-key cascade behavior, HTTP routing, browser interaction or gameplay.
No repository test file, production data, provider request or runtime worker is
changed. These checks establish current behavior rather than desired protection.

## Required decisions and implementation boundaries

The user was asked whether to expose a guarded toggle with explicitly limited
biography scope or hold the control for a broader runtime protection contract.
That decision remains pending. A biography-only toggle would not satisfy donor
history/deletion parity; those actions must remain recorded as blockers.

Full parity requires an owner-approved contract for history restoration, manual
editing, biography application, automatic locking and deletion. It must define
which fields remain outside rewind, how locks interact with concurrent save/load
and workers, and how reserved or active owners are identified. Preserve the
runtime owner's transaction/control ordering; a card-only flag write is not a
replacement for those rules.

Before destructive card or bulk controls ship, provide an atomic server guard
for the reviewed lock/identity/reference state, complete dependency preview,
explicit confirmation and a recovery contract. Bulk operations additionally need
a fixed reviewed target set and all-or-nothing application or explicit recovery.
Do not implement them as unguarded generic CRUD loops. Independent review and
real-browser acceptance remain separate gates. No merge or production deployment.
