# AI & Voice port evidence

This slice depends on draft #111 (`cf05f557546752cae753b4d1a4f1ae12b3c3007f`),
which depends on shell/NPC draft #109. It adds dedicated connector forms and
write-only shared-key management, not complete legacy parity.

## Validation

- Changed PHP files passed lint. Both new JavaScript clients passed syntax checks.
- Fifteen HTTP checks passed: five dedicated pages at root, `/chevo`, and
  `/review/nested`. The generic editor client was not loaded on these pages.
- TTS Studio's existing mount and API-root attributes rendered inside the
  shared shell at those same three prefixes. Its upload, replacement, audition
  and playback implementation was retained; only navigation selection changed
  in the client. Those operations were not browser-tested in this slice.
- Setup endpoints returned the runtime's supported driver identifiers for all
  four connector types, with only key labels, IDs and presence flags.
- On disposable real CHIM 4 records, all four connector types passed create,
  reload and label-only update checks. Unchanged metadata and shared-key IDs
  survived. Readiness continued to report `provider_tested: false`.
- A disposable key record passed create and label-only update without returning
  the key or clearing its configured presence.
- Exact key-binding function probes passed untouched-write suppression,
  key omission on rename, explicit replacement, clearing the secret draft after
  success, blocking unknown-outcome retries, and clean state after creating a
  new record. These used small form doubles, not a DOM or browser.
- List-renderer VM probes passed all four connector types, no automatic record
  selection, nested links, refusal of invalid direct IDs before a read, empty
  search and list failure. They performed no writes and were not browser tests.
- Shared-shell VM probes passed legacy record/composite-key hash preservation,
  nested-base preservation, malformed-entity refusal and keeping generic-editor
  hash ownership. Real browser Back and redirect behavior remain unverified.
- Existing Edit/LLM/TTS/STT suites passed with PHP 8.4.27 and PHPUnit 13.4.6:
  **314 tests, 1,891 assertions**. Tests used their existing fake transports.
  An earlier PHPUnit 12 run failed because required assertion methods were
  unavailable; that run is not a product regression or a pass.

The old local PHPUnit 13 proxy was missing its target executable. Its empty
output and zero exit were rejected as evidence. The successful run used an
isolated installation from the existing PHPUnit 13 lock file; no repository
dependency changed.

## Remaining acceptance

This section records the original AI & Voice slice. Later connector Clone/Delete,
CSV transfer and model-label fixes are implemented in #127–130; see
[connector actions](connector-actions.md), [CSV](connector-csv.md) and
[model labels](connector-model-label.md). Their focused evidence does not prove
provider tests, model lookup or every provider-specific form.

No branch browser screenshots or browser interaction tests were possible:
the available Windows browser does not support Computer Use URL-policy
enforcement. Donor captures were inspected only as references. Visual parity
at 1440/768/390, keyboard focus, Back/reload, unsaved-navigation prompts,
provider-control interaction and full browser writes remain unverified.

Legacy preset-key grouping/autosave, stored-key reveal, provider tests, connector
import/export/clone/delete, model lookups, endpoint shortcuts and full donor
provider-specific form coverage remain incomplete. Stored-key reveal will not
be recreated through a credential read-back API. No real provider request,
production-data write, deployment or merge occurred. No new delete or clear-key
operation was added. Backend changes only expose driver names already accepted
by the current wrappers; they do not change provider or gameplay behavior.
