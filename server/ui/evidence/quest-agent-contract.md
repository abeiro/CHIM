# Quest-agent support boundaries

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Four quest-addon-support files have bounded source traces below. This does not
close every prompt, scalar, caller, validation branch or runtime dependency.

| Source | Inspected boundary |
| --- | --- |
| `ui/addons/snqe/cmd/agent0.php` | Preplanning selects initial versus continuation context from submitted NPC/history arrays and legacy world reads. It uses model requests and returns a proposed title, briefing and next-step text. Submitted arrays and name matches are not native stable quest/event provenance. |
| `ui/addons/snqe/cmd/agent1.php` | Director-gated planning combines a prompt file with submitted context, requests XML-like output and applies tag/semantic helpers with bounded model retries. Helpers use case-sensitive regular expressions rather than an XML schema parser; provider output is not thereby a safe executable artifact. Full retry/patch/validation behavior remains untested. |
| `ui/addons/snqe/cmd/agent2.php` | Background-task-gated coding builds a prompt from API documentation, submitted instructions and legacy world reads, then requests PHP. It optionally strips a fenced block, extracts/replaces a quest-ID assignment, calls quest creation with not-running status, and suppresses errors while writing a PHP reference copy. Neither the create return nor file-write return is checked before success is set in this handler. This is persistence of generated code, not a native static quest read or execution proof. |
| `ui/addons/snqe/tests/test1.php` | Executable scenario calls NPC/item creation/spawning, waits, combat and completion functions. Its filename does not make it an isolated read-only test. It was not included or executed. |

The coding handler's second model-based correction pass is commented out.
The inspected agent handlers read the request method but do not establish an
explicit method-refusal boundary by that assignment. No native request handler,
worker, generated-code execution, storage mapping or compatibility shim is added.

Existing AI Quest Manager ownership/planning remains unresolved. A native design
must cover authoring versus activation, stable quest/playthrough/actor identity,
accepted instruction representation, validation, model cost/cancellation,
artifact provenance, worker execution and recovery. Native registered NPCs,
action definitions or read-only quest labels do not supply that complete chain.

## Bounded evidence

Four PHP groups ran only two exact extracted tag helpers: multiple lowercase
blocks, empty/null versus trimmed content, uppercase nonmatching and undecoded
entity text. No full validator or retry loop was exercised. These observations
must not be reported as safe XML/code generation or native quest acceptance.

External `chevo-web-quest-agent-contract` retains four pinned hashes, extracted
helpers and `pure-results.json`. No bootstrap, world/event query, provider,
generated PHP, quest row/file, worker or game operation ran. Independent review,
full dependency traversal and native/browser acceptance remain open.
Documentation only; no merge or deployment.

## Native Active Quests boundary

The current `ContextEventType` explicitly excludes `quest`; its initial context
contract rejects unsupported event types. The earlier ledger wording about
quest observations inside context was unsupported and has been corrected.

`JournalObservation` is a separate private dialogue helper. Its origin requires
an explicit objective/quest question and a bound request/session/actor context;
its renderer checks supplied bindings, bounds objective count/text, and marks
partial replies. A complete empty response says no objectives are currently
displayed, not that a playthrough has no active quests. It supplies neither a
durable quest catalog nor a public administration/list API. No web route may
silently reuse the private RPC or turn an unavailable read into an empty list.

Four current-source pure checks passed: `quest` enum refusal, bound partial
rendering, complete-empty wording and mismatched-request refusal. External
`chevo-web-active-quest-boundary/results.json` retains results. No RPC, game,
storage, provider or browser ran. Active Quests still requires stable identities,
producer/snapshot semantics and supported read scope; existing quest subsystem
planning remains separate. Independent review and native/browser acceptance
remain open. No runtime change, merge or deployment.
