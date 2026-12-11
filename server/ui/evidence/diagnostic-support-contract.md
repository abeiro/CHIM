# Diagnostic support scripts

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This groups the 15 diagnostic-support inventory files by inspected operations.
Exact paths/hashes remain in `donor-support-files.csv`; all 15 hashes were matched
against pinned Git blobs. This is bounded source classification, not execution
or complete branch/caller/dependency acceptance.

| Group | Files | Actual operation / native prerequisite |
| --- | ---: | --- |
| Key/LLM tests | 2 | A posted-key test issues a small inference request; a connector test loads saved driver configuration and runs its request lifecycle. Configuration readiness is not equivalent to either provider call. |
| Vision test | 1 | Loads a selected/configured vision driver and sends the diagnostic sample image. It is separate from observed gameplay vision or gallery generation. |
| Provider-specific speech tests | 5 | Attempt deletion of ordinary files in their computed legacy cache directory before invoking synthesis, then render audio or an error file. They are not harmless read-only availability checks or native temporary-audition cleanup. |
| Memory maintenance | 4 | Invoke compact/resync, sync or companion-repair utility commands, or directly delete the complete memory-summary table. These require storage/worker/recovery ownership; no browser maintenance shortcut is ported. |
| Memory inspection utility | 1 | Runs legacy count, random-ID get and text-query utility commands. Complete downstream command/provider behavior remains unverified; this is not the native scoped Memories reader. |
| Downloads | 2 | Streams a complete local web-server log, or creates/downloads a temporary client INI ZIP using server-observed address/port and a fixed legacy route. Neither is a bounded redacted native log projection or current client installation package. |

The INI route and utility paths are pinned donor behavior, not verified current
installation/release facts. No native configuration or release artifact is
changed. A full log download may contain request/private context; the source
reader has no redaction or byte-bound contract. Native diagnostic ownership must
define those boundaries before adding a download.

## Bounded checks

Two extracted PHP groups passed:

- A fake cache enumeration attempts deletion of both ordinary fixture files
  before synthesis and ignores false unlink returns. Source checks find that
  deletion loop in all five provider-specific speech files.
- INI text uses the server-observed address/port and hardcoded legacy route,
  rather than deriving native installation/session metadata.

No real directory enumeration, cache deletion, speech/vision/model request,
database connection, utility process, log read or archive creation ran. External
`chevo-web-diagnostic-support-contract` retains all 15 pinned hashes and
`pure-results.json`. No generated INI was installed.

Native voice preview, scoped Memories and recorded status remain separate
supported contracts. Existing provider diagnostics, log export, memory retention
and installation/recovery plans remain unresolved; storage changes must include
their actual consumers/workers. Other support buckets, full diagnostic semantics,
independent review and native/browser/game/heard-audio acceptance remain open.
Documentation only; no merge or deployment.

## Separate legacy AI/LLM Test page

The other-support file `ui/tests.php` is a distinct diagnostic entry point,
not the connector-plan API. On render it loads executable session configuration,
chooses the current legacy connector, opens a database connection, and enables
the command/function definitions. It submits a fixed attack request with the
configured personality/system prompt, streams the connector until `isDone()`,
closes it and invokes `processActions()`. Action/debug buffers are printed;
the final response text is escaped. Transitive action/provider behavior has not
been executed or proven safe by inspecting this page.

The page has no explicit initiation POST, request-level timeout, cancellation,
loop backoff or exception-finally cleanup around this lifecycle. Driver-level
timeouts may exist but do not establish a page-level completion guarantee.
Its elapsed-time labels are single-request timings, not sampled service health.

Two extracted-loop fake-connector groups passed: displayed chunks concatenate
normally (a separate unused accumulator repeats prefixes), and a never-done
fixture reaches the fixture's own call bound without connector close on its
injected exception. No unbounded probe ran. External
`chevo-web-legacy-llm-test` retains the pinned blob hash, extracted loop and
`pure-results.json`. No real configuration, database, provider or actions ran.

Native provider diagnostics still need explicit initiation, route/scope binding,
cost/concurrency limits, cancellation/cleanup and private-debug handling. The
existing diagnostic planning choice remains open; configuration readiness and
native voice audition do not implement this legacy action-enabled model test.
