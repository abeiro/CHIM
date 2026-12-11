# Latest-target source composition

Verified on 2026-11-14. This is compatibility evidence from an external disposable
tree, not a merge, deployment or full-port acceptance. This PR changes documents
only and depends on draft #210 (`codex/web-home-recorded-server`).

## Exact sources

- Common baseline: `e0991a41f94555ba8e3674be394a2993329c23ca`.
- UI stack #210: `644373543cd958bc9ece5bd175e263706bf81faf`.
- Fetched target unstable: `3a810f24c20d745774271be85e75f4a095bc5e44`.
- UI changes since baseline: 201 paths. Target changes: 18 paths. Exact path
  overlap: zero. This does not establish absence of behavioral overlap.

The disposable tree contains all 893 tracked UI blobs, then the 18 target-path
changes, including the target deletion. Files were written from raw Git blobs;
all 201 UI-changed paths and all 18 target paths were checked against their exact
source bytes or deletion. An initial archive had Windows newline conversion and
was replaced before tests. No merge, rebase or cherry-pick was performed.

The target replaces history scoring with recency selection and changes Rechat
prompt construction. Source checks confirmed removal of context-type priority
and the private scoring method, and the appended `includePending = true` request
argument. Those shared interfaces warranted testing despite disjoint paths.

## Results

- Existing ContextManager, PromptManager and EntityEditor suites: 80 tests,
  801 assertions passed against the composed source.
- Existing ConfigManager and DialogueRechatTurns suites: 31 tests,
  117 assertions passed against the composed source.
- Recorded-server HTTP contract: 25 assertions passed, including empty reads,
  allowlisted saved data, UTC precision, rejected writes, and unchanged owned
  and shared server rows.
- Actual Home Twig, served JavaScript and real isolated GETs composed in a DOM
  emulator at `/`, `/chevo` and `/review/nested`: three groups passed. This is
  not browser, visual, keyboard or responsive acceptance.

Class roots were checked against the composed tree. Read-only installed
dependencies and existing test tooling were reused. Configuration was guarded
to the existing isolated UTF8 test database on PostgreSQL port 55982; HTTP used
an owned random test schema and port 55984. The owned server stopped and schema
was dropped after the probe. Shared HTTP port 55983 and production were preserved.

The first composed-HTTP attempt compared LF served source with the Windows
checkout's CRLF copy and failed. The corrected probe compared against the raw
composed source; the final complete HTTP and DOM runs passed. No product patch
or dependency change was needed.

Local evidence is under the `chevo-web-target-composition` artifact directory:
`source-results.json`, `interface-results.json`, `focused.xml`,
`config-rechat.xml`, `http-results.json` and `composed-results.json`.
Local configuration, generated source and probe code are not part of this PR.

## Remaining gates

The published UI stack still derives from the original baseline. These results
do not integrate target commits, establish merge safety for the entire stack,
or certify all UI workflows. Browser automation is unavailable under the current
policy; no bypass was used. Independent review remains unavailable while the
delegated review account is out of usage; Codex fallback was user-authorized.
No provider calls, live status checks, native-game tests, production deployment,
merge or release occurred. Broader port blockers remain in `../PORTING.md`.

## Refresh through profile-transfer guards

The same target was re-fetched and externally composed with UI stack #256 at
`1c798c5a4e1d40574eeeb61ac24d5ac94dcb0db9`. Since the same common baseline,
244 stack paths and 18 target paths remain disjoint. Every changed stack path
and target path was verified against raw Git bytes or deletion. An initial
archive newline mismatch was corrected by rewriting changed files from blobs;
only the final verified composition was tested. No branch/index merge occurred.

The refreshed source passed all five existing suites above together: 111 tests,
918 assertions. The recorded-server probe passed 25 HTTP assertions and three
actual Twig/client/isolated-GET simulated DOM groups at the same three mounts.
Database/class-root guards passed first; the owned HTTP server stopped and its
schema was dropped afterward. Shared server rows were unchanged.

External `chevo-web-current-composition` retains `composition.json`,
`focused.xml`, `http-results.json` and `composed-results.json`. This updates the
tested source witness, not the published stack's ancestry or a whole-port
acceptance claim. No new runtime code, real browser, provider or gameplay test
was involved. Independent review, browser acceptance and actual target branch
integration remain open; no deployment, merge or release occurred.
