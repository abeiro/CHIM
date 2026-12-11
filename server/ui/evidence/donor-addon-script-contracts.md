# Remaining standalone addon script contracts

This closes source/contract classification of the five addon scripts left open
by the file-level index. It does not deliver a native diary store, browser
extension, provider bridge, installation workflow or browser/audio acceptance.
Donor source is pinned to HerikaServer
`748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`; five script hashes match the index.
Ten related template, page, manifest, handler, startup and server sources were
also inspected as pinned Git blobs.

## Older diary viewer versus the active diary book

| Source/workflow | Observed contract | Native boundary |
| --- | --- | --- |
| `addons/diary/script.js` | Page clicks toggle paired page classes and move a shared page counter by two. Last page schedules further turns at 100 ms until the book boundary. | Presentation only; it does not supply entries, author identity, history or persistence. |
| Older `addons/diary/index.php` and template | Reads the configured character's name-matched diary rows, orders by game time, chunks content into roughly 890-character word-preserving pages and injects them into the book template. | Native memories/book reads are not authored diary entries. Stable author/playthrough identity and a diary read contract are still required. |
| `addons/diary/script-tts.js` | Sends the supplied string to browser speech with a fixed language and end/error callbacks. The older page passes markup through its read button. | Browser speech is separate from profile-selected native speech, entry-bound audio generation/cache and heard-audio proof. No native voice/provider parity is established. |
| Active `ui/diary_book.php` | Linked by the NPC editor and active Diaries page; aggregates name-substring-matched entries into printable HTML and offers Print / Save as PDF. It does not use the older page-turn/speech scripts. | This is another diary presentation action, not the native Books catalog or a fixture for the old addon. Exact author/scope reads must precede a native print view. |

The pinned older template places fixture content inside the book used by its
selectors in the simulated DOM. Page-turn and speech behavior was exercised
with synthetic elements/timers/utterances only. No donor diary data, native
entry generation, printer, browser speech or audio device was used.

## External-chat browser bridge

The websocket addon is an additional provider bridge, not the native game/
notification websocket. Its components have distinct responsibilities:

| Component | Observed behavior | Port boundary |
| --- | --- | --- |
| `browser_extension/popup.js` and manifest | Saves a socket URL and selected external chat tab, lists matching tabs, and displays a stored connection flag. | Installation/host/tab permissions and browser profile state are separate from server connector configuration. A connected socket is not a successful model request. |
| `browser_extension/background.js` | Connects the saved socket, relays input to the chosen tab, sends returned text/ID to the legacy server, pings at 30 seconds and schedules a one-minute keep-alive alarm. | Needs an approved adapter lifecycle, request ownership, cancellation/timeout and connection-generation contract. No real socket or extension was started. |
| `browser_extension/content_script.js` | Inserts text into a selected page input, dispatches input/Enter, watches assistant-text DOM changes and polls as fallback; two one-second delays are used to guess stable output. | DOM quietness is not a verified provider-completion or structured-response contract. No live page was controlled or scraped by this audit. |
| Addon config page | Manual Send emits an input packet; its response pane waits for a separate reply type. Create/Reset and Check Tables call a PHP handler. | These actions are not covered by native LLM readiness or the native read-only message queue. |
| `websocket_conf.php` | Its GET reset branch drops/recreates two fixed legacy queue tables with cascading removal. Check Tables reads their full rows. The download path builds, transfers and removes a ZIP. | Reset is a destructive storage operation; inspection is an unscoped legacy queue read; package generation is a filesystem write. None is copied into the native port. |
| Packaged Enable/Disable scripts | Modify a shared legacy WSL startup file to add/remove a legacy server process command. | Runtime/startup ownership and installation/recovery must be settled separately. Neither script was executed. |
| `connector/websocket.php` | Handles ping, relays manual input, polls its legacy input queue and accepts nonzero-ID responses into its output queue. | This is not the native LLM driver's open/process/close/request interface, nor proof of native request/attempt or delivery correlation. |

The script probes reproduce concrete donor defects/limitations:

- Saving a different socket URL while the old socket reference exists does not
  establish a new connection to that URL.
- A delayed close callback from a prior socket can clear a newer open
  connection's stored state because callbacks have no generation guard.
- Existing assistant text can be emitted before an input request, with no ID.
- An earlier response finalized after a new input can receive the newer input's
  mutable ID. Text-only deduplication also suppresses identical replies across
  distinct IDs.
- A blank popup target attempts to save a non-number. The status indicator
  reflects stored connection state rather than a completed request.
- In the extracted server method, manual input relays no correlation ID; the
  response branch rejects an absent/zero ID. A valid fixture response writes
  its queue but emits no response to the config page in that method probe.

These are bounded mock/source observations, not an exploit test, a reliability
pass or evidence that every queue-driven request fails. The valid-ID response
branch was also observed. No matching native adapter has been verified; a
generic HTTP driver or game websocket is not sufficient evidence of compatibility.
A separate compatibility-plan versus explicit unsupported-addon choice is
pending. No installation, startup, SQL reset or provider operation is authorized
or performed by the presence of this document.

## Evidence and scope

Controller artifacts: `artifacts/chevo-web-addon-script-contracts/` outside Git.

- Five exact script byte hashes and ten related source fingerprints verified
  against pinned Git objects.
- 17 VM groups execute the pinned scripts with synthetic DOM, timers, extension
  interfaces, speech and sockets. They include normal flows and the reproduced
  correlation, lifecycle, selection and deduplication defects above.
- Four branches of the exact extracted legacy server method run with fake
  connections/logger/database functions: ping, manual input, missing-ID response
  refusal and valid-ID response storage behavior.
- Two exact config-handler flag branches replay under PHP without its database
  extension, with namespaced synthetic database functions. Reset issues two
  drops/two creates; Check issues two full-table selects. No real connection,
  table, ZIP or startup file is touched. The package/startup paths were inspected,
  not executed.

The standalone-script index now records nine contract audits, including the
previous four top-level scripts. This does not close every scalar field,
dynamic control, handler or conditional reachability gate in the full donor UI.
The user-authorized fallback was used while the UI worker was quota-limited.
No real browser/extension, provider, database, audio, worker, game/rig test,
production deployment or merge is claimed. Browser policy was not bypassed;
mocked scripts do not establish installation, native interoperability or visual/
keyboard acceptance.

Base: file-coverage draft #201, `ad629d5e56419d2a93f45e395af272b5331e2d93`.
Latest fetched native target remains `3a810f24c20d745774271be85e75f4a095bc5e44`;
target integration and independent review remain unverified. Product code and
runtime owners are unchanged.

## Additional addon templates and quest-status renderer

Four other-addon-support files have a separate pinned trace:

- `ui/addons/background/template.html` supplies a styled document opening;
  generation, storage and model behavior live outside this template.
- `ui/addons/diary/template.html` supplies book-name/page placeholders and binds
  the older page-turn and browser-speech scripts described above. It does not
  define an entry store, stable author identity or native audio lifecycle.
- `ui/addons/chatsim/template.html` defines request/parser functions. It sends
  a fixed legacy stream GET with base64 input and an unencoded profile parameter,
  advances two synthetic clocks before completion and appends transcript fields
  as markup. It has no pending-request guard. Error callbacks only log errors;
  the wait cursor remains. Its parser takes only the third pipe-delimited field
  and clears the current input on response. Native dialogue/session ownership,
  literal rendering and cancellation remain separate requirements.
- `ui/addons/aiscript/status.php` reads all running legacy quests without an
  ordering clause and selects the first result's definition. It builds stage
  nodes and parent/sequence edges, writes shared graph/image paths, invokes an
  image-generation utility and redirects. IDs/labels are interpolated into graph
  syntax without graph-string escaping; missing/malformed definitions and
  write/process outcomes have no explicit handling in this entry point.
  A native quest-status reader needs stable quest/playthrough selection and a
  bounded projection. It cannot inherit authority to write or execute utilities.

Four VM groups exercised only the pinned chat script with fake elements and
requests: fixed URL/profile interpolation and pre-completion clocks/error state;
non-Latin base64 failure after optimistic append; third-field markup/current-input
clearing; overlapping sends. No real HTML was parsed or executed by those fake
elements, and no request was sent. These are source-behavior probes, not browser
interoperability or exploit tests. They do not justify copying donor defects.

External `chevo-web-addon-template-contract` retains four pinned hashes and
`results.json`. No quest rows, real templates/data, graph files, subprocess,
model, browser, speech or audio device ran. Existing chat, diary, generation and
quest ownership decisions remain open; independent review and native/browser
acceptance remain unverified. Documentation only; no merge or deployment.
