# Legacy bulk-copy commands

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces two more files from the command-support inventory. With the dynamic
profile and maintenance traces, these account for 13 distinct command files,
not a complete audit of all 41.

## Copy connector to all

`ui/tmpl/navbar.php` submits a GET to
`ui/cmd/action_copy_connector_to_all.php`. The handler loads the session-selected
profile, derives the legacy active-profile key, calls `DMcopyModel()` from
`lib/model_dynmodel.php`, then redirects. The helper reads the current model and
overwrites existing CurrentModel marker JSON files. It does not create marker
files for missing profiles or copy four connector columns. File write outcomes
are ignored, and the helper returns null regardless of those outcomes.

Native Standard/Fast/Powerful/Experimental slots use saved connector IDs and
expected-value guards. They are not portable legacy current-model strings. The
user decision is pending: leave connector bulk copy blocked or plan a separate
reviewed, atomic operation for explicitly selected native connector columns.

## Copy current form value

`ui/tmpl/head.html` collects the current form control value and POSTs it to
`ui/cmd/action_copy_value_to_all_profiles.php`. The handler scans matching legacy
profile files plus the main configuration. It skips a non-default file with a
literal true LOCK_PROFILE assignment, but does not apply that check to the main
configuration. It appends a new scalar or nested assignment rather than replacing
the earlier text. Updated names are recorded before writing, without checking
the file-write result. This is not a transaction or a reviewed destination set.

The native saved-setting copy (`profile-setting-copy.md`) instead copies one
supported ConfigManager override from the saved source, previews all destination
witnesses and applies atomically. It deliberately does not read unsaved browser
controls, write arbitrary configuration paths, or treat source inheritance as an
explicit effective value. That delivered operation does not accept this generic
legacy handler or supply bulk connector/core-field copying.

## Evidence and limits

Five pinned source hashes and extracted-helper fixtures are retained under the
external `chevo-web-bulk-copy-contract` artifact directory. Four checks passed in
an isolated PHP process with a fake filesystem: only discovered model marker
files are targeted and failed writes leave the helper's null return unchanged;
PHP boolean true is serialized as false by the loose string comparison; string
true becomes a boolean assignment; numeric zero becomes a quoted string. These
are bounded helper/serializer observations, not browser-submitted type claims.

No donor bootstrap, real file write, profile assignment, provider or game action
ran. No native bulk mutation was added. Independent review and browser/native
acceptance remain open. Broader lock, identity, persistence and recovery contracts
must not be inferred from a matching Copy label.
