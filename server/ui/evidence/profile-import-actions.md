# Profile import post-actions

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/core/core_profiles.php`. These are nested actions beyond uploading a profile.

The import handler reads independent `make_default_npc`,
`migrate_old_default_npcs` and `assign_slot` inputs. Slot is empty or 1–4.
It begins a transaction, captures the previous default NPC profile, imports
profile/connector data, optionally promotes the new default, and separately
reassigns NPCs before committing. This source trace does not validate every
transitive import method or transaction/recovery outcome.

The reassignment predicate includes all null profile assignments and, when a
previous default exists, every exact assignment to that ID. The reassignment
checkbox is not conditional on the make-default checkbox. Count is read before
the UPDATE; it is not an affected-row proof or a stable reviewed destination set.
The branch does not narrow by playthrough, NPC lock or user-selected identities.

Native profile transfer deliberately creates only the selected profile fields,
explicitly mapped connectors and behavior overrides. It does not implement
donor connector/key package import, default promotion, bulk NPC reassignment or
slot assignment during transfer. An editable native slot field is not a promise
of donor game-wheel behavior. Existing default-switch ownership remains separate.

The user choice for bulk import reassignment is pending: keep it blocked or plan
a reviewed atomic import/reassignment workflow. No existing native CRUD calls
are chained to imitate the donor transaction. Any plan must define complete
affected identities, concurrent changes, inherited versus explicit assignments,
default activation, review/recovery and partial failure.

Three extracted fake-DB groups passed: previous-default-plus-null predicate,
null-only predicate without a previous default, and no queries when migration
is unchecked. External `chevo-web-profile-import-actions` retains the pinned
hash, branch and `results.json`. No real import, transaction, promotion, NPC
assignment, provider or browser operation ran. Independent review and native
acceptance remain open; documentation only, no merge or deployment.
