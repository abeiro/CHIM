# Descriptions port

## Donor action map

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/description_upload.php`.

| Donor action | CHIM 4 contract | Current status |
| --- | --- | --- |
| Combined table, search, A–Z | `ItemDescriptionAdmin::page` | Dedicated screen, 50-row pages, retained filters |
| Add/edit one custom row | Exact-key detail and revision-guarded PUT | Current-key review, separate supplied/custom text, explicit null controls |
| CSV upload upserts | Atomic native import preview/apply | UTF-8 four-column CSV or native JSON; complete row/replacement review and explicit apply |
| Export custom CSV | Complete native authored export | CSV with explicit null-loss warning; complete JSON backup also available |
| Example CSV | Four columns: plugin, baseid, name, description | Download with two donor example rows |
| Factory reset override table | Complete backup/reset preview and digest-guarded apply | Complete paged review, backup download request required, explicit confirmation |

The donor does not have per-row Delete. The new guarded custom removal endpoint
supports restoring supplied text and is scoped to one reviewed override. Supplied
rows are immutable through this contract. Donor wildcard keys cannot be silently
converted to exact CHIM 4 identities; CSV review must refuse them and explain why.
Do not strip a runtime load-order byte or infer plugin identity from an item name.

The admin list follows donor whole-row display-name precedence while retaining
both text layers. Runtime prompt precedence is the existing nonblank custom text
fallback, not a new SQL coalesce rule. No gameplay path calls this adapter.

## Backend evidence

Focused external probes in the isolated PostgreSQL UTF-8 database, using the
existing temporary-schema harness (each schema dropped afterwards):

- 55 PostgreSQL checks: exact identity, UTF-8/null/blank/CRLF preservation,
  supplied/custom detail, literal search, alphabet/paging, stale single revisions,
  changed import input/saved membership, complete export, no-op timestamps,
  import/reset/backup roundtrip, invalid inputs, oversized reads/transfers,
  real trigger-induced later failure rolling back earlier writes, unchanged
  supplied catalog, and transaction cleanup.
- 10 concurrency/boundary checks: a separate PHP process pauses a real import
  after its write lock; concurrent SQL INSERT/UPDATE/DELETE all time out until
  the import is released, then the import succeeds. Complete 2,000-row transfer
  passes; merged overflow and a 2,001-row export/reset refuse without truncation;
  the over-limit set remains pageable.
- SQLite mapped-schema create/filter/detail/export/reset/import roundtrip passes.
- 29 HTTP routing/read/preview/refusal checks on isolated port 55983, including a
  nested mount, unknown fields/methods, stale digests and unchanged export before
  and after. The isolated public description tables were empty; successful
  writes and populated reads were exercised in temporary-schema PHP probes,
  not claimed as successful HTTP writes.
- Existing `edit,references` suites: 72 tests, 484 assertions passed.
- Changed PHP syntax checks and `git diff --check` pass.

Temporary-schema 2,000-row export plus unchanged-import preview measured 12.06 ms
on the local PostgreSQL instance; this is a single diagnostic measurement, not
a performance guarantee. The base has no equivalent admin operation. Existing
prompt lookup methods and catalog import writes are unchanged; the new work runs
only on explicit admin requests. No migration or new dependency is required.

External evidence: `D:/build/chevo-web-description-admin/` (`probe.php`,
`results.json`, `concurrency.php`, `concurrency-results.json`, `sqlite.php`,
`http.cjs`, `http-results.json`, `checks.sh`, `regress.sh`). No probe/test harness
or runtime data is added to the repository.

## Remaining gates

No new browser acceptance or screenshots: official Windows Computer Use
stopped because browser URL policy enforcement is unsupported. No bypass was
attempted. Claude Opus 5.5 remains quota-limited; Codex used the user-authorized
fallback, so there is no independent Claude review. No production deployment,
merge, provider call or native game test was performed. Rig testing is excluded
by the current task authorization.

## Screen evidence

The screen uses existing shell routes at `/ui/configuration?tab=items`; root,
`/chevo` and nested mounts serve its assets correctly. The generic editor remains
reachable through legacy entity hash links. Biography implementation files and
all backend behavior remain unchanged in the screen slice.

External focused validation under `D:/build/chevo-web-descriptions-ui/`:

- 18 transfer checks: UTF-8/BOM, donor quoting/backslash convention, quoted comma
  and multiline text, JSON null/blank preservation, explicit CSV null loss,
  malformed files, wrong columns/format, byte and row limits, example validity,
  and refusal to guess wildcard identity.
- 18 DOM simulation scenarios using rendered templates, a live empty read and
  mocked populated reads/write outcomes: literal escaped text, filter/page
  preservation, fresh revisions, unchanged CRLF and null values, pending duplicate
  and Close/Escape guards, stale draft retention, uncertain/malformed success
  responses, reviewed new-key creation, 53-row import review pages (50/3),
  digest-bound apply, stale re-review/reconfirmation, reset backup gating, empty
  reset, exports/examples, aborted late reads, disposed pages, invalid URL options,
  legacy hash routing, full Unicode character limits, unknown transfer outcomes,
  and preview failures. These are DOM simulations, not real-browser acceptance.
- 18 HTTP page/asset/mount and adjacent biography/Oghma/profile route checks pass.
  One initial Windows Node HTTP client run hit an internal parser assertion; the
  same checks passed using the standard plain HTTP client, without changing or
  restarting the server.
- JavaScript syntax, PHP route lint and `git diff --check` pass.

The API's successful writes, concurrency and rollback are covered by the
temporary-schema PostgreSQL probes above. Screen writes were mocked; no claim
of successful browser writes is made. Responsive CSS scopes table scrolling,
dialog box sizing and narrow form stacking, but visual/narrow viewport and native
keyboard/focus acceptance remain pending the browser capability gate. Source
inspection and a DOM model cannot prove those gates.

Only explicit admin actions fetch complete transfers; browsing fetches one
50-row page and performs no polling. Review renders 50 rows at a time. No runtime
prompt, registration, provider or worker path calls the UI. There is no new
dependency, production deployment, merge or independent Claude review.
