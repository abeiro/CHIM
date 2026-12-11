# LLM and TTS connector actions

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/core/llm_connectors.php:1443` and `ui/core/tts_connectors.php:474`.
Both expose explicit saved-record Clone; TTS also exposes confirmed Delete.
This adapter adds Clone/Delete to saved LLM and TTS editors only, not new
unsaved records or the STT/ITT pages.

## Behaviour

- Clone reads the source afresh, copies only schema-declared create-writable
  fields, excludes generated/write-only fields and appends Copy to its name.
  It preserves shared-key references and provider metadata. Unsaved editor
  values are not copied or discarded. A link opens the saved clone.
- A completed clone disables its button until reload; a pending operation
  locks controls. Unknown outcomes block further writes and do not auto-retry.
- Delete names the saved connector and ID, warns about permanence and drafts,
  and uses the existing guarded DELETE API. Referenced and compatibility
  connectors remain protected by the server. Cancel has initial focus; Escape
  cancels. Only successful deletion discards the deleted connector's draft.
- Known refusals retain editable drafts. Unknown/malformed responses block
  retries. Success returns to the list, with a fallback list link.
- Provider Test, model lookup and connector file portability remain unfinished.
  These actions never call an LLM or TTS provider.

## Verification

The later [response-identity guard](connector-response-identity.md) covers
ordinary read/save replies in all four connector families. It prevents malformed
successful replies from retargeting a future write; it adds no donor actions.

Supported in-app browser on the isolated migrated runtime:

- Cloned LLM connector 1 to 14 while its Name had an unsaved draft. The original
  draft remained editable. The clone used the saved name, not the draft.
- Cloned TTS connector 3 to 7. Independent API comparisons found every returned
  field identical to each source except ID and label, including provider
  metadata and shared API-key reference. No credential was read from the key API.
- Deletion of compatibility connector 1 returned the server refusal and kept
  the exact editable draft. Cancel and Escape closed confirmation dialogs.
- Final 390px confirmation was 348px wide, with document width 390px and a red
  destructive action. Screenshot:
  `D:/build/chevo-web-connector-actions/browser/delete-confirm-390.jpg`.
- Exact deletion-handler VM probes passed success, refusal, unknown and
  malformed responses, pending locks, duplicate suppression and retained drafts.
  These are not browser fault tests.
- Browser error logs were empty. JavaScript syntax and diff checks passed.

After explicit user authorization, the browser permanently deleted disposable
clone 14. It returned to the LLM list and the clone was absent. Browser error
logs remained empty. Screenshot:
`D:/build/chevo-web-connector-actions/browser/after-delete.jpg`.
No source connector was deleted. Browser network faults and slow-request
navigation remain unverified.
The descriptor-only TTS model-label defect recorded by this slice was later
fixed in #128; see [model-label evidence](connector-model-label.md). CSV
portability followed in #130; see [CSV evidence](connector-csv.md). Those changes
do not implement provider tests or model lookup.
No deployment, provider request or gameplay acceptance.
