# Model metadata command contracts

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces the four command-support model-list/parameter helpers. Exact paths
are retained in `donor-support-files.csv`; the following SHA-256 prefixes join
the descriptions to those existing source identities without depending on labels.
Focused command traces now cover 31 distinct files from the 41-file inventory.

| Pinned source hash prefix | Operation |
| --- | --- |
| 9dd1efb6516a1402 | Authenticated model list: accepts a stored key reference, loads its credential server-side, calls a fixed catalog URL with a ten-second timeout, skips empty IDs, sorts IDs and formats context labels. |
| e1a148911086033c | Public model list: calls a fixed catalog URL without authentication, transforms price/context/moderation labels and returns model values. It removes image/request price entries from labels. |
| aecd19539da3718a | Legacy parameter suggestions: accepts a raw credential and model from the form and maps one requested percentile into eight form parameter keys. |
| 54fa025d2df790eb | JSON parameter suggestions: same eight-field percentile mapping for a separate legacy connector shape; also logs the returned metadata response. |

The parameter helpers select percentiles 10, 50 or 90. They return provider
statistics as proposed form values, not a verified optimal configuration or a
successful inference request. They do not persist a connector in these handlers.
No explicit timeout is supplied in the inspected public-list/parameter stream
options. The presence of a model in a catalog is not account access, capability
compatibility, current availability or provider-test proof.

The legacy shared-header model caller fills a datalist, clears the current model
input and emits an input event after success. The current connector-page caller
has a separate choice dropdown keyed to the selected service/key. Complete caller
race, cache invalidation and draft-preservation acceptance remain open.

## Bounded evidence

Four extracted PHP transform groups passed with synthetic responses:

- Each parameter helper maps eight fields at all three supported percentiles.
- Authenticated-list transformation skips empty IDs, sorts IDs and formats context.
- Public-list transformation scales price labels, maps negative prices to free,
  and omits image/request charges.

These are historical formatting behaviors, not verified contemporary pricing or
recommended accounting. External `chevo-web-model-metadata-contract` retains all
four full pinned hashes and `pure-results.json`. No HTTP, stored-key access,
database operation or provider request ran.

## Native prerequisite

Current `EntityEditor::connectorSetup()` returns driver names, key references and
optional selected-connector readiness. Readiness validates configuration through
constructors and explicitly does not run models, transcription, vision or voice
listing. It cannot supply live model lists or parameter suggestions.

The existing provider-administration contract remains open: explicit supported
catalog adapters, server-owned credentials, bounded requests/results, capability
and error provenance, stable caching, and reviewed dirty-field application of
suggestions. A raw-key browser proxy or arbitrary provider metadata writer is not
added. Model testing remains distinct from discovery. Independent review and
native/browser acceptance remain open; no merge or deployment.
