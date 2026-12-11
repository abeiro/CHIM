# Oghma page evidence

The dedicated Configuration > Oghma Infinium page lists supplied articles and
authored additions separately. Both lists use the existing paged search API.
Supplied articles support exact category filtering and topic order. Detail
views show basic and advanced text and knowledge tags. An addition to a
supplied article displays the original text and tags alongside authored fields.
Creation and changed-field saves use only `/api/v1/edit/oghma-custom`; supplied
articles are read-only. Server-set kind, source and provenance are not sent.

The domain validates additions, but updates have no concurrent-edit revision
guard. The form says so. Inputs freeze while saving. A lost or server-error
response retains the draft and prevents retries. A successful create locks the
form and links to the saved topic, avoiding a duplicate POST.

Validation used the isolated migrated database and bundled catalog (1562 rows),
with two disposable authored rows. The probes verified create/addition kind,
custom-only kind, partial update preservation, clearing authored text without
changing supplied text, refusal of catalog writes and refusal to clear all text
of a custom-only topic. No gameplay or provider calls occurred.

Exact-source binding VM probes covered no-op saves, changed-field bodies,
retained fields, input freezing, unknown-outcome retention/no retry, and create
completion. Renderer VM probes covered paged catalog, supplied read-only detail,
custom detail, supplied text alongside additions and invalid-topic refusal.
Nine HTTP checks covered the page and byte-identical assets at root, `/chevo`
and `/review/nested` prefixes. JavaScript/PHP syntax and whitespace passed.
The VM uses element doubles; it is not a browser or DOM test.

Remaining donor workflows: category/letter button catalog, full source/alias
columns, edit dialogs, CSV upload/example downloads, catalog import/reset,
recovery-backed deletion, dynamic quest entries and audit. Catalog tools remain
command-line operations; no new administration endpoint is introduced. Dynamic
quest-triggered knowledge requires a gameplay contract. These are gaps, not
accepted exceptions. Screenshots, keyboard use and 1440/768/390 layout remain
unverified. No deployment, merge, or full-parity acceptance is claimed.
