# Oghma administration port

## Confirmed product boundary

The user chose to preserve CHIM 4's additive Oghma model and expose supported
native actions, with incompatible donor actions explicitly blocked. The donor
is HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`, principally
`ui/oghma_upload.php`, `ui/oghma_reset.php` and `ui/oghma_audit.php`.

| Donor operation | Native CHIM 4 boundary | Port state |
| --- | --- | --- |
| Browse/search/category/sort, View | Supplied catalog and separate authored additions | Existing #114 adapter; further acceptance pending |
| Add/edit text and knowledge classes | Four additive authored fields; supplied text stays immutable | Existing #114 adapter; no factory replacement |
| Edit aliases/category/general tags | Catalog-only metadata | Explicit incompatible action; no authored metadata model |
| Delete/hide a supplied article, restore hidden | No hidden-factory state or replacement projection | Explicit incompatible action; no false Delete button |
| Custom row deletion / bulk custom reset | Existing `OghmaCustom::remove` under native Oghma lock | Separate management controls require complete review, exact backup download request and confirmation; browser acceptance pending |
| CSV import of rewritten whole articles | Native importer separates compatible appended text/tags from legacy rows needing human review | Read-only JSON/named-CSV conversion and explicit native-import review controls implemented; browser acceptance pending. Rewrites and metadata changes remain explicit review blockers |
| Native authored export/import | Existing native document preserves kind/source/provenance/timestamps and refuses conflicts | Complete opaque-text export and reviewed native import/recovery controls implemented; browser acceptance pending |
| Sync Factory Catalog | Existing fixed bundled validator and atomic import | Dedicated catalog status/review/collision/confirmed-sync page; browser acceptance pending |
| Dynamic quest CSV/create/edit/delete/reset | No supported quest-stage Oghma producer/storage contract | Explicit blocker; no substitution with ordinary articles |
| Audit and context rule operations | Native retrieval/access rules differ; no matching audit producer | Existing read preview is not a donor audit/history substitute |

Sync preserves native custom-only collision refusal and keeps supplied topics
absent from a newer package. It does not overwrite, hide, reclassify or discard
authored content to imitate the donor projection. These differences follow the
user's confirmed model choice.

## Catalog API evidence

The adapter validates only `OghmaImporter::BUNDLED_PACKAGE`; it accepts no path,
arbitrary package, upload or restore-hidden option. Apply revalidates the bundle
and checks a digest covering metadata, precise status, stored row checksums and
the collision/count plan under the existing native Oghma state-row lock. It then
invokes the existing native import. Matching sync is a true no-op.

External probes/results: `D:/build/chevo-web-oghma-catalog-admin/`.
Results were also preserved under the controller's CHIM artifacts directory
when D: reached zero free space. Publication continued from a new C: worktree;
the original D: checkout and runtime data were left in place.

- 27 PostgreSQL checks in a disposable schema: empty/populated status, stable
  read-only reviews, unsupported arguments, stale digests, custom-only collision
  refusal, late write failure rolling back articles and marker, full bundled
  apply, all 1,562 package rows compared field by field, authored text/tags/kinds/
  provenance/timestamps unchanged, older supplied topics retained, microsecond
  marker time, true no-op, and stale marker/checksum/custom-count changes.
  A full local apply measured 227.28 ms once; this is a diagnostic measurement.
- 8 real concurrency checks: a separate PHP process pauses an actual sync
  after taking the native lock. Native custom update/remove, native catalog
  import and status wait and time out; sync then completes after release.
  The excluded writers change no authored text and no transaction leaks.
- SQLite mapped-schema full 1,562-row preview/apply/status/no-op passes.
- 3 missing/malformed bundle checks use an exact importer copy in an external
  fixture directory, leaving the installed package untouched. Errors return a
  safe 400 before database access, emit no raw paths/output and restore the
  prior error handler.
- 23 HTTP read/preview/refusal checks, including a nested mount and unchanged
  public status. No successful HTTP sync or public catalog mutation is claimed.
- Existing `edit` suite: 19 tests, 378 assertions passed. Changed PHP syntax and
  `git diff --check` pass. No test harness or runtime dataset is committed.

No schema, dependency, runtime retrieval or native import behavior changes.
Status does not read the 2,020,610-byte article file; review/apply validate it
only on explicit admin requests. `in_sync` follows native stored-checksum rules,
not an independent audit of arbitrary SQL modifications. Authored field changes
that do not affect collision/count state are preserved, never written by sync.

## Remaining acceptance

Browser acceptance and independent review remain pending. Legacy conversion
controls are documented below; native JSON controls do not implement
whole-article replacement CSV.
Browser acceptance is unavailable: official Windows Computer Use stopped on
unsupported browser URL-policy enforcement. No bypass or new screenshots.
Claude Opus 5.5 is quota-limited; Codex used the user-authorized fallback without
independent Claude review. No production deployment, merge, provider invocation
or native/rig test; rig testing is outside current scope.

## Catalog screen evidence

`/ui/configuration?tab=oghma&view=catalog-admin` is separate from article browsing
and editing. Oghma's header links to it; it loads only `oghma-catalog.js`, while
ordinary Oghma pages retain `knowledge.js`. Page load performs one status read,
never a bundle review or import. The user explicitly requests validation, reviews
package metadata/counts/collisions, then confirms a single sync. Matching packages
and collisions cannot apply. Refresh retires earlier reviews and late reads.

Pending sync disables status/review/duplicate submission and protects navigation.
Known refusals consume the review and require fresh confirmation. Network/server
or unverifiable success responses block every further sync until page reload;
status refresh remains available without clearing that warning. The UI checks
response package identity, precise status, counts and authored-kind totals before
reporting success. No automatic sync/retry/polling is performed.

Focused external evidence under the controller's CHIM artifacts directory,
`chevo-web-oghma-catalog-ui/`:

- 14 DOM simulation scenarios: live precise status and selected navigation,
  explicit review, exact digest-only apply, pending duplicate/read/navigation
  guards, verified success and focus, matching no-op, 53 collisions in 50/3 pages
  with exact topic links, stale re-review/reconfirmation, network/500/malformed
  success uncertainty surviving status refresh, cancelled late reviews, disposed
  reads, status/validation/protocol failures, marker-only repair and refusal of
  an inconsistent matching claim, and legacy hash routing. Populated review and
  successful apply outcomes were mocked; these are not browser acceptance.
- 16 HTTP page/asset/mount/adjacent-route checks, including exact served asset
  bytes on root, `/chevo` and nested installations. Normal article/custom/new,
  biography and Descriptions pages retain their own templates/scripts.
- 6 PostgreSQL marker consistency checks: wrong package row count is not called
  in sync; explicit sync repairs only the marker while preserving every supplied
  article field/timestamp and authored row; subsequent matching sync is a true
  no-op. Review caught and fixed the missing count comparison in the new catalog
  adapter. The existing 27 focused PostgreSQL adapter checks were rerun and pass.
- JavaScript syntax, changed PHP lint and `git diff --check` pass. No test files,
  dependencies or datasets are added to the repository.

CSS scopes wrapped headers, long checksum/topic text and narrow stacked metadata.
Visual/narrow-viewport and native keyboard/focus acceptance remain unverified due
to the browser URL-policy gate. No screenshots, real UI sync, production deploy,
merge or independent Claude review are claimed. Native authored transfer/recovery
controls are documented below; the catalog screen alone is not full donor parity.

## Native authored transfer API evidence

The web adapter reuses the native importer with an optional read-only dry run;
existing callers still import by default. Conflicts refuse the entire document.
Preview shows native normalized values, freezes missing timestamps, and exposes
current timestamps for unchanged rows. The document and provenance are carried
as JSON text to preserve 64-bit integers through browsers. Values beyond native
64-bit precision, NULs and unknown fields are refused rather than converted.
Complete exports and resulting imports stay within native 5,000-row/16 MiB
bounds. The wrapper permits 33 MiB requests for escaped document text.

One/all removal uses the same native lock, a complete snapshot digest and an
exact native backup. It refuses rows whose backup cannot currently be recovered
under native rules. Recovery is explicit import, not a server tombstone; newer
rows or changed catalog kinds still refuse conflicts. Supplied data is never
removed. Timestamp instants and microseconds survive; exported timezone offsets
may reflect the database session's native representation.

Focused external probes in the controller's CHIM artifacts directory,
`chevo-web-oghma-custom-transfers/`:

- 44 PostgreSQL checks: read-only preview, native normalization, 64-bit/nested
  provenance, frozen timestamps, exact native roundtrip, unchanged-row timestamp
  rules, conflicts/stale snapshots/changed input, malformed fields and dates,
  precision/row/byte bounds, one/all removal, full-field backup restoration,
  unsupported saved provenance refusal, supplied-row preservation and cleanup.
- 15 real concurrency/rollback/boundary checks: paused import and removal hold
  the native lock against concurrent native authors; removal backup restores
  every row; later import/removal failures undo earlier writes; complete 5,000
  rows export and preview successfully; 5,001 rows refuse without truncation.
  The 5,000-row export plus removal preview took 414.97 ms once, with a 48 MiB
  process peak in this diagnostic fixture.
- SQLite mapped-schema native create/export/remove/recovery passes. This exposed
  an existing insert cast that coerced JSON objects to integers in SQLite;
  binding JSON to the target column fixes it and passes the PostgreSQL probes.
- 28 HTTP read/preview/refusal checks pass, including a nested mount and a
  16,268,349-byte native preview (450 rows) in 375 ms once. Complete public export
  text stayed unchanged except its generation time. No successful HTTP mutation
  or production dataset write was performed.
- The 27 focused catalog regression checks and existing `edit` suite (19 tests,
  378 assertions) pass. Changed PHP lint and `git diff --check` pass.

Native timestamp validation now rejects calendar rollover warnings instead of
silently changing invalid dates. No schema, dependency, retrieval, provider or
worker behavior changes. No test files or fixture datasets are committed. Native
transfer/removal controls are documented below; browser acceptance remains
pending. No deployment, merge
or independent Claude review is claimed.

## Authored management screen evidence

`/ui/configuration?tab=oghma&view=authored-admin` loads a separate script and has
no eager data requests. Browsing/editing and catalog management retain their own
scripts. Authored list/editor links prefill the exact removal topic, never an
alias; existing editor dirty-draft navigation protection stays active.

Native export/download and import/apply retain document text instead of
reserializing parsed numbers. Parsing inspects review fields; provenance is shown
from server JSON text, retaining 64-bit digits. The server owns normalization,
including noncanonical imported topics. Reviews compare visible fields and
identities to the normalized document or exact backup, display full native text,
provenance, timestamps/checksum metadata and page 50 rows at a time. One/all
removal cannot apply until its exact backup download is requested and the user
confirms possession of the file and permanent removal. No server deleted copy
is claimed. Recovery uses the same native import; incompatible rows still refuse.

Read cancellation/disposal invalidates late file/network responses. Pending
writes lock other actions and protect navigation. Known refusals consume the
review; unknown outcomes block all further writes until reload while preserving
read-only export and the warning. All-unchanged imports perform no redundant
apply. Source forms and supplied catalog operations are not repurposed.

Focused external evidence under the controller's CHIM artifacts directory,
`chevo-web-oghma-authored-ui/`:

- 18 DOM scenarios cover original-text export/download with exact 64-bit digits,
  53-row 50/3 paging, escaped fields, normalized/frozen import payloads, pending
  duplicate/cancel/navigation guards, backup-gated all/one removal, exact-topic
  refusal, stale re-review, network/500/unverifiable-result locks surviving export,
  unchanged timestamp/no-op rules, cancelled late reads, disposed file reads,
  invalid files/links/protocol, topic-change invalidation, legacy hash routing,
  and live native export/removal preview. Successful writes were mocked; the
  live scenario sends no apply.
- 2 DOM regressions check exact authored list/editor removal links on a nested
  installation and preservation of dirty-editor navigation protection.
- 25 HTTP page/asset/mount/adjacent-route checks include exact served source
  bytes at root, `/chevo` and nested paths, plus script isolation for normal,
  custom, catalog, new-entry, biography and Descriptions pages.
- 47 focused PostgreSQL transfer checks pass, including the existing 44 and
  three checks for full removal review fields and JSON-text provenance. The
  shared precision-safe row projection now serves import and removal previews.
- JavaScript syntax, changed PHP lint and `git diff --check` pass. No test files,
  dependencies or fixture datasets are committed.

Review DOM is bounded to 50 rows; complete data is fetched only after an explicit
export/review action, with no polling. Responsive styles wrap controls, long text
and provenance; visual/narrow-viewport/native keyboard acceptance remains blocked
by the Windows browser URL-policy gate. DOM simulation is not a browser pass.
No production deployment, merge, real UI write, native/rig proof or independent
Claude review is claimed.

## Read-only legacy conversion API

`POST /edit/oghma-legacy-review` adapts the native legacy sorter without changing
it or invoking a database writer. It returns complete additions/review documents
as JSON strings, preserving 64-bit provenance digits across the browser boundary.
Changed supplied aliases, retrieval phrases, general tags and categories go to
explicit review instead of being silently classified as unchanged or imported
only as provenance. Duplicate topics retain the native all-duplicates review
rule. Oversized additions documents are returned intact with a native-import
limit flag; this is not a partial import or a successful database validation.

The donor reference is the pinned `ui/oghma_upload.php` CSV operation. Its whole
article upsert, positional fallback and missing-column defaults are not copied:
the supported path requires named complete columns and reviewed native additive
conversion. Rewritten articles, unknown topics and metadata edits remain human
review items, consistent with the confirmed product boundary.

External evidence: `chevo-web-oghma-legacy-review/` in the controller's CHIM
artifacts. Initial probes reproduced native metadata-only edits reported as
unchanged and over-int64 numeric provenance converted to a floating value.
The web boundary prevents both cases without changing CLI behavior.

- 40 focused checks cover native classifications, immutable metadata alone/with
  appended text, duplicate reason union, exact int64, lossy-integer refusal,
  JSON/UTF-8/NUL validation, quoted CSV/BOM/header/shape/quoting validation,
  complete oversized conversion and 20,000-row review without truncation.
- 15 HTTP checks cover read-only conversion, subsequent native import preview,
  method/path/query/body refusals, nested mounts and unchanged authored export.
  No HTTP apply was requested.
- Equivalent 20,000-duplicate-row input was 40,440,001 bytes. Separate CLI probes
  measured native sorting at 92 ms / 108.6 MiB peak and web conversion at roughly
  430 ms / 248.6 MiB peak. The extra decoding, classification and complete output
  encoding are an explicit admin-only cost; these are fixture measurements,
  not production capacity proof. No gameplay, polling or eager-load path changes.

No schema, worker, retrieval, gameplay or CLI behavior changes. Conversion UI
controls are documented below; browser acceptance, independent review and
maximum-size HTTP capacity testing remain unverified. This API alone does not
complete the legacy-import UI port.

## Legacy conversion controls

Authored Transfers & Recovery includes a collapsible legacy-file panel. Choosing
JSON/CSV and a file does not fetch or convert; Review Legacy Conversion sends
the original decoded UTF-8 text to the read-only converter. Format/file changes
and cancellation discard prior review, including late file/network results.

Results validate document formats, catalog identity, counts, row identities,
review reasons and the native-import limit flag. Full changed rows are displayed
in pages of 50; raw spans retain numeric tokens rather than reserializing parsed
numbers. Both complete documents download as original server strings. When
blocked rows exist, the human-review download request and explicit compatible-only
selection gate the next native preview. There is no automatic import. The next
screen is the existing normalized native review with a separate digest-bound
apply confirmation. Conflict refusals remain reads; unknown later write outcomes
disable legacy controls along with other writes until reload.

Focused evidence under `chevo-web-oghma-legacy-ui/` in the controller's CHIM
artifacts: 17 DOM scenarios cover explicit original-file/format handling, exact
downloads and int64 display, mixed full-row 50/6 paging, subset/download gates,
normalized native apply payloads, unchanged-only and oversized results, format/
file invalidation, cancellation/disposal, UTF-8/size refusals, malformed responses,
read failures/conflicts, download failure and unknown-write locks. A live DOM
scenario converts mixed compatible/unknown rows, downloads exact provenance,
then validates the compatible native preview; it sends no apply. Other writes
are mocked. DOM select/focus/form behavior is simulated, not browser proof.

The prior 18 authored-transfer DOM scenarios and 25 HTTP mount/page/asset checks
also pass against these controls. JavaScript syntax and diff checks pass. Legacy
review shares existing wrapping styles and has no eager requests, polling or new
dependencies. Real-browser writes, visual/narrow-width/keyboard acceptance and
independent Claude review remain unverified. No production deployment or merge.
