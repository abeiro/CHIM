# Reusable NPC biographies

User-approved extension of the web port: retain reusable authored templates,
bind explicit actor/base identities and apply rules during registration while
preserving Custom text. Donor: HerikaServer
`748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`, `ui/npc_upload.php`.

The storage prerequisite adds the authored storage/API contract. Its registration
integration now applies enabled templates only to newly created NPCs. Bundled
catalog reads and the core browser editor are implemented. Transfer and bulk
controls have codec/API checks; their browser acceptance remains pending. This is
not completed biography or web-port parity.

## Owner and identity

`NpcBiographyTemplate` validates complete documents; its configured DAO uses
Database's shared EntityManager. A new mapped entity and idempotent migration
create `core_npc_biography_template`. The bundled catalog, reviewed identity map,
old CLI importer, import ledger, save/load, Custom table, workers, prompts and
providers remain unchanged. New-NPC creation is extended as described below.

Names are immutable display labels, reserved case-insensitively even after
soft deletion. They never identify an actor. A target is either:

- `{"kind":"actor","plugin":"skyrim.esm","formid":"0001A694","base_plugin":"skyrim.esm","base_formid":"000A2C8E"}`
- `{"kind":"base","plugin":"skyrim.esm","formid":"000A2C8E"}`

Plugins normalize to lowercase stable filenames; FormIDs normalize to eight
uppercase local digits with load-order bytes zero. No runtime FormID or player
reference target is accepted. A null target allows disabled, unmapped imports.
Only one enabled, nondeleted template may reserve an actor or base target.
Actor targets retain an explicit base witness for later application checks.

`fields` retains donor text fields (including seed relationships, race, gender,
refid and voice filter metadata) without interpreting them as game identity.
Goals use the existing validated structured goal list. Custom is not an allowed
template field. Storage does not promise that every retained donor field has a
supported registration destination; that field mapping is a separate prerequisite.

## API and recovery

All routes below `/api/v1/edit/biography-template` answer with `no-store` and
retain the existing local API access boundary.

- `GET ?limit=50&offset=0&q=text&prefix=A&deleted=false`: bounded literal name search;
  limit 1–200. `deleted=true` lists recovery records instead of active ones.
- `POST`: complete `{name,target,fields,enabled}` document, returns `{item}`.
- `GET /{id}`: saved document plus `id`, `revision`, `deleted`.
- `PUT /{id}`: `{expected_revision,document}` replaces content atomically.
  Rename is refused; soft-deleted records must be restored before editing.
- `DELETE /{id}`: `{expected_revision}` soft-deletes without discarding content.
- `POST /{id}/restore`: `{expected_revision}` restores the same ID and document.
- `POST /import/preview`: `{items:[document,...]}` returns normalized documents,
  a content digest and `operation:create_only`; it makes no write/reservation.
- `POST /import`: those `items` plus `preview_digest`; one atomic create-only
  transaction. A duplicate name or enabled target rolls back every row.

Biography writes use a 4 MiB request cap; imports accept 1–2,000 rows. Each text
field is capped at 20,000 Unicode characters; names at 128. Unknown properties,
invalid identity, invalid goals, unsupported methods and stale revisions fail
explicitly. There is no upsert, permanent deletion, silent overwrite or rename.
Restore can conflict if another active template took the target; the deleted
record remains recoverable. Import preview is content validation, not a claim
that names or targets will remain free until commit.

Existing API authentication/rate-limiting policy is unchanged. This adds bounded
administrative writes, not a new external submission service or a rate limiter.
The API does not expose server paths; private database errors use a fixed log
marker and exception class. Source rollback refuses destructive table removal.

## Validation

- 48 real HTTP checks plus the nested-prefix route passed on the isolated
  PostgreSQL runtime: round trips, revision conflicts, immutable names,
  literal fields, normalization, target uniqueness, recoverable deletion,
  restore conflict, preview digest, atomic import rollback, caps and refusals.
- Same migration SQL passed fresh isolated-schema creation with all four
  indexes and repeated upgrade application. Existing NPC snapshot stayed equal.
- SQLite schema generated from the mapped entity passed target uniqueness,
  content round trip, CAS and soft-delete/restore checks.
- Existing edit/NPC suites passed: 71 tests, 538 assertions. Changed PHP files
  passed lint; no new tests or dependency changes were added to source.
- Focused artifacts are under `D:/build/chevo-web-biography-store/` outside Git.
  Prior unrelated full-suite failures remain documented in response API evidence.
- No UI/browser acceptance for this backend-only slice. No provider/game calls,
  production deployment, merge or release.

## Registration integration

`NpcDAO` calls `NpcBiographyApplicationDAO` only after inserting a new actor link,
or while replacing a runtime FormID with a newly created NPC. All biography
writes and the durable application witness commit with NPC/link creation. An
application failure rolls all three back. There is no provider, queue or other
external side effect inside this transaction.

An enabled exact actor binding takes precedence over a base binding. Its base
witness must match exactly; missing/mismatched bases record refusal and block
broader fallback. When there is no enabled actor binding, a base template may
match the resolved base identity. Runtime actors match the resolved plugin
template identity already used by registration/profile rules. No name matching,
runtime-reference target, or retroactive application endpoint is added.

Candidate template rows are read under shared locks on PostgreSQL, freezing the
selected revision while it is applied. Only NULL NPC columns may be filled;
existing values and blank strings are kept. Stored null fields provide no value.
Authored empty strings and empty structured goals remain deliberate values.

| Template field | Registration destination |
| --- | --- |
| core, personality, appearance, occupation, speechstyle, voiceid, oghma_knowledge_tags | Same native NPC text column |
| npc_static_bio and skills | Native background, using existing Expertise formatting |
| goals | Existing structured goal list; no completion inferred |
| relationships | Legacy seed-text column only; not directed relationship records and not newly added to the prompt |
| tts_filter_preset | Native voicefilter only for a known server-owned preset ID; arbitrary filter text is never executed |
| race, gender, refid | Retained on the template; never replace game identity |
| Custom | Not an allowed template field; never read or written by application |

An unknown voice filter stays on the template and is reported as unsupported;
other supported fields can still apply. Blank/missing skills add no expertise.
An authored voice is set before registration's existing fill-missing game voice
step, so the authored value is kept. Other voice metadata behavior is unchanged.

The new `core_npc_biography_application` table stores character ID, template ID,
revision and a field/outcome report. It is outside save history, with a cascading
NPC foreign key and a retained-template foreign key. Repeat registration and
loading a save do not replay a template, refill a later clear, or advance this
witness to a newer template revision. The original CLI import ledger is unchanged.

`GET /api/v1/edit/npc/{id}/biography-application` reads this witness, or null for
an NPC with no authored-template application. Unknown NPCs return 404, invalid
IDs/options return 400 and writes return 405. All answers use `no-store` and the
existing local NPC configuration access boundary.

### Registration evidence

- 31 PostgreSQL checks through the real registrar and request parser with a fake
  notifier: exact identity and actor/base precedence, metadata preservation,
  expertise/goals/voice mapping, base mismatch and missing base refusal,
  disabled/deleted exclusion, no name matching, runtime identity/replacement,
  repeat registration, Custom preservation, save/load and atomic rollback.
- Nine real HTTP application-report checks passed, including null/missing NPC,
  invalid options, write refusal, exact witness and nested installation prefix.
- Application migration passed fresh-schema and repeated-upgrade checks, including
  both foreign keys; existing isolated NPC snapshot was unchanged by migration.
- The existing reference-registration fixture includes the two new mapped tables.
  No new committed test file or integration harness was added.
- Full suite after registration integration: 880 tests, 3,767 assertions, two
  failures and one skip. The same known background Unicode-length and history
  newline failures remain; the suite is not green. A first run also saw a
  secret-substring log scan match the word DETAIL from the deliberate rollback
  probe. Preserving that probe log outside the runtime log directory removed
  the extra failure on rerun. Final focused probes cover no-field outcomes,
  unsupported filters, deliberate empty values and the report ID ceiling.
- Evidence is outside Git under `D:/build/chevo-web-biography-registration/`.
  No production deployment, provider call, real notification service or game test.

## Bundled catalog reads

`GET /api/v1/edit/biography-catalog` returns 1–200 rows per page (default 50),
with `limit`, `offset`, literal substring `q` and optional single-letter `prefix`.
The same alphabet filter is applied in SQL to authored-template lists. List rows
contain the catalog label, at most 400 Unicode characters of preview and a
reviewed identity binding; they do not expose all biography text on every page.
`GET /biography-catalog?name=lydia` reads an exact full row. Combining `name` with
other query options is refused. Names containing punctuation travel in the query,
not as actor IDs or path fragments. Writes and unknown paths are refused.

`NpcBiographyCatalog` uses the existing trusted loader and shared database
connection to create only `pg_temp` tables. It verifies the existing 1,293-row
catalog digest and the reviewed identity map before answering. No persistent
catalog copy, schema change, imported NPC, file mutation or name-based live-actor
lookup is added. The source SQL, identity map and original import rules stay
unchanged. The loader also loads its bundled translation table; this read API
returns the base catalog, not translated biography variants.

Each result identifies itself as bundled and read-only. A reviewed row carries
the exact actor/base binding from the fixed map; an unmatched row returns null
and `unmatched_in_reviewed_map`. The UI must review a copied binding explicitly
before enabling authored registration rules. Reading the catalog applies nothing.

The existing loader requires UTF-8 server and client encoding; its guard was
preserved. Each explicit catalog request reads the existing roughly 6 MiB source
and loads/verifies its temporary tables, with no permanent cache or background
polling. Isolated requests measured approximately 112–145 ms; a 200-row page was
about 61 KiB. These are local probe observations, not production-scale guarantees.

### Catalog validation and isolated harness correction

- 34 HTTP checks passed: all 1,293 distinct rows across seven pages, deterministic
  bytewise label order, preview bounds, complete exact detail, reviewed and
  unmatched bindings, literal wildcard search, alphabet filtering, invalid
  options, write refusal, missing rows, authored prefix filtering and nested URL.
- Existing edit/NPC suites passed: 71 tests, 538 assertions. SQLite authored-store
  mapping/recovery probes and PHP lint passed. No committed test files added.
- Full suite on the UTF-8 clone: 880 tests, 3,768 assertions, one failure and one
  skip. The background-length test now passes, identifying the earlier failure
  as a harness encoding artifact. The existing compact-history CRLF/LF
  expectation still fails; no green-suite claim or unrelated product fix.
- The isolated test database had SQL_ASCII encoding, which the catalog correctly
  refused. It was preserved and cloned into a separate UTF-8 database on the same
  isolated test cluster. Row counts and data digests matched across all 52 public
  tables before switching only the isolated runtime configuration to the clone.
  Neither database nor this local configuration is part of the source change.
- Evidence, the preserved fixture dump and clone verification remain outside
  Git under `D:/build/chevo-web-biography-catalog/`. No production database,
  service configuration or deployment was changed.

The catalog prerequisite adds no permission to overwrite bundled data or existing
NPCs. The dedicated UI below uses it for read-only browsing and authored drafts.

## Dedicated biography browser and editor

`/ui/configuration?tab=npcbio` now opens a dedicated page in the shared shell.
Bundled, authored and deleted stores have separate lists, URL search/alphabet
filters and 50-row pages. Full bundled text is read-only; Create authored copy
opens a disabled draft with its reviewed binding, never a write on navigation.
Unmatched catalog rows stay unbound. The authored form supports blank creation,
immutable names, explicit actor/base bindings, native text fields, known voice
filters from the existing NPC schema and structured goal text/status controls.
Copied goals are visible drafts for explicit review before saving.

Enabled state requires a binding. Text in template identity-metadata fields
does not substitute for that binding. Saved state is read afresh by template ID;
revision guards prevent lost updates. No-change saves make no write. Creates
lock their completed form against duplicate submission. Pending and unknown
writes cannot be retried automatically; unknown outcomes lock the form and
keep an explanation, including when a deletion dialog closes. Dirty, pending
and unknown state use the browser leave-page guard. Network/unknown-response
failure handling was inspected, not fault-injected in browser acceptance.

Delete first names the saved template and explains recoverability. It is blocked
while a draft is dirty. Successful deletion disables the old editor and opens
the deleted record, whose readable fields can be restored under the same ID
and saved enabled state. Cancel/Escape return focus; a completed deletion can
leave without an unsaved-edit warning. There is no permanent deletion UI.

### Core UI acceptance

- Real nested-prefix browser navigation, 50-row catalog pagination and Lydia
  search/detail/copy worked. The bundled copy retained its reviewed actor/base
  identity and started disabled; no existing NPC was changed by these actions.
- Blank/base authoring saved a normalized plugin/local FormID and explicit
  enabled state; the isolated fixture was then disabled again. Goal creation,
  completed/abandoned status, known and unsupported saved voice filters worked.
- Repeated saves updated the loaded revision. Editing then reverting a field
  cleared the dirty state. A stale save preserved the browser draft and the
  competing saved background; the attempted leave kept the draft page open.
- No-change save reported no changes. Delete confirmation Cancel/Escape and
  focus return worked. Soft-delete/recovery kept the same ID, saved fields,
  goal IDs/status and disabled state. Final deletion-to-recovery navigation
  and readable restore confirmation passed.
- An unrelated field save preserved untouched CRLF text, a leading newline,
  goal text/IDs/status and an unsupported filter exactly, verified through HTTP.
  Literal script markup stayed text; no injected script node appeared.
- Desktop 1440x1000 and mobile 390x844 were visually inspected. The mobile
  document stayed 390px wide, with a one-column form. Browser console had no
  errors. JavaScript syntax, changed PHP lint and diff checks passed.
- Artifacts are under `D:/build/chevo-web-biography-ui/` outside source. Browser
  fixtures remain isolated and recoverable. No backend/schema change in this
  UI slice, production deployment, provider request or game acceptance.

CSV import/example/export, native complete transfer, bulk delete/recovery and
bundled translation views remain unfinished. The page says so. Oghma opens the
existing knowledge page; direct per-tag article resolution is not claimed.

## Complete native transfer API

`GET /api/v1/edit/biography-template/export` returns the native format
`chevo-npc-biography-templates-1`, with complete saved undeleted authored
documents, not a filtered UI page. The payload retains names, explicit bindings,
enabled state, every stored field, null versus empty, and goal IDs/text/status.
It excludes local template IDs/revisions and the deleted recovery store. It
does not export bundled rows, apply rules, mutate NPCs or call providers.

On PostgreSQL, a database-only REPEATABLE READ / READ ONLY transaction couples
the bounded row count, byte-size preflight and full-document read. Row count
stops at 2,001 before inspecting document sizes. Oversized sets fail explicitly;
no partial file is returned. The native budget reserves room for its envelope
and row separators. SQLite uses its read snapshot and the same row/byte checks.

The authored import limit is now 2,000 documents and 4 MiB. Preview and commit
normalize and verify the same digest, and the whole batch still rolls back on
conflict. The route caps the raw body read as well as its final size. Other edit
routes keep their existing 1 MiB limit. The direct system import also caps its
normalized payload, so it cannot bypass the transport budget.

An editor correction converts an empty decoded field array into an object
before adding fields. Otherwise, adding text to an initially blank template
could serialize back as an empty list and silently lose the added field.

### Native transfer evidence

- Fourteen isolated PostgreSQL checks passed: exact null/empty/CRLF/goal/filter
  round trip, no local row IDs, preview without writes, exclusion/reinclusion of
  deleted/restored templates, complete 2,000-row boundary, row/byte refusals,
  atomic conflict rollback and no leaked read-only transaction on later writes.
- Twelve HTTP checks plus nested export passed, including a preview larger than
  1 MiB, 2,001-row refusal, raw 4 MiB refusal, unchanged generic 1 MiB limit,
  content-digest conflict, complete native export and unsupported methods/options.
- SQLite native export and existing store/recovery probes passed. Existing
  edit/NPC suites passed: 71 tests, 538 assertions. PHP lint and JavaScript syntax
  passed. A focused execution of the actual empty-field conversion preserved a
  newly added text property when serializing the former empty array.
- The isolated PHP/PostgreSQL processes had stopped. Process/port checks proved
  that state before restarting only the saved test cluster/server, with existing
  databases and configuration preserved; nothing was reinitialized.
- Browser control became unavailable during this slice. The new empty-field
  correction has focused execution evidence but no new browser acceptance.
  Native download/import buttons and donor CSV workflow are still pending;
  API/export checks are not a claim that those controls exist.
- Artifacts are outside Git under `D:/build/chevo-web-biography-transfers/`.
  No schema/dependency change, production deployment, game/provider call or merge.

## Biography transfer controls

Authored biography lists now offer complete saved native JSON export, donor CSV
export, example CSV download, and previewed create-only import. Native files
preserve actor/base bindings, exact text, null/empty fields and structured goals;
imports default to disabled rules unless the user explicitly keeps enabled state.
CSV uses the donor's 15 exported columns, accepts its three delimiters and legacy
encodings, and accepts an optional voice-filter column. CSV imports are always
unbound and disabled. The preview explains lost bindings, enabled state, filters,
goal IDs/status, multiline goal boundaries and null/empty distinctions. Names may
be edited before server validation; apply uses the exact reviewed server digest.

Verification for this change: 13 pure codec/live API checks, the existing connector
CSV regression probe, a real donor PHP CSV fixture, six HTTP asset routes under
root/nested prefixes, JavaScript syntax and PHP lint. These checks cover exact
native export round-trip, CSV quoting/encodings, refusal boundaries and server
preview. They do not prove browser interaction, focus, layout, file download or
unknown-outcome behavior. Browser control was unavailable for this slice; browser
acceptance remains pending. No production deployment or native-game test.

## Bulk deletion and recovery

The donor's `truncate_npc` handler permanently truncates `bio_templates_custom`
(its confirmation text calls the table `npc_templates_custom`).
This port retains the approved recovery contract: Delete all authored templates
moves the complete undeleted set to Deleted; Restore all deleted templates
recovers the entire deleted set, including older deletions. A confirmation
checkbox follows the 50-row paged review. Each row links to its saved record in
a new tab. Saved enabled states are shown and preserved; recovery can reactivate
registration rules. No existing NPC is rewritten.

POST `bulk/preview` receives only `operation` (`delete` or `restore`). Its digest
covers the operation and ordered full set of IDs, revisions, names and enabled
states. POST `bulk` receives the operation and reviewed digest. Apply holds a
PostgreSQL table lock against authoring writes while rereading the complete set
and toggling deletion/revisions. SQLite reserves its writer before reading.
A stale set, empty apply, revision exhaustion or enabled target conflict changes
nothing. No fields, bindings, IDs or enabled values are rewritten. Previews use
one read snapshot, cap the count before metadata reads, and refuse over 2,000
rows. The operation does not load biography text or introduce schema changes.

Validation: 28 isolated PostgreSQL checks cover stale additions/edits, replay,
operation mismatch, exact fields and same-ID recovery, inter/intra-batch target
conflicts, revision exhaustion, the 2,000-row boundary and 2,001 refusal. A real
bulk operation was
paused inside its update: concurrent INSERT/UPDATE/DELETE statements all timed
out on its table lock, then the operation completed after release. SQLite bulk
preview/delete/restore passed. Twenty-one HTTP checks cover preview/refusals,
methods, malformed bodies, filters, no-store and nested paths; the shared fixture
export was unchanged. Existing transfer codec and HTTP asset checks passed.
The focused edit/NPC suite
passed all 71 tests and 538 assertions.

Browser interaction, focus, narrow layout, confirmations and uncertain-result
handling remain unverified because browser control is unavailable. Claude remains
quota-limited; implementation used the user-authorized Codex fallback. No bulk
action was applied to the shared browser fixture, production or any game runtime.

## Oghma tag-access preview prerequisite

The donor biography Oghma modal posts the biography's tags to
`ui/oghma_knowledge.php`, applies access rules, and allows text/category filtering.
It also adds the display name as a knowledge tag. CHIM 4's runtime explicitly uses
stored knowledge tags only. The new read-only POST `/oghma-access-preview` uses
those existing `OghmaRules` unchanged; display names and actor identities never
grant knowledge. It includes authored additions and custom-only topics.

The request accepts optional `knowledge_tags` (null or up to 20,000 UTF-8
characters), literal `q`, exact `category` (each up to 128 characters), integer
`limit` (1–50, default 25) and `offset` (0–1,000,000). Unknown properties,
malformed values, query/path parameters and non-POST methods are refused.
Responses use `no-store`, include effective tags, exact total, full selected
content, access/source/category/catalog version, and `retrieval_applied:false`.
This previews tag access only; actual prompt settings, topic/location ranking
and prompt bounds remain separate. It does not establish that an NPC knows or
will use every returned article in its next prompt.

Combined topic reads use 100-topic keyset chunks within one read snapshot.
Only one chunk and the requested output page are retained. Exact totals require
scanning the catalog on this explicit administrative request; the new method is
not called by gameplay retrieval or workers. The UI action remains pending.

Validation: 30 isolated PostgreSQL checks cover basic/advanced fallback,
explicit denial, knowall, runtime tag normalization, authored composition,
custom-only topics, literal text/search, category filters, pagination, malformed
input, chunk boundaries and concurrent-write snapshot consistency. SQLite
combined preview passed. Fifty-two HTTP checks paged all 1,562 bundled topics,
verified filters/method/route refusals and nested paths. Five isolated local
50-result requests took 39–45 ms; this is not a production benchmark. Existing
edit/NPC tests passed (71 tests, 538 assertions). No production deployment,
provider calls, worker changes, browser acceptance or native-game proof.

The isolated HTTP fixture previously had zero Oghma articles. The existing
bundled importer inserted its unchanged 1,562 reference rows there, with zero
updates or custom rows. This does not represent a production catalog import.

## Corrected translation audit

The donor `npc_upload.php` has no language/translation selector or translation
query. Its `combined_bio_templates` view (defined in `debug/db_updates.php`,
lines 3961–3998 at the pinned donor) combines custom/base biographies only;
`npc_templates_trl` is not part of it. The retained 1,158 translated reference
rows do not create an original biography-page action to port. A translation
browser would be additional functionality; the earlier translation UI gap was
overstated. Existing target translation reference data remains untouched.

## Biography Oghma preview UI

Preview Oghma knowledge is available on bundled/authored/deleted lists, bundled
and recovery details, and new/saved authored editors. Bundled list actions read
the exact bundled row only when opened. Editor previews freeze current draft
tags at opening, preserve all dirty values, and send only a read request. No
biography save, provider or gameplay request is triggered. Template names do
not add tags. The modal distinguishes tag access from actual dialogue settings,
conversation selection and prompt bounds.

Search examines accessible topic/text; category options come from the same
snapshot's complete category list. Results page in groups of 25 and show access,
source, category and catalog version. Accessible text is inserted literally on
expansion. Supplied/authored topic links open separately; Unicode topic links
now pass the viewer's validation, matching the server's canonical topic grammar.
Close/Escape aborts reads, retires late responses and restores the opener. Read
errors keep draft/write state. The modal does not turn a read failure into an
uncertain write or perform automatic retries.

Verification used an external DOM simulator, not a browser: seven state checks
covered dirty preservation, literal/lazy text, filters/pages, cancellation,
late responses, error state and binding presence. Five full-source simulations
using live read APIs covered bundled/authored lists, bundled detail and new/saved
editors. The recovery binding was source-inspected. A real Unicode authored
fixture was added only to the isolated database; HTTP plus a renderer VM proved
its preview and linked viewer route. Category options remain available after
filtering to zero results. Existing 30 PostgreSQL access probes, 52 HTTP checks
and six biography asset routes passed. JavaScript syntax and PHP lint passed.
The focused edit/NPC suite passed all 71 tests and 538 assertions.
No new test/dependency files were added to the product repository.

Browser layout, focus behavior, Escape/file-dialog interaction, keyboard and
responsive acceptance remain pending because browser control is unavailable.
Claude remains quota-limited; used the user-authorized Codex fallback. No merge,
production deployment, provider calls or native-game verification.

## Dialog lifecycle and keyboard focus correction

Browser checks on merged source 35c7ccf showed two failures: Enter on
Validate preview disabled the focused button and left focus on BODY after
validation, and a modified click on the import success link closed the dialog
without detaching it, so the stale `active` dialog silently blocked later
transfer actions such as Export all authored JSON.

Transfer, delete and Oghma preview dialogs now share one close path per dialog.
Success links (plain or modified click) use the guarded close, which detaches
the dialog, clears the active-dialog guard and returns focus to the opener. A
browser-forced `close` event detaches an idle dialog but reopens one whose
mutation is in flight, so in-flight, unknown-outcome and dirty guards are
unchanged.

Focus moves only when the completed step disabled or removed the focused
control (document.activeElement is BODY, disconnected or disabled); if the
user moved focus elsewhere, it stays there. Targets: import validation goes to
Import reviewed templates (Validate preview after a refusal), import/bulk apply
goes to the success link, then Edit/Refresh, then Close; Edit preview goes to
Validate preview; preview paging goes to the other page button at either end;
bulk review/refresh goes to the confirmation checkbox; JSON/CSV download goes
to Close; failed export goes back to its toolbar button; editor save goes back
to Save, or the saved-template link once a new template is created; removing a
goal goes to the next or previous Remove goal button, or Add goal; Oghma
search and paging go back to the control that started the load, then the other
page button or the search field; deleted-template restore goes to the restored
link; and template delete goes to the recovery link.

The behavior change touches only the two biography assets. JavaScript syntax checks passed.

### Merged-source browser acceptance, 2026-11-14

A fresh UTF-8 disposable database and a separate PHP test server served exact
merged baseline `35c7ccf15b585feaf5da28999924544fcfa5c607`, then these two
reviewed assets. Browser control used the supported in-app browser. The earlier
55983 connection refusal was a stopped server, not an origin-policy denial.
No native-browser policy workaround was used.

Actual browser checks passed:

- Bundled Lydia search/detail, disabled authored copy with reviewed identity,
  Unicode/newline/literal markup, completed goals, repeated saved revisions,
  blank creation and normalized enabled base binding (then disabled again).
- JSON and CSV download, actual file chooser, editable names, server preview
  and successful create-only import. Native fields, target and goal IDs/status
  matched the downloaded source exactly. CSV explicitly warned about losses.
- A 58-record native preview paged 50/8, retained keyboard focus at its last
  page, moved validation focus to Import and Edit focus back to Validate, and
  canceled with Escape to the opener. No import was applied for that preview.
- A 59-record bulk delete/recovery completed through both review pages, with
  confirmation, success focus and plain/modified success-link navigation.
  Individual deletion/recovery retained text and completed goals.
- Ctrl-click import and bulk success links detached their dialogs; subsequent
  export/recovery actions worked. Delete success also detached its dialog.
- Oghma used the unchanged 1,562-row bundled catalog in this test database:
  1,476 topics accessible to the saved tags, search/category filtering, lazy
  text, linked supplied article, keyboard paging and Escape to its opener.
  Opening/closing preview preserved an unsaved editor draft.
- Save, new-template creation, goal removal and individual restore returned
  focus to usable nearby controls. Browser console checks reported no warnings
  or errors. Desktop 1440x1000 and narrow 390x844 were visually inspected;
  narrow document width was 390px, the form had one column, and the knowledge
  dialog client/scroll width was 331px. No document horizontal overflow.

All records were created only for this acceptance run. Existing databases,
NPCs, Custom text, providers, workers and production runtime were untouched.
Generated files selected directly from the host filesystem were unreadable in
this browser session; browser-downloaded JSON/CSV files worked through the
same file chooser. Source syntax and diff checks passed. No product test files
or dependencies were added. Screenshots were inspected in the browser tool;
local snapshot metadata and roundtrip evidence are outside source under
`D:/build/chevo-biography-browser-merged/`.

The forced browser-close/reopen path while a mutation remains pending and
screen-reader announcements were source-reviewed, not fault-injected. Network
unknown-outcome guards were retained but not newly fault-injected. No rig,
configured provider, gameplay or production-deployment acceptance is claimed.
