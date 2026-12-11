# NPC evolution reports and storage statistics

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/core/npc_report.php` and `ui/playthrough_stats.php`. Their names
do not establish a simple NPC export or gameplay-counter projection.

## Generated evolution report

The report resolves an NPC ID, then queries legacy history by NPC name. It keeps
the first history row for each distinct personality, combining background and
personality text. Consequently this is not an exhaustive field/version diff:
background-only changes with unchanged personality do not get their own row.

When the legacy Background & Memory task route is enabled, the page sends that
history to its model with instructions to write an evolution report and a
4096-token output budget. It renders the returned text with a small escaped
bold/bullet renderer. Opening the report is generation, not a passive record
download; the inspected handler does not provide an explicit report-store,
revision or cancellation contract.

The user chose to keep evolution reports blocked. Native current NPC fields and
save/load history do not supply this name-based evolution history or its model
consumer. No history store, generation action or report export is added. Any
future separately authorized workflow would need stable NPC/playthrough/version
identity, selected evidence, model ownership, explicit initiation, privacy,
result provenance and failure/recovery.
The existing NPC History tab remains explicit about unavailable evolution reports.

## Database/storage estimates

The statistics page uses planner live-row estimates for legacy events/Oghma,
marks them approximate and retains null when unavailable. Its game date derives
from the maximum legacy event game timestamp. It also reads catalog relation
sizes, separating legacy diagnostics, active public data, saved schema copies,
inline dumps and other storage. These are not exact gameplay counters or native
per-playthrough table semantics. Failure to build storage metadata leaves it null.

A native projection needs current storage ownership/scope, estimate provenance
and honest missing/zero handling. It must not copy the donor's schema/dump layout
or relabel recorded Home status as measured storage. Existing retention and
database-administration decisions remain separate.

## Bounded evidence

Four pure/fake-database groups passed: report HTML is escaped before supported
formatting; bold/bullet rendering works; failed metadata queries return null;
negative size fixtures clamp to zero. These do not test model generation,
historical query completeness, live estimates or native storage.

External `chevo-web-report-stats-contract` retains two pinned hashes and
`pure-results.json`. No real history, database-size metadata, provider or report
generation was read/run. Independent review and native/browser/game acceptance
remain open. Documentation only; no merge or deployment.
