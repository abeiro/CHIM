# Protocol configuration and package administration

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/api/chim_mcp_config.php`, its `stobe_mcp_config.php` compatibility
include, and `plugin_packages.php` with `lib/plugin_package_manager.php`.
No Stobe checkout or runtime was changed by inspecting the donor alias.

## Model Context Protocol configuration

GET returns stored protocol settings or key-label/compatible-connector choices.
POST maps six configuration fields to general-setting rows. Enabled and port
appear in the read response but are outside that write map. Blank system prompt
and connector selection delete stored keys to restore defaults. Temperature is
numerically coerced/clamped; tool-round count has a positive/default rule without
a small upper bound. The loop ignores false database write/delete returns and
has no transaction or expected-value witness.

These are protocol-service settings, not generic native LLM routing. Native
driver/key configuration and extension registration do not establish this service's
tool-loop ownership, authentication, lifecycle or persistence contract. The legacy
compatibility include is an alias, not a separate server implementation.

## Package lifecycle

The package API supports probe, start-upload, upload-chunk, status and packages.
The manager constructor ensures state directories even before a list/probe.
Chunks are size-bounded, ordered and locked; completion calls installArchive,
not merely archive storage. The manager stages/validates archives, activates
server extension files, preserves declared mutable paths, runs migrations and
records installed state. Its code includes rollback paths, but these were not
executed or certified here. Native ExtensionManager is not evidence that this
legacy package format/installer is compatible.

The pending user decision is to keep package administration blocked or plan a
separate native installation/recovery workflow. No upload control that silently
activates code is added by this audit. Deployment remains outside task authority.

## Bounded evidence

Four extracted/static PHP groups passed:

- The configuration write map ignores enabled/port; a nonnumeric temperature
  becomes zero and a large positive tool-round count is retained.
- Blank prompt/connector values delete their keys; false fake write/delete
  returns do not stop the extracted loop.
- A valid relative archive directory loses its trailing slash.
- Traversal, absolute, empty-segment, dot, backslash and null-containing archive
  paths are rejected by the static path normalizer.

The manager constructor, archive extraction, upload, activation, rollback and
migrations were never invoked. No real database operation, file/configuration
mutation, service or provider request ran. External
`chevo-web-extension-admin-contract` retains four pinned hashes and
`pure-results.json`. Path normalization alone is not full archive/install security
or recovery proof. Independent review and native/browser acceptance remain open.
Documentation only; no merge or deployment.
