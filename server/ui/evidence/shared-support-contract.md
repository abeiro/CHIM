# Shared templates, aliases and maintenance

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This is a bounded trace of five shared-template and four other-support files,
not acceptance of their callers or transitive dependencies.

| Donor path | Inspected behavior / port boundary |
| --- | --- |
| `ui/core/tmpl/ui_utils.php` | Foreign-key select rendering/options; formatter-specific fallback queries all legacy LLM connectors. Option IDs/labels are HTML-escaped, selection uses loose equality. The empty global-parameter function supplies no contract. Native paged profile choices and inactive formatter references remain separate. |
| `ui/core/tmpl/data_tables.php` | Loads external table scripts and initializes the NPC table on DOM ready. Dependency presence does not prove donor filtering/order/paging semantics or native acceptance. No new external scripts are added. |
| `ui/tmpl/footer.html` | Shared fieldset-class persistence and title redraw; beforeunload immediately returns before warning logic. One shared storage key applies by matching fieldset IDs; malformed JSON is not caught. Native draft guards must remain intact. |
| `ui/tmpl/black.html` | Plain dark document shell with no action handler. This does not establish a native destination. |
| `ui/tmpl/oghma_context_rules_panel.php` | Compatibility placeholder explicitly says context rules were removed; no rule editor/consumer is supplied. Native Oghma ownership remains unchanged. |
| `ui/immersion.php` | Redirects chat to the chat test page; five known tabs go to the combined events page, unknown tabs become diaries. Other query parameters are retained. These legacy destinations do not establish native route aliases. |
| `ui/response_queue.php` | Redirects to the AI response page, retaining only page/limit/clear/export parameters. Page/limit have lower clamps but no upper cap here; nonempty truthy clear/export values are normalized. A compatibility redirect must not turn these into native maintenance authority. |
| `ui/tts_connectors.php` | Includes the core connector page. It is an alias, not another connector service or independent form contract. |
| `ui/vacuum_db.php` | Loads fixed legacy runtime paths, connects and runs `VACUUM FULL ANALYZE` during page rendering, without a handler-level POST gate. Then queries maintenance statistics and prints a table. Native database administration still needs an explicit owner, scope, initiation, quiescence and recovery contract. This handler was not run. |

## Evidence and limits

Five extracted checks passed: two VM groups show disabled footer warning and
malformed-storage interruption; three PHP query-builder groups show chat
parameter forwarding, unknown-tab fallback, and queue lower clamps/truthiness.
No redirect destination was dispatched. No clear/export, database operation,
external script fetch, real storage access or browser automation ran.

External `chevo-web-shared-support` retains nine pinned hashes, extracted code,
`footer-results.json` and `redirect-results.json`. These are source/fixture
claims, not browser behavior or full dependency acceptance. The authorized
Codex fallback continues while the UI worker is unavailable. Independent review,
native database contracts and browser acceptance remain open. No deployment.
