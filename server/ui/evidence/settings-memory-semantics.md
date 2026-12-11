# Memory settings semantics

This table records the original mapping. Context summary window sizes are now
fixed, and the summary connector is read only from existing saved assignments.
See [current memory settings](../../managers/ConfigManager/README.md#memory).

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This follows seven global Memory fields, three profile memory fields and four
summary/middle-term connector fields from the editor manifest. It does not
complete dynamic-profile, diary, translation or other field mapping.

## Donor-to-native boundaries

| Donor field | Supported native meaning or remaining gap |
| --- | --- |
| `FEATURES@MEMORY_EMBEDDING@ENABLED` | No single equivalent master memory switch. `minime.enabled` controls the native embedding/trigger service; native search falls back to full-text retrieval when MiniMe is off. Turning it off does not disable all memory. |
| `FEATURES@MEMORY_EMBEDDING@TXTAI_URL` | `minime.url` is a service-address counterpart, not a verified interchangeable service protocol. Native calls include embedding, memory-trigger and action-trigger requests. Do not copy a URL and claim compatibility. |
| `FEATURES@MEMORY_EMBEDDING@USE_TEXT2VEC` | No independent native switch with this name. MiniMe availability and configured embedding dimensions govern native embedding work; memory search still supports full text. Donor source includes this flag in embedding paths despite a stale sample-config comment saying it is nonfunctional. |
| `FEATURES@MEMORY_EMBEDDING@AUTO_CREATE_SUMMARY_INTERVAL` | Donor queue construction multiplies its value by 100,000 to obtain the game-time bucket. Native `memory.window.gamets` already stores that scale. Direct copying uses the wrong units and may be rejected by the native range; unit conversion alone does not establish identical window construction. |
| `PLAYER_WORST_MEMORY_GAME_DAYS` | Declared donor lifespan control; no corresponding native expiry setting is established. Declaration is not proof of an active pinned donor expiry consumer. Do not map it to memory window length, recall limit or summary retention. |
| `SHORT_TERM_MEMORY_IN_COMPACT_CHAT` | Donor gates inclusion in Compact Chat, default true. Chevo uses `memory.compact_scene_history` with the same default and resolves the answering NPC through NPC, profile, NPC Defaults and Global. |
| `NEVER_CLEAR_RELATIONSHIP_DATA` | Donor `NpcMaster::restoreNPC()` reads this save-restoration policy. Native directed relationship state and load handling have separate ownership; this is not a memory recall or summary-retention switch. |
| `MIDDLE_TERM_MEMORY_ENABLED` | Purpose-level counterpart is `memory.middle_term.enabled`, default true, global/profile/NPC scope. Native worker resolves the effective NPC/profile setting and needs a configured global summary connector. Matching names do not certify equivalent generation or storage. |
| `SHORT_TERM_MEMORY_ENABLED` | Donor enables scene summaries between the middle-term high-water mark and current history. Chevo exposes scoped control of those summaries in Compact Chat through `memory.compact_scene_history`. |
| `SHORT_TERM_MEMORY_MAX` | Donor caps that scene-summary list, default 10. Native `memory.recall.limit`, default 3, caps search results for a different selection path. Do not substitute one cap for the other. |
| `CORE_CONNECTOR_SUMMARY` | Native `memory.summary.llm_connector_id` selects the context-to-memory worker connector globally; 0 means none. A donor ID is not a portable assignment and must be explicitly mapped. |
| `CORE_CONNECTOR_SUMMARY_ENABLED` | Native `memory.summary.enabled` (global, default true) pauses new summaries and keeps the selected connector. Connector `0` also leaves the worker idle. |
| `CORE_CONNECTOR_MEDIUMTERM` | Native `memory.middle_term.llm_connector_id` is the global middle-term worker connector. Identity must be mapped, and donor uses of this connector outside memory do not become native consumers. |
| `CORE_CONNECTOR_MEDIUMTERM_ENABLED` | No native counterpart: the former `memory.middle_term.llm_enabled` writer switch is retired and Settings no longer shows it. Connector `0` (Off) on `memory.middle_term.llm_connector_id` leaves the worker idle; `memory.middle_term.enabled` can be set globally, per profile or per NPC. |

Source witnesses: donor `prisma_settings_catalog.php:40-58,78-81,152-154`,
`lib/data_functions.php:4162,4917-5000`, `lib/settings.php:62-63`,
`lib/chat_helper_functions.php:2041,2677,2697` and
`lib/core/npc_master.class.php:1437-1443`. Native consumers are
`MemoryManager`, `MiniMeClient`, `MemoryEmbeddingWorker`, `ContextWindows`,
`MemoryContextWorker::windowConfig()`, `MiddleTermMemoryWorker::settings()`,
`MemoryDAO::findMiddleTermCandidates()` and the NPC capture in `NpcDAO`.

## Native controls and UI change

The dedicated editor now gives all 17 existing `memory.*` and `minime.*`
controls readable labels. Window span and settle time explicitly retain
game-time units; MiniMe timeout retains milliseconds. Native descriptions,
types, ranges, scopes, defaults, keys and write guards were unchanged in that editor pass. Connector
fields retain their existing integer controls and 0-for-none semantics.

`ContextWindows` uses time buckets, location changes, token bounds, minimum
event counts and settling before closing windows. A bucket is not a promise
that every resulting memory covers exactly that duration. The middle-term
retention control counts summaries per NPC, not days or recalled search hits.
No legacy alias, automatic transfer conversion or worker behavior was added.

## Verification and limits

The checks in this section are the earlier labeling pass, from before
`memory.compact_scene_history` gained profile and NPC scope.
Current ConfigManager definitions produced exactly 17 memory/MiniMe entries;
their defaults passed the existing value validator through a read-only
reflection probe. Four full-module simulated-DOM groups verified the 17 labeled
controls/descriptions, category placement, unit labels, no mount/unchanged-save
writes, exact guarded integer save and clean saved/disposed state. API responses
and that write were simulated; no actual worker or provider was run.
The five existing Profiles simulated-DOM regression groups also passed.
The existing ContextWindows suite passed six tests and six assertions against
current source; no worker execution or provider was involved. JavaScript syntax
and whitespace checks passed. Controller evidence is under
`chevo-web-memory-setting-semantics`, outside Git.

Browser layout, keyboard and visual acceptance, independent review, real memory
generation/recall and donor-to-native transfer remain unverified. Codex fallback
was user-authorized while the delegated worker was out of usage. No new
repository tests, dependencies, schema, runtime configuration, production
deployment, merge or game/rig operations.
