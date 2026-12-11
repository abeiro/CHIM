# Oghma settings semantics

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`lib/core/prisma_settings_catalog.php:30-37`, `lib/oghma_parity.php:46-77`
and `lib/oghma_forced_context.php:425-519`.
Native: `ConfigManager`, `OghmaManager::knowledgeFor()` and `OghmaRules`.
This closes semantic tracing for the eight Oghma rows of the editor manifest;
it does not certify the other settings or actual gameplay retrieval.

## Field mapping

| Donor field | Native boundary |
| --- | --- |
| `OGHMA_INFINIUM` | `oghma.enabled` is the native retrieval switch, default true, at global/profile/NPC scope. It is a purpose-level counterpart; donor request eligibility and retrieval behavior are not automatically equivalent. |
| `OGHMA_AMOUNT` | Donor resolves a separate `topic_count` integer, clamped to 1–3, default 1. No native setting controls an extractor topic count. Native candidate ranking has a fixed 200-candidate ceiling, separate from returned articles. Do not map this value to `oghma.max_articles`. |
| `OGHMA_RESULT_LIMIT` | Closest purpose-level counterpart is `oghma.max_articles`: the final returned-article cap. Donor accepts 1–5, default 3; native accepts 1–3, default 3. Importing 4 or 5 needs an explicit incompatibility, not silent clamping. |
| `RACIAL_OGHMA` | Donor enables forced race signals alongside knowledge tags. Native knowledge-tag access and text/location matching do not provide a separate race-injection control. No alias is established. |
| `LOCATION_OGHMA` | Native `oghma.implicit_location` allows the current location to participate in matching, default true, global/profile/NPC scope. Donor forced location/hold injection is broader. A match can still lose to higher-ranked or bounded articles; the native control does not guarantee a location article. |
| `CORE_CONNECTOR_OGHMA_CUSTOM` | No corresponding native extractor connector. Native retrieval explicitly calls no model; an arbitrary dialogue/background connector must not stand in for this field. |
| `OGHMA_EXTRACTOR_FALLBACK` | No native optional LLM extraction fallback switch. Native catalog matching remains the supported model. |
| `OGHMA_EXTRACTOR_TIMEOUT_MS` | No native extractor timeout setting. Donor clamps 250–3000 ms, default 1500; a timeout on an unrelated provider is not equivalent. |

The dedicated settings screen incorrectly labeled `oghma.max_articles` as
"Oghma Topic Count". It now uses "Maximum Oghma articles", matching the native
NPC editor. The location switch now uses "Use current location" instead of
"Force Location Oghma". Both labels describe existing native consumers; no
retrieval, schema, setting range, inheritance, import or saved value changed.
The user-selected additive Oghma model is preserved. Unsupported donor controls
remain runtime gaps rather than newly introduced aliases or inactive fields.

## Verification

On 2026-11-14, ten pure-function checks passed against exact pinned donor
setting resolution and current native ranking/article bounds. Donor topic
count and result limit changed independently. Native article caps of 1/2/3/5
returned 1/2/3/3 articles; four matching candidates remained separate from the
final cap. Location-only matching disappeared when no location was supplied.
These checks do not simulate database retrieval or force donor extraction.

The five existing simulated-DOM Profiles groups passed against the complete
current settings module, including dirty-only name writes, inactive references
and preserved active forms. JavaScript syntax and whitespace checks passed.
Local artifacts: `chevo-web-oghma-setting-semantics/results.json` and
`inactive-dom-results.json`, with probe code outside Git. No repository tests
or dependencies were added. No browser/visual acceptance, independent review,
provider call, database write, deployment, merge or native-game test occurred.
Codex fallback was user-authorized while the delegated worker was out of usage.
