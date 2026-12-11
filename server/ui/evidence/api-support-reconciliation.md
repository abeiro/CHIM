# API support evidence reconciliation

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
`donor-api-evidence.csv` joins all 29 API-support inventory files to pinned hashes
and existing workflow evidence. Each hash was re-read from the pinned Git blob
and matched against the original support inventory. Evidence paths exist, and
the source set has no duplicates or missing rows.

`focused-source-contract` means a recent bounded source/helper trace;
`workflow-reference` means an earlier workflow assessment is the evidence entry.
Neither means every branch, field, caller, visibility condition, dependency or
native behavior passed. This is file-to-evidence accounting, not a completed API
port. The 41 command-support file reconciliation remains separate.

## Relationship batch wrapper and extension dependency

`ui/api/relationship_batch_build.php` bootstraps the donor and includes
`ext/relationship_system/batch_build.php`. The extension dispatches status,
stats, list, process, infer and cancel actions. Its comments describe POST for
mutations, but the inspected dispatch does not itself enforce request method.

Processing converts legacy relationship text through a model helper, per NPC or
batch. Inference traverses NPCs with relationship metadata. Cancellation stores
a shared flag, checked before a batch and between NPCs; it does not establish
interruption/rollback of an in-flight model call or prior writes. No native
directed-pair editor acceptance can stand in for this workflow.

Two extracted function groups passed with a fake database: a pending string
cancel flag is consumed before model initialization; integer one does not match
that strict string check, and a missing connector then returns an error before
loading the model helper. The six dispatcher identities and out-of-tree source
hash are retained externally. No full wrapper, model helper, real database,
conversion or inference ran.

The user choice is pending: keep bulk generation blocked or plan a separate
scoped/reviewed generation and inference contract. Native pair revisions, shared
state ownership, cancellation, model/output validation and recovery must be
defined before adding a bulk button. Legacy method/flag behavior is evidence,
not a design to reproduce automatically.

External `chevo-web-api-reconciliation` retains source joins, dispatcher hash and
`batch-results.json`. Other support buckets, complete handler semantics, target
integration, independent review and native/browser/game acceptance remain open.
Documentation only; no merge, deployment or runtime changes.
