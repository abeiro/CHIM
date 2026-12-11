# Pinned donor support-file coverage

[`donor-support-files.csv`](donor-support-files.csv) accounts for the 124
PHP/HTML files with no row in the original action-candidate scanner. Together
with the 76 candidate-bearing files and nine standalone scripts, the three
indexes now partition all 209 files in that filtered donor UI tree, without
overlap. This is file accounting, not completed handler/action/field coverage.
Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.

Each row retains the source path, pinned byte SHA-256, line count, a path bucket,
lexical source-reference count, up to eight reference witnesses and literal
references in existing workflow evidence. All reference witnesses are retained
in the controller artifact outside Git. No source body, configuration values,
credential, runtime record or generated download is copied into the index.

## Counts and interpretation

| Path bucket | Files |
| --- | ---: |
| UI command files | 41 |
| UI API files | 29 |
| Other UI support | 17 |
| Diagnostic support directories | 15 |
| Other addon support | 8 |
| Shared template directories | 5 |
| UI tools | 5 |
| Quest addon support | 4 |

Buckets follow directory location; they do not assign runtime ownership or
classify every operation inside a file. In this set, 73 files have a lexical
source witness and 51 have none under the same rule used by the original index.
No witness does not mean dead code: dynamic construction, external callers,
includes outside the filtered tree and historical direct entry remain possible.

At the original inventory snapshot, ten files had a literal reference in workflow Markdown; their
`evidence_state` is `evidence-reference-only`. The other 114 use
`no-evidence-reference`. Neither state says a handler passed review, its fields
are fully mapped, its actions work, or a feature is missing. An earlier audit
can cover a workflow without spelling every supporting filename. These states
locate the evidence join that still needs inspection.

Later bounded traces now join the remaining 34 files in the other-UI, other-addon,
shared-template and quest-addon buckets through
[`donor-remaining-support-evidence.csv`](donor-remaining-support-evidence.csv).
All 34 pinned hashes were re-read and matched; source identities are unique,
every referenced document exists and each contains a source-path/basename
witness. The four initial settings-loader/export observations retain the weaker
`workflow-source-reference` scope; the other rows use `bounded-source-contract`.
These scopes do not certify every operation, caller, field, dependency or test.
The original lexical states are retained as historical evidence, not current
missing-work totals. External `chevo-web-support-reconciliation` retains the
34-row result and hash/evidence checks.

Source witnesses use token-bounded full/root-relative paths or a unique or
same-directory basename. They can be comments, hidden or conditional code.
Evidence witnesses use a token-bounded full path or a basename unique in the
pinned UI tree. Generic inventory documents are excluded from that evidence
search to avoid treating an index's own filename listing as a workflow audit.
All listed evidence files exist, but their contents still need assessment at
the action/field level.

## Settings distinctions found while tracing support

- `ui/set_profile.php` stores the posted selector in the wizard's PHP session
  and redirects to the old wizard. It is not a persisted change to a gameplay
  default profile. Native saved-record selection and the pending runtime
  default-switch decision must remain distinct.
- `ui/set_option_conf.php` stores the wizard's view choice in a session and
  cookie. This does not establish a missing native runtime setting; native
  Configuration navigation already has its own URL-based grouping.
- `ui/conf_export.php` selects the main configuration, character map and
  matching profile PHP files, builds a temporary ZIP, transfers it and removes
  the temporary file. `ui/export_conf.php` instead recursively adds configuration
  directory files, excluding three named support/sample files. These are
  separate file-backup operations. Native reviewed settings JSON transfer does
  not implement either package or authorize exporting arbitrary server files.

Only pinned source was read for those observations. No session, cookie,
configuration file, ZIP, database or handler was loaded or changed. Full native
backup/export design remains with its existing storage/runtime ownership and
pending scope decisions; a matching Download label is insufficient evidence.

## Verification and remaining work

The later focused command traces now join all 41 `ui-command` inventory rows to
pinned-hash evidence, including the nine gallery files. See
`gallery-command-contract.md` and its external `command-reconciliation.json`.
This does not turn the original lexical evidence-reference state into action
acceptance. All branches/fields/callers and other support-file buckets still need
their own evidence; complete parity and independent/browser/native review remain
open.

Controller artifacts: `artifacts/chevo-web-donor-support-coverage/` outside Git.
The generator reads Git blobs, verifies every support hash against the earlier
124-file inventory and rechecks all 1159 original candidates against their exact
pinned source lines. It verifies the disjoint 76 + 9 + 124 partition, evidence
paths and the 209-file total. The original nine-script audit states are retained;
no historical manifest is regenerated with stale script classifications.

The scope rule still excludes `/lib/`, `/vendor/` and `/css/` within `ui`, and
does not account for non-PHP/HTML/JavaScript assets or handlers outside `ui`.
Those dependencies, scalar fields, dynamic controls, visibility conditions,
operation bodies and compatibility decisions still require traversal. Neither
209 files nor 1159 candidate lines is an accepted-action denominator.

The authorized fallback was used while the UI worker was quota-limited. This
change contains documentation/indexes only. No product code, repository tests,
dependencies, worker, production deployment, merge or game/rig test changes.
Independent review, real-browser acceptance and target integration remain open.

Base: draft #206, `f592514a31daaa108bb4156d07a0b7352a998afc`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.
