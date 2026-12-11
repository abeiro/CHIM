# Diagnostic and installer command contracts

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Three more command-support files are traced here. The focused command traces
now cover 19 distinct files from the 41-file inventory, not full acceptance.

## Database test and installation

`ui/cmd/testDb.php` inserts an event fixture then deletes eventlog rows whose
local timestamp is positive. Its cleanup predicate is not restricted to the
inserted fixture. It catches exceptions for system logging. This is not a
read-only database health check, and the handler was not executed.

`ui/cmd/install-db.php` uses fixed legacy connection settings, drops/recreates
application schemas and the vector extension with cascading removal, then runs
command-line imports of the default database and optional action seed. It is a
destructive installation workflow, not a migration preview or native health
probe. No connection settings are copied here, and no installer was executed.

Native health routes and transactional migration configuration exist separately.
They do not authorize a browser action to rebuild deployed databases. Installation,
upgrade, UTF8 preservation, backup and recovery belong to runtime ownership.

## AI Log Assistant

`ui/cmd/ai_log_assistant.php` obtains a stored API credential, collects recent
request/event records for model context, accepts prior conversation and a model
selection, and sends a model request. User-message SQL blocks and READ_LOG
directives invoke local helpers before that request. This is data transfer plus
diagnostic execution, not a passive log viewer.

The SQL helper checks a SELECT prefix and forbidden substrings, then appends
LIMIT 100 only if the text contains no LIMIT substring. That is not a parsed,
bounded query projection or a database read-only authorization boundary. The log
helper concatenates a supplied filename under the log path and reads the whole
file before slicing its lines; no canonical containment check appears there.

Five isolated extracted-helper checks passed using fake SQL/file functions:

- Plain SELECT gets the default limit.
- An explicit large limit passes unchanged.
- LIMIT inside a string prevents the default limit from being added.
- A forbidden substring inside a string rejects the query.
- A parent-path filename segment reaches the fake reader unchanged.

These are helper observations, not a live exploit, complete security review,
filesystem access or proof of database execution behavior. No real records, logs
or credentials were read, and no request was sent to a model.

The pending user choice is explicit unsupported status versus a separate bounded,
redacted, user-reviewed diagnostic-bundle plan. Native request-log dialogs and
recorded Home status do not implement this assistant. No generic SQL/file reader
or credential-bearing proxy is added.

External evidence: `chevo-web-diagnostic-command-contract/source-results.json`
retains three pinned source hashes; `helper-results.json` retains five checks.
Independent review and browser/native acceptance remain open. This audit changes
documentation only, without merge, deployment or runtime operations.
