# Response Queue evidence

Control Panel > Response Queue now lists stored messages using the read-only
`/api/v1/edit/message-queue` route. It never calls the game's
`/api/v1/messages/{id}` delivery route, which marks a response delivered.
No reset, retry, cancellation, delete or delivery control is introduced.

The donor `ui/index.php?table=responselog` displayed the whole response table
in ascending row-ID order. This adapter keeps ascending message ID order and
uses bounded 100/200-row pages with Previous/Next and Refresh. View opens the
fresh full stored record, including original request, final payload, request
scope, lifecycle timestamps, notification settings/attempts and last error.

State meanings come from MessageHandler and MessageStatus:
- pending: work is pending; the result payload can be null.
- completed: work finished; the result awaits game retrieval.
- delivered: retrieved by the game; this does not prove speech finished.
- cancelled and expired: terminal states, unavailable for delivery.

The UI preserves those values rather than mapping them to a single sent flag.
Table text is escaped; detail JSON uses textContent. Invalid or unsafe IDs are
refused. Closing a dialog or opening a newer message invalidates late reads.
Private playthrough text can appear in payloads under the existing editing
access boundary. No new redaction or log-export guarantee is implied.

Validation used an isolated migrated database with 105 disposable messages
across all five states. Exact-source renderer/detail VM probes with element
doubles checked both payloads, null pending payloads, statuses, escaped text,
limits/pages, ID order, invalid IDs, late reads, empty and failure states. Full
rows compared equal before and after inspection, including delivery timestamps
and notification attempts. No delivery endpoint was called. An isolated DELETE
probe returned 405. Thirty-three HTTP page/asset comparisons passed across root
and two nested prefixes; Request Logs remains separately mounted, Server Logs
remains the default and six destination gaps remain explicit. JavaScript/PHP
syntax and whitespace passed. No new test files were committed.

These VM probes are not browser or DOM tests. Screenshots, native dialog focus,
Escape, keyboard navigation, responsive layout and browser Back/reload remain
unverified. No production data, provider calls, workers, game session,
deployment or merge was involved. Other Control Panel actions and the full
UI port remain incomplete.
