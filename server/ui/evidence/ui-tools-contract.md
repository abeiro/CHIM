# Legacy UI tools

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces all five `ui-tools` support-inventory files plus the config checker
dependency. It does not port their file/network operations into the native editor.

| Tool | Actual operation / native boundary |
| --- | --- |
| check_url.php | Reads a posted URL, applies a legacy regex and requests response headers with a 15-second stream timeout. Returned headers mean transport success even for HTTP errors. It is not an authenticated model/capability test or an approved arbitrary-URL native proxy. |
| conf_writer.php | Serializes posted fields into PHP, optionally starting from sample configuration. Save overwrites the session-selected or main configuration file; Check passes generated PHP to conf_checker.php. This is whole-file configuration authoring, not native dirty-field/schema validation. |
| conf_deletion.php | Uses posted/session profile selection and a name-hash basename check, refuses the main default filename and unlinks a legacy profile file. It does not test affected NPC/rule assignments or native profile reference guards. |
| server_version.php | Reads a local version-number file, with a hardcoded fallback if missing/blank. It is neither native recorded installation provenance nor live game compatibility. |
| version_check.php | Fetches a pinned-source remote branch version file and compares it with a local file. This audit does not contact that URL or verify contemporary release state. |

The Check dependency writes submitted text to a temporary PHP file and requires
it before inspecting expected variables. It executes that configuration; it is
not a syntax-only lint. The checker was not invoked, and no generated PHP was
executed as configuration. Native JSON validation must not inherit this path.

## Bounded evidence

Four pure/fake-I/O groups passed:

- Numeric text is emitted unquoted without numeric validation.
- Boolean true requires the lowercase string; a scalar field receiving an array
  uses its first scalar value.
- Blank numeric and four-level nested names are omitted from the generated buffer.
- Fake HTTP 404 headers still produce the URL check's transport-success status.

The writer fixture examined generated text only. The URL fixture replaced input
and header retrieval with fake functions. No real URL request, file save/delete,
configuration/session change or checker execution ran. Six pinned source hashes
and `writer-results.json`/`url-results.json` are retained externally under
`chevo-web-ui-tools-contract`.

Native profile deletion already has its atomic reference/default guard, and
native ordinary edits use structured APIs. Their evidence must remain separate
from a legacy file delete or PHP serializer. General configuration conversion,
version/update provenance and bounded provider diagnostics require their existing
runtime/ownership contracts. Complete caller/field behavior, independent review
and native/browser acceptance remain open. Documentation only; no merge/deploy.
