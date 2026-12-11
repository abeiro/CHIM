# Settings transfer view lifetime

Global and Profile adapters now pass their existing view-generation witness to
the transfer module. Stale asynchronous Export/Clone reads cannot download or
open an import/clone dialog after the connected container switches views.

An open transfer dialog observes removal or view replacement, retires itself,
disconnects its observer and removes its unload listener. Submitting a retired
dialog is refused; late creation success/error responses cannot update it or
publish a success link. Ordinary close uses the same cleanup. An already-sent
creation is not canceled or rolled back; it may finish on the server and must
be inspected there. No request idempotency or backend ownership contract changes.

Six full-module simulated DOM/API groups passed for container removal/content
replacement, late creation success/error, and stale Export/Clone reads into a
still-connected reused container. The preceding 48 transfer checks also passed,
plus both changed scripts' syntax and diff checks. External
`chevo-web-transfer-view-lifetime/results.json` retains focused evidence.
Caller generation wiring was source-inspected for Global and Profile adapters.
No real browser/native writes/provider ran; independent review, browser
acceptance and target integration remain open. Authorized Codex fallback used
while the UI worker remained unavailable. No merge or deployment.

Three later composition groups exercised the actual Settings, Transfer and
Rules modules together. Disposing Profiles during delayed Clone/Export reads,
and Globals during delayed Export, retained the replacement container content
with no dialog, download or write. This exercises both real caller-generation
callbacks rather than supplying a synthetic lifetime callback to Transfer.
Evidence: `chevo-web-transfer-adapter-lifetime/results.json`. Still simulated
DOM/API, not browser acceptance or a server-write cancellation test.
