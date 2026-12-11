# Server Plugins ownership and action map

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/server_plugins.php` and `ui/server_plugin_installer.php`.

The hub previously routed Server Plugins to the generic `plugin` entity,
which represents game load-order plugins. The destination now reads the
existing `/api/v1/extensions` owner instead. Explicit old `#entity/plugin`
bookmarks still address game-plugin records through the existing editor.

| Donor action | Current delivery / boundary |
| --- | --- |
| Installed plugin table: name, description, version, status | Current extension list from ExtensionManager; folder version differs visibly when available. No game-plugin records or legacy release numbers stand in for extensions. |
| Refresh Plugins | Fresh GET of installed state. No filesystem scan, installation, migration or registry rebuild. |
| Plugin Page | Fresh extension details and typed settings. Metadata is collapsed separately; settings values appear only in their editable controls. No arbitrary extension URLs are launched. |
| Refresh Status / package synchronization | Donor package status and release-channel checks have no verified CHIM 4 package repository mapping. Installed state is not a remote update check. |
| Update / switch channel | Requires compatible extension package identity, supported release channels and an installation/rollback contract. Existing upgrade API operates on files already installed; it is not a downloader. |
| Available plugins / install / repository link | Legacy `ext/` packages are not assumed compatible with CHIM 4 extensions. Need a curated compatible repository and package validation/installation contract. |
| Plugin settings and enable/disable | Existing owner APIs now drive typed dirty-only settings and state controls. Pending/unknown outcomes block retries; known refusals keep drafts. Existing last-write-wins settings semantics remain; no atomic concurrent-write guard is claimed. |
| Scan/upgrade | Still unported. Scan can install code and run migrations; do not disguise it as Refresh. |
| Delete Plugin | Donor recursively removes a folder. ExtensionManager uninstall has distinct retained/deleted data options and lifecycle callbacks; neither removes the folder. Recovery and precise semantics need an explicit administration policy before reproducing this action. |
| Download Skyrim Modfile / Mod Download | Requires compatible package metadata tying a server extension to its client mod. No guessed download URLs or stale legacy assets. |

## Evidence

- Supported browser against the isolated migrated runtime; no production writes.
- New navigation href ends at `configuration?tab=serverplugins`, without a
  game-plugin hash. Its dedicated page renders no generic editor.
- Empty installed-state message passed. Disposable extension rows then exercised
  disabled and missing states, real manifest description and settings names.
- Script markup in a fixture name rendered as literal text with no script node.
- Plugin Page read current Time Awareness details and omitted its saved setting
  values. Escape closed the dialog. This does not change the existing API's
  access boundary or promise general error-text redaction.
- At 390px the dialog was 348px wide at x=21; document width stayed 390px.
  Screenshot: `D:/build/chevo-web-server-extensions/browser/detail-390.jpg`.
- Browser error logs were empty. PHP lint, JavaScript syntax and diff checks
  passed. Root/nested page and asset HTTP checks passed.

List reads use the existing describeAll projection; one additional read opens a
detail. No provider, lifecycle callback, package installer, worker or game test
ran. Full donor parity remains open. Slow-response and failure browser states
remain unverified. The unpaginated installed-extension endpoint is unchanged;
no large-registry benchmark is claimed.

## Settings and enable/disable follow-up

Plugin Page now builds controls from manifest setting types: string/text,
integer/number, boolean, enum and numeric connector references. Only changed
values are sent. No undeclared settings or full metadata object is written.
The host continues to validate setting types and lifecycle dependencies.

Lifecycle actions are unavailable while a settings draft exists. All controls
lock while a write is pending. A refused write retains the draft; an unknown
or malformed outcome pauses editing/retries until saved state is checked. Close
and unload guard dirty, pending and unknown states. No scan, upgrade, uninstall,
package download or filesystem action was added.

Browser evidence on the disposable Time Awareness extension:

- Integer zero and enum `de` saved and survived close, refresh and reopen.
- A dirty form disabled lifecycle actions. Enable and Disable updated both the
  dialog and list. The extension was returned to disabled; test settings were
  returned to integer 987 and language `en`.
- Missing-extension Enable was disabled; no settings were invented for it.
- Narrow final dialog measured 348 by 590px with document width 390px. Metadata
  is collapsed so the form and actions fit. Screenshot:
  `D:/build/chevo-web-extension-controls/browser/settings-390.jpg`.
- Browser error logs were empty. Exact-handler VM probes separately passed
  successful, refused, unknown and malformed outcomes, pending duplicate
  suppression and unknown retry blocking. These were not browser fault tests.
- JavaScript syntax, PHP lint and diff checks passed. No new test files.

This uses the existing last-write-wins settings endpoint. Concurrent updates can
overwrite one another; no revision/conditional-write API was added. Browser
coverage exercised integer/enum controls only; other declared types, dependency
refusals, dirty-close choices and network failures remain unverified. Activation
was tested only in the isolated fixture, not in gameplay or production.
