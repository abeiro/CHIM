# NPC candidate inventory classification

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Native snapshot: draft stack through
`47eb63815bf7298868276cd121b9a7b754d17fb9`.

[`npc-candidates.csv`](npc-candidates.csv) assigns each of the original 114
candidate rows from exactly `ui/core/npc_master.php` to one of 25 workflow groups
and an existing evidence document. Every original candidate matches its pinned
source line exactly; no candidate is silently omitted or counted twice.

This closes classification of that candidate set, not NPC parity or exhaustive
discovery. The original scanner matched buttons, forms, links and fetch calls
only in PHP/HTML. It excluded standalone JavaScript and did not inventory every
scalar field, checkbox, event listener or dynamically constructed interaction.
The header link to npc_master.php is a different source row and is excluded.

## Reading the states

| Workflow state | Candidate rows | Meaning |
| --- | ---: | --- |
| delivered-source | 21 | The linked native slice supplies the corresponding alphabet, pager, Favorite or tab organization. Its documented browser/review limits remain open. |
| partial | 20 | A supported native component exists, but it does not complete the donor workflow or all fields. |
| blocked | 71 | The workflow needs an unresolved runtime, identity, asset, authoring, concurrency or recovery contract. |
| structural | 2 | Form containers, not additional independent user actions. |

These are source-row counts, not counts of unique features, accepted actions,
missing controls or test cases. A group's state also applies to its auxiliary
fetch/close/retry rows; it does not mean a Close button itself requires a new
runtime contract. Repeated card renderers and event bindings remain separate
source witnesses to the same workflow.

Notable boundaries retained by the classification:

- Native form Save/Create is partial because the full donor field set and
  actor registration/spawning semantics differ.
- Reusable biography templates do not complete the donor template-to-NPC draft,
  optional-field application or direct existing-NPC replacement workflow.
- Existing voice preview does not prove parity with every donor filter sample,
  provider and actual heard-audio path.
- Modal close/read/retry organization does not imply all iframe/navigation,
  unsaved-edit or failed-load behavior is accepted.
- Lock/delete, direct transfer, bulk relationships/profile switching,
  portrait/appearance generation, biography reset, diary, profile-version
  restore/evolution and Background Life remain explicit workflow gaps.

## Verification and next evidence

Controller artifacts: `artifacts/chevo-web-npc-candidate-classification` in CHIM.
The source-line, unique assignment, exact 114-row coverage and evidence-link
checks pass. The reviewed classification does not execute donor handlers,
replay donor data, prove native writes or validate browser/game behavior.

The remaining full-port audit must expand discovery beyond the original
PHP/HTML scanner, verify each workflow's actual handler and native contract,
and satisfy the linked acceptance gates. No product code, test/dependency,
worker, production deployment or merge changes are included here.
