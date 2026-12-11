# Core entity alignment plan

Status: all three batches are implemented on branch
`codex/core-entity-architecture` and validated on disposable PostgreSQL (see
[Implementation state](#implementation-state)). They are not merged, and the
rename migration is not applied to any installation. Until both happen, the
exceptions below remain real.

## Source and ownership

Reviewed chevo unstable `e4a350598254f4f858732bf36c45b585d7d877dd`.
The plugin accesses the server API and needs no table-name changes.
Claude Opus 5.5 independently reviewed this plan (session
`a1dcfdd4-90a7-494d-b8b0-591ed6b29084`).

At review time open PRs 272 (ConfigManager projection) and 279 (NPC UI)
do not own the proposed entity files. The fetched memory-workers branch and
the two newest claude branches inspected had no commits ahead of unstable.
This does not establish that unpublished collaborator work is absent.
Refresh branches, PR files and assigned ownership before each implementation
batch. Preserve Abeiro's memory, MiniMe, workers and settings work. Do not
change generic editor permissions or expose internal records in its catalog.

## Exceptions at e4a3505

43 mapped tables exist: 42 use `core_`; `AbstractServer` maps `server`.
Eight active domain tables have no Abstract mapping:

| Tables | Existing persistence owner | Mapping concern |
| --- | --- | --- |
| `core_relationship_checkpoint` | RelationshipCheckpointDAO | UUID identity; immutable save-referenced state |
| `core_relationship_session` | RelationshipSessionDAO | Boolean singleton primary key; unique grant identifier |
| `core_relationship_output_proof` | RelationshipSessionDAO | Composite identity and cascading grant reference |
| `core_relationship_batch` | RelationshipBatchDAO | Composite identity; atomic leases and attempts |
| `core_narrator_definition`, `core_narrator_transcript`, `core_narrator_checkpoint`, `core_narrator_generation` | NarratorDAO | Composite identifiers, branch links, JSON state and generation claims |

(Audit snapshot. Batches 1 and 2 below have since mapped all eight, and
NarratorCheckpoints now reaches NarratorDAO only through `NarratorBranches`.)

Narrator tables added later stay outside the mappings by design: the offline
authoring tables `core_narrator_authored`, `core_narrator_observed` and
`core_narrator_draft` (NarratorAuthoredDAO; JSON checks and triggers no mapping
can express). `PostgresTestSchema` creates them from their migrations.
`core_narrator_generation` later gained `session_id`, `cancelled` and
`claimed_at` (Version20261202130000), which its mapping declares; claims are
still written only through NarratorDAO.

The 18 tables archived by Version20261106120000 and the retired core_book_read
table are not active gaps. Leave archives, migration bookkeeping, temporary
loader tables and separately owned plugin tables alone. This is not a
project to map every historical table or every specialized search column.

## Implementation batches after approval

1. **Relationship mappings.** Prove the Boolean singleton and composite IDs
   can be mapped without changing keys. Add the mapped bases and thin system
   classes following existing conventions. Keep existing wrapper APIs and
   all locks, atomic claims, caps, retries and cascading relationships. No
   table rename, recreation, row update or feature change is required.
2. **Narrator mappings and boundary.** Add the four mappings and system
   classes, preserving immutable branches and checkpoint tokens. Replace
   the manager's direct DAO construction with a system-layer entry point.
   Reuse the caller's shared transaction. Do not alter narrator behavior,
   private history, save restoration or generation cancellation.
3. **Server naming migration.** Plan an atomic `server` to `core_server`
   rename together with AbstractServer and direct SQL references (including
   EntityEditor and install instructions). Preserve the public API route
   name `server`. Leave historical migrations unchanged. Schedule deployment
   separately: stop writers for a coordinated maintenance migration; old
   binaries require the reverse rename before rollback. Preserve IDs,
   sequence state and ownership, constraints, grants, indexes and data.
   Renaming constraint or sequence labels is optional and must not cause
   recreation. Inspect actual dependencies first; refuse conflicting names.

Each batch gets one owner and an isolated checkout. Shared database bootstrap,
save-state code and editor SQL need a fresh overlap check before touching them.
Do not use this task to repair unrelated pre-existing DAO boundary drift.

## Mapping and transaction requirements

- Use the installed Doctrine version's supported mappings and existing type
  conventions: UUID, JSONB, fixed strings and microsecond timestamps. Prove
  their round trips with the actual schema, including nullability and defaults.
- Preserve database-generated values; choose insert/update mapping flags per
  column rather than marking every defaulted field immutable.
- Keep lock-sensitive reads and writes in existing DBAL DAO operations.
  Do not replace atomic SQL with ORM read-modify-flush sequences.
- Avoid managed entities becoming stale after DBAL writes. Use the existing
  untracked-copy pattern and narrowly refresh or detach affected instances
  where needed. Do not clear unrelated managed state or add an inner flush.
- Do not register these internal tables as generic editable resources.
- Mapping validation is separate from schema-tool output. Never apply an
  automatic schema update. Inspect any generated schema diff for destructive
  changes to unmapped constraints, defaults, indexes or specialized columns.

## Data-preservation acceptance

Use disposable PostgreSQL data and the real migrations, not an ORM-generated
schema that silently omits checks or cascades. Before and after each batch:

1. Compare every stored column by stable primary key, plus row counts. Include
   JSON content, timestamps, nulls, tokens and foreign-key values. Counts alone
   do not establish parity; use deterministic per-row comparison or hashes.
2. Compare constraints, indexes, grants and sequence properties/state. For the
   rename, permit only explicitly planned object-name differences. Check the
   next generated ID against the sequence's actual increment and is_called
   state, rather than assuming last_value plus one.
3. Prove checkpoint retries/collisions, generation claim duplication, lease
   and proof caps, revoke cascades and save/load restoration remain unchanged.
4. Confirm the first two batches require no migration or stored-row rewrite.
   Run existing focused relationship, narrator, dialogue and save checks;
   add only narrowly necessary regression coverage in existing suites.
5. Rehearse server rename up/down/up on a disposable populated database.
   Verify recorded server status through the unchanged API and demonstrate
   backup restoration. This is not authority to touch the live installation.

If Boolean/composite mapping cannot represent the current keys, stop that
batch and report the exact limitation. Do not change persistent identity to
make an ORM test pass. Existing data and collaborator behavior take priority.

## Documentation versus completion

The rule in PLAN.MD is effective for new design work. The exceptions above
remain real until reviewed implementation is merged and the relevant schema
migration is applied. Documentation updates alone do not close those gaps.

## Implementation state

**Batches 1 and 2 (no migration, no row change).** Eight read-only mappings in
`core/entities/base`: `AbstractRelationship{Checkpoint,Session,OutputProof,Batch}`
and `AbstractNarrator{Definition,Transcript,Checkpoint,Generation}`. Each uses
`#[ORM\Entity(readOnly: true)]`, scalar columns only (no associations, so the
schema tool never owns the foreign keys) and the real constraint and index
names. The session key is the Boolean `singleton` column, mapped as the
identifier without change. Each other table keeps its existing key.
Database-owned timestamps are `insertable: false, updatable: false` and declare
the real `now()` / `clock_timestamp()` expressions.

The application-facing classes in `core/entities/system` are thin:
`RelationshipCheckpointRecord` (named apart from the decoded value object),
`RelationshipOutputProof`, `RelationshipBatch`, `NarratorDefinition`,
`NarratorTranscript`, `NarratorCheckpoint` and `NarratorGeneration`.
`RelationshipSession` now extends its mapping and keeps its static API.
`NarratorBranches::open()` replaces the manager's direct `NarratorDAO`
construction; it uses the shared connection, so every call stays inside the
caller's `withActivePlaythrough` transaction. All four DAOs are unchanged: no
new ORM write or flush path, no `clear()`, and nothing is added to the edit
API catalog. `PostgresTestSchema` now creates these eight tables by running
their own migrations, so tests see the real CHECKs, cascades and defaults.

**Batch 3.** `Version20261115090000` renames `public.server` to
`core_server` inside the migration transaction after an `ACCESS EXCLUSIVE`
lock. It refuses, leaving everything unchanged, when the source is not an
ordinary table, when any relation or type already uses the target name, when
the table takes part in inheritance or partitioning, or when a non-plugin
function in `public` names the table in its text. `down()` is the same rename
reversed. `server_id_seq` and `server_pkey` keep their names and OIDs. The row
type follows the table name and keeps its OID. Historical migrations stay
unchanged. `AbstractServer`,
`EntityEditor::recordedServerStatus()` and `install.txt` use `core_server`; the
edit API entity stays `server`.

### Validation (disposable PostgreSQL 17, real migrations)

- Mapping validation passes for all eight classes and `AbstractServer`. Seeded
  rows written by the real DAOs hydrate field by field (JSON with Unicode,
  nulls and empty objects, microsecond timestamps, tokens); `find(true)` and
  composite `find()` return the same managed instance as `findAll()`. A DBAL
  write leaves a managed copy stale until `refresh()`; `detach()` removes only
  the detached row; a changed read-only entity is not written by `flush()`.
- Per-row hashes by primary key, counts, columns, constraints, foreign keys
  and cascade rules, indexes, triggers, owners, grants, OIDs and sequence
  state are identical before and after the mappings and the rename (only the
  migration ledger gains `Version20261115090000`).
- Baseline and new builds give identical results for checkpoint retry and
  collision, unknown-token loads, the 256 proof cap, the 32 batch cap, leases,
  the three-attempt limit and disposal, revoke cascades (checkpoints kept) and
  the narrator edit/input/retry/claimed-generation/resolve/select flows.
- Rename up/down/up gives identical fingerprints and identical
  `recorded-status` output; with `setval('server_id_seq', 41, false)` the next
  ORM insert gets id 41. A pre-rename `pg_dump` restores with identical rows,
  shape, grants and sequence state. A name collision, a function naming the
  table and a failure later in the same run each leave the database unchanged
  and the migration unrecorded.
- The schema tool's diff for these tables is still unsafe to apply: it drops
  the unmapped foreign keys, as it already does for other mapped tables with
  scalar references. Never run a schema update against an installation.

### Maintenance window and rollback order

1. Stop Apache, the worker supervisor and workers, and notify-server.
2. Take a `pg_dump -Fc` of the database.
3. Deploy the new build and run `migrate`. Until it runs, the status page lists
   the pending migration and its status save is skipped with a log line.
4. Start notify-server, the workers and Apache; check the status page.

To roll back, stop the same processes, run
`execute 'Chevo\Migrations\Version20261115090000' --down` with the new build
still in place (or restore the dump), then deploy the older build and start
the processes. An older build must never run against `core_server`. Batches
1 and 2 need no database step in either direction.
