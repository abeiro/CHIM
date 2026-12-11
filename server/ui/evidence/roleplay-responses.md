# Roleplay AI Responses: scoped read prerequisite

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/events-memories.php?tab=responselog` redirects to `ui/ai-response.php` in
the pinned donor. That dedicated page supplies UTC time, response, prompt
viewer/Copy, Oghma/HTTP/timing details, pagination, clean log and export. It has
no per-row Delete action. The native dedicated UI reads the scoped projection.

Existing dialogue requests keep playthrough identity inside JSON, which the
generic edit filter deliberately cannot search. Reading a global log page and
hiding foreign rows in the browser would not provide scoped reads. The new
read-only projection joins provider correlation IDs to saved dialogue request
IDs and filters the exact timeline in SQL before returning previews or allowing
a full log read. It does not change any writer, worker, provider or schema.

Current owner path: `DialogueResponses` system entity, configured
`DialogueResponseDAO`, shared EntityManager and additive edit routes. List
responses expose only scalar metadata and bounded 400-character previews.
Generation and dialogue-request states remain separate; neither claims delivery
or spoken acceptance. Full details use the existing recorded-log serializer.

## Evidence

- 23 real HTTP checks on the isolated migrated PostgreSQL runtime: 53 active
  attempts across pages of 50 and 3; stable time/ID order; exact large string ID;
  wrong-scope detail refusal; exclusion of inactive/unscoped/uncorrelated data;
  preview bounds; invalid paging/IDs; unknown timeline; GET-only methods;
  no-store; nested installation path.
- Retry fixture showed failed generation next to a completed dialogue request;
  zero and null durations remain distinct. No state is inferred from text.
- SQLite probe passed scope/list/detail guards, 400 Unicode-character previews,
  zero duration, separate states and invalid paging through the same classes.
- PHP lint and diff checks passed. Existing full suite: 880 tests, 3,767
  assertions, two failures and one skip. Both failures reproduce on unchanged
  parent `0425441066c0cc607c0a1dd3159c2121d74f8b68`: background Unicode length
  assertion and compact-history CRLF/LF expectation. The suite is not green.
- PHPUnit 13.4.7 tooling was restored under the isolated build folder; no repo
  dependency/lock file changed. Focused evidence is under
  `D:/build/chevo-web-response-api/`.
- Current unrelated drafts #108/#110 have no changed-path overlap with this
  slice. No production deployment, merge, provider call or gameplay acceptance.

## Limits and remaining actions

The prompt dialog shows recorded request messages and the exact request body as literal JSON. Donor Oghma
provenance and combined LLM/TTS timing require real recorded fields; do not
invent them from response text. Clean-log and full export need their
own explicit scope/recovery/size contracts.

Each page runs a timeline-existence read, count and bounded preview query.
Detail adds the existing full-log read after the scope check. Existing request
and correlation indexes are reused; filtering payload JSON may scan dialogue
requests. No large-history benchmark or new index is claimed. The local API's
access boundary is unchanged, and arbitrary prompt text is not newly sanitized.

## Dedicated UI browser acceptance

- Nested-prefix Roleplay AI Responses selects the active timeline or an explicit
  saved timeline; selection and page size persist in the URL. The list only
  calls the scoped projection. Full details recheck membership on the server.
- Browser verified 53 active attempts across 50+3 pages, then all 53 at limit100;
  inactive selection returned only its one attempt and reset the page offset.
- Log `9007199254740993` opened under the exact string ID. No numeric coercion.
- Prompt messages, full raw/parsed responses and HTTP metadata render as literal
  JSON text. Embedded markup stays text; no injected script node was created.
- Failed generation alongside completed dialogue, cancelled dialogue requests,
  and null versus zero duration were shown distinctly. These are not speech
  receipts. No queue was consumed and no provider request was sent.
- Close and Escape dismiss details; Escape returns focus to the invoking button.
  Detail reads are invalidated when closing. Browser console had no errors.
- Desktop 1440x1000 and mobile 390x844 were visually inspected. On mobile the
  document stayed 390px wide and the 1000px table scrolled inside its 333px pane.
- JavaScript syntax, PHP lint and diff checks passed. No runtime/backend change
  in this UI slice; the pre-existing full-suite failures above still apply.
- Screenshots remain outside source under
  `D:/build/chevo-web-roleplay-responses/`. No production deployment or game test.

Clean and full-export controls remain disabled with an explanation.
No Oghma retrieval provenance, combined LLM/TTS time, delivery or speech state
is inferred. This is partial donor parity, not completion of the Roleplay port.

## Prompt Copy and current donor reachability follow-up

The Prompt dialog now copies the exact displayed native JSON record through
the browser clipboard after the existing fresh, scope-checked detail read.
Copy performs no API request and excludes unsaved or reconstructed prompts.
Missing/denied clipboard access reveals a readonly labelled text area containing
the same text, focused and selected for manual copying. Pending copies suppress
duplicates; closed/disposed dialogs cannot receive late success/fallback UI or
steal focus. Close/Escape retain the existing opener-focus behavior. No prompt
content is stored locally, logged, sanitized into different text or sent to a
provider by this control.

The Prompt cell presents `View Prompt` and `View Response` side by side. Prompt
messages render as role-coloured blocks with literal line breaks and readable
message text; request settings and the exact HTTP body remain expandable, and
Copy Prompt still copies the recorded JSON. View Response puts the LLM text
first and keeps the raw response payload and error metadata expandable. All
recorded content is inserted as text, not interpreted as markup.

The previously disabled Delete response placeholder was removed because the
current dedicated donor page has no such row action. The older inline response
renderer/cleanup handler does not override the redirect's reachability. Current
Clean Log targets donor log, whereas the old sent-response cleanup targets
responselog; these must not be conflated with each other or the native queue.
Export and cleanup remain separate incomplete contracts; no new writer exists.

Controller artifacts: `artifacts/chevo-web-response-prompt-copy` in CHIM.
Ten full-module simulated DOM groups pass for literal exact prompt copying,
huge string log identity, no extra request, manual fallback/reuse, pending and
late replies, Prompt-only controls, stale detail/scope refusal and close/disposal.
The existing 24 Roleplay scope checks pass, including nine full-module native
HTTP mounts. Nine additional root/nested HTTP checks verify the response page
and exact served script/styles. JavaScript syntax and diff checks pass.

Dialog/focus/selection/clipboard are simulated. Actual clipboard permissions,
keyboard, browser widths and independent review remain unverified under the
recorded Windows URL-policy gate and authorized Claude quota fallback. No
repository test/dependency, provider, worker, production deployment or merge
changes. Earlier browser evidence remains scoped to its recorded slice head.
