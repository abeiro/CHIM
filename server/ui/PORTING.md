# Original CHIM web UI port

Profile Import's independent default/slot/bulk-assignment post-actions are
traced in `evidence/profile-import-actions.md`. Bulk reassignment has a pending
user choice; native profile transfer does not perform it.

Four quest-agent support files have bounded parsing/persistence traces in
`evidence/quest-agent-contract.md`. Generated quest PHP and executable scenarios
remain within the existing quest-runtime ownership blocker.

Five shared templates and four compatibility/maintenance helpers are traced in
`evidence/shared-support-contract.md`. Legacy fieldset persistence and redirects
do not replace native draft guards, route contracts or maintenance ownership.

Legacy profile migration/loading and database/plugin downloads have a static
boundary trace in `evidence/migration-download-contract.md`. These execute or
package server state; native profile transfer is not their migration contract.

This is a delivery ledger, not a claim of parity. The original presentation is
HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`. The approved static
Configuration hub selects CHIM NPCs by default, with Settings, AI & Voice, and
World & Behavior groups. Historical captures place some tabs differently;
their grouping does not override that approved hub. Static child pages omit
dialogs and fields: use the original PHP for operations.

Original port baseline: chim unstable `e0991a41f94555ba8e3674be394a2993329c23ca`.
Latest fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`. The draft
stack has not integrated its newer prompt/history changes; branch checks below
do not prove acceptance against that target.
An external exact-source composition passed focused context, prompt, editor,
configuration, Rechat and Home HTTP checks; see
`evidence/target-composition.md` for the source hashes and remaining limits.
Preserve the existing entity editor, TTS Studio, directed relationships,
player background, revision checks, readiness indicators and shared key
references. No legacy database write is an integration API.

## Delivery order

The standalone donor Script Writer remains a separate runtime contract, with six
POST actions and extracted cue-loop evidence. Unsupported-versus-owner-plan
decision is pending; see `evidence/script-writer-contract.md`. Native voice
preview and Action Editor are not substitutes for this workflow.

Seven legacy dynamic-profile command handlers now have a bounded trace, including
five dynamically constructed wizard buttons, immediate per-field persistence,
batch partial-success behavior and a deprecated relationship endpoint. This does
not supply native AI generation; see `evidence/dynamic-profile-command-contract.md`.

Four destructive command handlers and their shared event helper have a separate
trace: broad response replay/deletion, generic table deletion, single-event and
latest-visible-event deletion. Count and acknowledgment mismatches are recorded
in `evidence/maintenance-command-contract.md`; native maintenance stays blocked
on the existing runtime/recovery contracts.

The two legacy bulk-copy command paths differ from native saved-setting copy:
one rewrites existing current-model marker files, the other copies an unsaved
form value into configuration files. Connector bulk-copy scope is a pending
decision; see `evidence/legacy-bulk-copy-contract.md`.

Legacy current-model cycling, global four-mode Rechat and character-map rebuilding
have explicit traces in `evidence/routing-command-contract.md`. Native mode
selection, request-bound Rechat and registered identities remain distinct.

Database-test/installer commands are destructive legacy operations, and the AI
Log Assistant transfers diagnostic context to a model. Their exact boundaries
and fake-I/O checks are in `evidence/diagnostic-command-contract.md`. They are not
implemented by native health, migrations, request-log dialogs or Home status.

Authored rumors are native: Oghma Infinium → Dynamic Oghma → Add Rumor
(`POST /api/v1/edit/oghma-updates/rumor`) stores a rumor for one hold or
everywhere with a lifetime in game days, which `RumorManager` reads. The donor
trace stays in `evidence/rumor-command-contract.md`.

Player speech-style generation has separate draft/Save semantics and history
selection evidence in `evidence/player-style-generation-contract.md`. Native
per-line Player Respeech does not supply a stored generated-style contract;
the scoped-generation planning choice is pending.

AI profile preview/regeneration and portrait appearance have a shared-service
trace in `evidence/ai-profile-generation-contract.md`. Submitted context is not
durable event provenance; regeneration persistence differs from appearance's
draft-only return. Existing native generation/vision ownership blockers remain.

Four model-catalog/parameter helpers have transform evidence in
`evidence/model-metadata-command-contract.md`. Native connector setup/readiness
does not establish model discovery, parameter recommendations or provider tests.

The shared donor settings-portability command has fake-import normalization and
post-commit-failure evidence in `evidence/donor-settings-packages.md`. Native
transfer remains a separate format and workflow; donor package conversion and
recovery are still unimplemented.

Nine gallery command/handler files now have bounded storage/provider traces in
`evidence/gallery-command-contract.md`. All 41 command-support files reconcile by
exact source hash across the focused evidence series. This is file accounting,
not complete branch/field coverage, gallery delivery or whole-port acceptance.

The donor profile-mode/slot-read APIs add per-profile random selection with
persistent runtime state, distinct from native fixed global mode. See
`evidence/profile-mode-api-contract.md`; randomizer planning is a pending user
choice and no inactive metadata toggle is exposed as a working feature.

The profile connector-test API has separate plan/execution evidence in
`evidence/connector-test-api-contract.md`. Native configuration readiness remains
provider_tested=false; live inference/audio/vision tests require their own
bounded, explicitly initiated contract.

Debugger timing/file logs and AI View have separate data/identity traces in
`evidence/debug-view-api-contract.md`. Their recorded samples, unbounded log
lines and name-first legacy projection are not native health or scoped actor
acceptance; existing diagnostic/identity owner blockers remain.

Protocol configuration and package administration have separate source/lifecycle
evidence in `evidence/plugin-admin-api-contract.md`. Upload completion can
activate code and migrations; native plugin support is not installer parity.
The native installation/recovery planning choice is pending.

Status/overlay polling has separate mutation/provenance evidence in
`evidence/status-overlay-api-contract.md`. Native recorded Home state does not
implement a pipeline HUD; scoped runtime telemetry is a pending planning choice.

Filter candidates and speech-preview APIs have scope/side-effect evidence in
`evidence/preview-filter-api-contract.md`. Sampled display names are not native
identities, and rewrite-bypassed donor pronunciation audition differs from saved
native pronunciation preview. Existing scope/provider decisions remain open.

All 29 API-support files now join pinned hashes to focused or earlier workflow
evidence in `evidence/donor-api-evidence.csv`; see
`evidence/api-support-reconciliation.md`. The relationship-batch wrapper reaches
an out-of-tree generation/inference plugin. File accounting does not close
its native bulk workflow or complete handler/field/browser acceptance.

The five legacy UI tools have file/network/validation traces in
`evidence/ui-tools-contract.md`. Their configuration checker executes PHP, and
header-fetch success is not provider capability proof. Native structured edits
and guarded profile deletion remain separate supported contracts.

The 15 diagnostic-support scripts have bounded operation groups and fake-I/O
evidence in `evidence/diagnostic-support-contract.md`. They include provider
requests, cache deletion, memory maintenance and full-log/client-INI downloads;
file accounting does not make these safe native administrative operations.

NPC evolution reports and playthrough/storage estimates have distinct contracts
in `evidence/report-stats-contract.md`. Model-generated history analysis is not
a static NPC export, and planner estimates are not exact gameplay counters.
The user chose to keep NPC evolution reports blocked.

1. Profiles and Global Settings: four dialogue slots, grouped background
   connectors, guarded settings inheritance and dirty-only saves.
2. Player, Narration, connector forms, shared keys, TTS Studio, World & Behavior.
3. Home widgets and Roleplay, with playthrough filters and detail views.
4. Control Panel and administrative workflows.

The shell and NPC implementation is draft PR #109, released for integration at
`8a88fb914b41ca08ae8cdbada60612bd30c741ed`. Settings extends `shell.twig` and
uses `/ui/configuration?tab=profiles|globals`; `/ui/entity/*` remains the
existing editor. This settings branch depends on #109 and does not duplicate
its NPC implementation.

Settings source is draft #111 at `cf05f557546752cae753b4d1a4f1ae12b3c3007f`.
The AI & Voice slice depends on that exact source and keeps the same shell.
Those are historical slice heads. Later scoped Profiles/Global Settings browser
checks are recorded in `evidence/settings-browser.md`; they do not certify every
settings action or the latest integrated head.

Audit source snapshot: draft [#164](https://github.com/abeiro/chevo/pull/164)
at `91ed774e254963368485ab64f6a3d7d72476fdb6`, dependent on #163 and the existing
draft stack back to #109/#111. The stack still derives from the original
baseline; target changes listed above need separate integration verification.
These PRs remain open drafts; source delivery is not merge, deployment,
independent review or whole-port acceptance. The audit below corrects stale
delivery labels using current source and linked slice evidence, without treating
historical browser checks as a test of this integrated snapshot.

Integration status after that snapshot: the draft-stack paragraphs above are
kept as history and no longer describe the open state. Seven UI lanes are
merged into `unstable`: #269 (Settings), #270 (knowledge), #271, #273, #274,
#275 and #276 (`ed1e1b7`). Each lane had individual browser checks before
merge. A shell follow-up on top of `ed1e1b7` also exercised the combined UI
in Edge at 1440, 768 and 390 pixels using an isolated server and disposable
data. It covered representative rendering, navigation and read states.
Phase 2 (#272) remains a draft.

## Screen and operation mapping

Paths below `/edit` mean `/api/v1/edit`. All links must include the installation
base path. Access is the existing local API/web-server access; this port must
not expose server files, keys or private narrator data through new public APIs.

| Original destination / operation | Current owner and supported boundary | State / required verification |
| --- | --- | --- |
| Configuration hub, brand menu, NPC cards and card-to-editor navigation | Slim/Twig UI; `/edit/npc`, `/edit/profile` | Separate shell/NPC owner. Check card ID, Back, reload, empty state, base path and three widths. |
| NPC list Filters | Existing exact `/edit/npc` scalar filters | Favorites, Dynamic profile, Locked and assigned profile combine with search before count/paging. Profile names load lazily in 50-row pages, retaining off-page IDs. Applied filters survive list/card/Create URLs and Cancel. Other donor filters/card actions remain tracked; browser acceptance pending. See `evidence/npc-actions.md`. |
| NPC alphabet strip | `/edit/npc?letter=A` through `Z`, or All | Native case-insensitive first-name-character predicate combines with search/profile/flags before paging. All retains other initials. Links/navigation preserve the selected initial; list ordering is unchanged. Browser acceptance pending; see `evidence/npc-actions.md`. |
| NPC card order | `/edit/npc?npc_order=cards` | Card UI opts into the pinned donor's literal-name/favorite/update-time/name/ID order across the full result set. Generic API default order is preserved. No visible name-sort toggle exists in the pinned donor. Browser acceptance pending; see `evidence/npc-actions.md`. |
| NPC page navigation | Existing bounded `/edit/npc` reads | First/Previous/ten numbered pages/Next/Last preserve applied filters and URLs. Stale offsets correct once; native page size remains 50. Browser acceptance pending; see `evidence/npc-numbered-pages.md`. |
| NPC editor categories | Existing native record/settings/voice forms | Seven donor categories organize existing controls without changing write contracts; cross-tab drafts, permissions and validation recovery retained. Unsupported actor/command/Background Life/version/provider actions stay explicit; full field/action and browser acceptance pending. See `evidence/npc-editor-tabs.md`. |
| NPC assigned-profile picker | Existing nullable profile_id record update and paged profile reads | Lazy name choices retain off-page/typed IDs and unrelated drafts; explicit default choice clears assignment. Pending-save/read races are guarded. No new assignment revision/concurrency contract; browser/review gates open. See `evidence/npc-assigned-profile-picker.md`. |
| NPC Oghma knowledge preview | Existing read-only `/edit/oghma-access-preview` | Current draft tags open a literal native access preview with search/categories, bounded pages and topic links. Close/navigation preserve edits and cancel reads. DOM and real isolated API composition passed; browser/independent review remain open. Native additive/access semantics are preserved; see `evidence/npc-knowledge-preview.md`. |
| NPC directed relationships | Existing playthrough-scoped pair read/PUT contract | Saved NPCs embed the native revision-checked pair editor outside the record form after explicit verified playthrough selection. Starts with the current NPC as source; paged choices, separate drafts and scope/write guards have DOM and real isolated HTTP evidence. Bulk build/history/full donor field parity and browser/review gates remain open; see `evidence/npc-directed-relationships.md`. |
| NPC Recent Events / recipient selection / Inject Event / shared-event Delete | Separate standalone donor script; native context-event administration is read-only | Integrated exact-NPC history/type counts remain missing. Authored off-scene injection and shared deletion need the event owner's scope, provenance, reconciliation and recovery contract; planning choice pending. Distinct from profile versions; see `evidence/npc-event-history-contract.md`. |
| NPC inherited Prompt Head / Copy Current | NPC-only character Prompt Head plus separately resolved roleplay guidance | Copy Current stages inherited roleplay guidance as an NPC override for ordinary dialogue and Rechat. It replaces the inherited text in the guidance section. See `../managers/ConfigManager/README.md#npc-roleplay-guidance`. |
| NPC Roleplay Goals | Native structured goals validation and whole-field record update | Text/status rows retain IDs, native limits and cross-tab drafts. Legacy text remains unchanged unless explicitly replaced; original draft recovery is available before Save. No per-goal revision/merge or Background Life execution implied. Browser/review gates open; see `evidence/npc-structured-goals.md`. |
| NPC Export Bio / Import Bio / new-name import | Separate native reusable-template transfer already exists | Direct NPC transfer remains blocked: complete 24-key mapping finds nine unsupported template fields and typed legacy-goal conflicts, with different replacement/identity/recovery semantics. Scope/owner decision pending; see `evidence/npc-transfer-contract.md`. |
| NPC Favorite card action | Guarded PATCH `/edit/npc/{id}/favorite` | Separate star button uses atomic expected-flag writes and verifies replies. Stale/unknown outcomes require reload; confirmed changes remain in place until Reload NPCs refreshes order/filters. Generic editing is unchanged; browser acceptance pending. See `evidence/npc-favorite.md`. |
| NPC Lock, auto-lock and destructive card/bulk actions | Native lock flag is honored by biography paths, with narrower semantics | The NPC editor's Delete NPC button uses generic deletion and warns about associated data and the lock's limited scope. Generic editing/deletion and save-load restoration bypass lock protection. Broader protection, reserved identity and recovery contracts remain blocked; do not copy the donor history-protection promise. See `evidence/npc-lock-delete.md`. |
| Profiles list, New, name, prompt, connector fields | `/edit/profile`; self-describing profile schema | Dedicated adapter; New #116 and saved-name refresh #120. Sidebar now pages 50 records while preserving drafts, selected editor and reload offset. Slot reads cover the whole store; new pagination has DOM/API/HTTP evidence with browser acceptance pending. Ordinary fields have no revision guard. See `evidence/settings-browser.md`. |
| Standard, Fast, Powerful, Experimental LLM | Four profile connector columns; conditional `expected_<column>` PATCH | Implemented backend; UI acceptance pending. Null means inherit, not dialogue failover. |
| Profile Diary and Formatter connectors | Native stored columns, inactive in dialogue | Dedicated Profiles shows escaped stored IDs as read-only references with explicit inactive status. No selectors, readiness/provider calls or routing are added. Native activation and donor behavior remain unverified; see `evidence/settings-native-crosswalk.md`. |
| Profile Fallback LLM (`llm_fallback_id` + metadata `LLM_FALLBACK_ENABLED`) | Native dialogue backup, one retry before any reply reaches the game | Dedicated Profiles has a Dialogue Fallback card (switch + connector select) staged into Save All; it sends `expected_llm_fallback_id` and, for the switch, `expected_metadata`, keeping other metadata and overrides. The generic profile editor also sends `expected_llm_fallback_id`. A new choice is server-checked as a configured dialogue connector; a stored one is not re-checked and is skipped at runtime if unusable. Contract in `api/v1/editing/README.md`. |
| Profile Slots | Profile `slot` column | Distinct from four chat models. Do not claim game-wheel support from an editable column. |
| Default NPC / Narrator flags | Dropped (`core_profiles.default_npc`, `default_narrator`) versus runtime `default_profile_id` | The stored display flags were never read and are gone. A default-switch control needs an explicit supported runtime configuration operation. The selected narrator is chosen per save in CHIM Chat. Old profile files that carry the keys still import; the keys are ignored. |
| Profile override / revert to inherit | `/edit/profile/{id}/settings/{key}` | Guarded one-key PATCH with previous revision; preserves other metadata. Verify false, zero, blank, stale writes and reload. |
| Rules dialog | `/edit/npc-profile-rule`; dedicated reviewed DELETE | Dedicated dialog #115 supports exact registration conditions, authoring and temporary recreate recovery; existing NPCs remain assigned. Rule lists and profile choices page 50 rows, preserving drafts/recovery and off-page selections. Dedicated deletion now atomically compares all nine saved fields; rule saves/generic deletion remain unguarded. Browser acceptance and donor regex/name/faction/metadata semantics remain open. See `evidence/profile-rules.md` and `evidence/profile-rule-delete-guard.md`. |
| Profile Import, Export, Clone | `/edit/profile` create/read | Adapter copies saved name, prompt, six active connectors and valid behavior overrides; explicit connector mapping on import. Transfer connector choices now page 50 records and retain off-page mappings; see `evidence/settings-transfer-connectors.md`. Slot/default flags/other metadata stay local. Decoder and isolated API checked; browser acceptance pending. |
| Global Settings and Player Export, Import | `/edit/config` read; staged rows, then existing guarded saves | `settings-transfer.js` `bindValues`: Global exports the saved value or "not set" of every shown row except connector choices, the chat mode, service URLs and audio devices; Player exports its voice rows (not the voice connector) and the open save's character text. Import refuses while edits are unsaved, then stages values as unsaved edits; retired, connector and unknown keys are skipped and listed. Nothing writes until Save All, the voice row Save or Save character. |
| Profile Delete | `/edit/profile/{id}` guarded DELETE | User-selected atomic reference/default guard #121 and dedicated confirmation #122 implemented. Disposable deletion and refusal passed scoped browser checks; no recreate/reassignment recovery is promised. See `evidence/profile-delete.md`. |
| Profile preset row (Apply, Save as new…, Overwrite…, Export, Import) | `/edit/profile-settings-preset` | Named presets of native profile-scoped settings with value/inheritance snapshots, override and preset revision guards, 256 KB import and exact refusal of original CHIM files. The four donor built-ins and its 18 legacy keys have no exact native mapping and are not offered. Migration, the five operations and 409 refusals passed on disposable PostgreSQL; in Edge at 1440 and 390, Apply (draft warning, Escape, focus return, confirmed reload), Save as new, Export, Import, Overwrite and stale refusals passed with unaffected profiles/NPCs unchanged. Screen readers remain open. See `evidence/profile-settings-presets.md`. |
| Global preset dialog | No global preset contract | Global apply also rewrites every profile in the donor; out of this slice. Not implemented. |
| Test / Test Global Connectors | Connector readiness and test endpoints | Readiness is configuration-only and says provider not tested. Pressing Test Global Connectors is the deliberate operation: it sends one short request per saved connector and marks each route passed or failed. |
| Global four category tabs | ConfigManager definitions and `/edit/config` | Dedicated grouped adapter #111; scoped save/inherit/import-to-draft browser checks exist. Original labels: Prompt & Rechat, Memory & Others, Context & Knowledge, Global Connectors. Profiles is the fifth tab of the same row, replacing the separate scope links; its own categories are a smaller row inside the editor (see `evidence/profile-settings-presets.md`). Global presets and full field/action acceptance remain open. |
| Oghma settings fields | Three native retrieval settings; donor has eight distinct controls | Dedicated labels now say Maximum Oghma articles and Use current location. Donor topic count is separate from result limit; native article range is 1–3, not donor 1–5. Extractor/race/forced-context controls remain distinct gaps. See `evidence/settings-oghma-semantics.md`. |
| Memory settings fields | Native memory workers, retrieval and MiniMe controls | All 17 native controls have readable labels; types/scopes/units remain native. Fourteen donor memory/task fields are traced, including the 100,000 interval scale and distinct short-term summary/recall caps. No automatic alias/import conversion or worker change; see `evidence/settings-memory-semantics.md`. |
| Prompt-context selections | Fixed native sections and separately guarded observations | All 44 donor selections now have explicit native boundaries. Donor filtering removes tags across buckets; native narrower controls are not a general section registry. The prompt-owner decision remains pending; see `evidence/settings-context-option-semantics.md`. |
| Dialogue, Rechat, language and translation fields | Native authored guidance, model-slot modes and reply instructions | Twenty-six donor rows are traced. Rechat responder modes differ from model slots; native language/word guidance is not translation or a hard word limit. Translation backend-plan choice remains pending; see `evidence/settings-dialogue-semantics.md`. |
| Remaining settings contracts | Task routes, context capture, registration and subsystem owners | Final 51 editor rows have bounded assessments: nine related native settings and 42 unverified owner contracts. All 156 rows are accounted for, without claiming active donor consumers or field acceptance; see `evidence/settings-remaining-contracts.md`. |
| Global settings Save All | `/edit/config/{key}` guarded PATCH | Save only changed keys. Separate requests can partially succeed; show per-row outcome, retain failed drafts, never claim atomicity. |
| Global inherit | `/edit/config/{key}` with `present:false`, `expected` | Removes saved override; built-in default applies. Verify read/reload. |
| Global Clear Reanimation Status | No matching native tracking/reset API verified | Donor removes a legacy metadata flag and strips zombie text from NPC biographies in bulk; this is separate from a tracking setting. Native ownership/recovery plan choice is pending. Preserve authored NPC text; see `evidence/settings-handler-contracts.md`. |
| Global chat slots | `llm_routing.profile.id` and its four profile columns | Same records as Profiles, not duplicate global settings. |
| Separate task connectors | `llm.background.default_connector_id`, Decisions, Characters & World, Player respeech | Existing routing API. Do not invent consumers for reserved tasks. Memory uses existing memory settings. |
| Player | Playthrough background subresource; `player.*` settings | Background is playthrough-scoped and revision-checked. Player name remains file configuration. Original stats, speech-style generation and other fields need individual mapping; no generic player entity. |
| Narration | `/api/v1/narrator/checkpoint`; `/api/v1/edit/narrators` | The game's narrators are session-bound immutable checkpoints. Settings > Narrators is per-playthrough CRUD over authored rows (create, edit every ordinary setting, retire) that a witnessed `sync_authored` applies to the branch; there is still no global narrator row. Preserve private API handling and active-playthrough/session constraints. |
| LLM connector forms | `/edit/llm-connector`, `_setup`, `{id}/readiness` | Dedicated editor with Clone/Delete and donor-format CSV transfer. Browser/API evidence: `evidence/connector-actions.md`, `evidence/connector-csv.md`. Provider tests and model lookup remain open. |
| TTS connector forms | `/edit/tts-connector`, `_setup`, readiness | Dedicated forms preserve provider metadata and voice mapping; Clone/Delete and CSV transfer use existing APIs. Clone/CSV roundtrip browser/API comparisons passed; full provider coverage and remaining action acceptance stay open. |
| STT connector forms | `/edit/stt-connector`, `_setup`, readiness; `stt.connector_id` | Dedicated forms expose model/language/vocabulary metadata; the time limit is fixed by the server and a stored `timeout_seconds` is dropped on save. Runtime validates provider support; browser speech plugin remains separate. Browser acceptance and tests remain. |
| Browser speech addon | Donor recognition page and legacy game impersonation queue | Native transcription returns text; native dialogue requires the client load session. No browser-to-game handoff is verified. Five source/VM checks expose pending-after-Stop and fragment concatenation behavior. Unsupported-versus-runtime-plan decision pending; see `evidence/browser-speech-contract.md`. |
| ITT connector forms | `/edit/itt-connector`, `_setup`, readiness | Dedicated forms expose model metadata and explicit shared-key choice. Provider tests and browser acceptance remain. |
| Connector read/save response identity | Native positive integer IDs; original URL-bound record | LLM/TTS/STT/ITT refuse mismatched loaded/updated IDs and malformed created IDs before changing target or clearing drafts. Unknown replies block retry rather than redirecting a later save or creating a duplicate. Sixteen DOM groups and four native schema reads passed; see `evidence/connector-response-identity.md`. |
| API Keys | `/edit/api-badge` | Dedicated write-only key page with explicit replacement, label-only updates and no fragments. Legacy preset grouping/autosave and provider tests remain. No credential read-back API. |
| TTS Studio library / playback / upload / replace / audition | `/api/v1/tts/studio*`; current dedicated UI | Preserve existing WAV size limit, SHA-256 replacement confirmation and request header. Audition is explicit and may cost money. No delete/clone API. |
| TTS provider voice administration / editable fallbacks | Native wrapper capabilities differ per driver | Six core drivers reject clone/list; Inworld implements both but has no Studio administration route. Donor sync/resync/unsync/delete/cache and fallback authoring remain distinct gaps; plan choice pending. See `evidence/tts-provider-administration.md`. |
| TTS Studio Pronunciations | Global `tts.pronunciation.rules` / `.defaults`; `PronunciationDictionary` and `TTSWrapper` | Dedicated global rule/default/filter editor and pure native draft preview implemented, with independent guarded saves and explicit draft recovery. NPC/race/Oghma-tag scope is absent; runtime-scope choice is pending. Saved-global-rule audition stays in TTS Studio. Browser/review gates open. See `evidence/pronunciations-editor.md` and `evidence/pronunciations.md`. |
| NPC Biographies | `/edit/biography-template`, `/edit/biography-catalog`; new-NPC application and read-only application reports | #133–141 provide reusable storage/application, catalog/editor, native/CSV transfer controls, atomic bulk recovery and Oghma previews. Core editor has earlier isolated browser evidence; later transfer/bulk/preview controls have source/API/DOM evidence with browser acceptance pending. See `evidence/biography-templates.md`; preserve the released biography owner's implementation. |
| Oghma Infinium | `/edit/oghma-article` read-only, `/edit/oghma-custom` domain rules, guarded catalog and native authored administration | Catalog status/sync and native authored transfer/removal/recovery controls are implemented; browser acceptance remains pending. Preserve additive semantics; incompatible donor replacement/hiding/metadata actions stay blocked by user decision. Legacy JSON/named-CSV conversion and explicit native-import review controls are implemented; incompatible rows retain a separate human-review file. See `evidence/oghma-administration.md`. |
| Descriptions | ItemDescriptionAdmin guarded list/detail/custom-write/transfer API | Dedicated screen supports browse/search/A–Z, add/edit, reviewed CSV/JSON import, complete export/example, and backup-gated reset. Browser acceptance remains pending. Supplied catalog and runtime lookup are unchanged. See `evidence/descriptions.md`. |
| Action Editor | Fixed book actions, game-gated companion orders and plugin-owned ActionProvider | No authored-action administration API. Eight donor POST branches need reviewed identity/override/parameter/behavior/reset contracts; existing native execution is preserved. Separate runtime-plan choice pending; see `evidence/action-editor-contract.md`. |
| Prompts Manager | PromptManager fixed templates; separate native authored guidance | Donor database overrides/Save/Clear/CSV and the separate executable PHP editor are distinct workflows. No native prompt administration contract; preserve merged target contracts from #175. Override-plan choice pending, PHP source writing blocked; see `evidence/prompts-authoring-contract.md`. |
| Server Plugins / installer | PluginManager manifests and plugin routes; `plugin` is game plugins | Dedicated list/details, typed settings and enable/disable controls. Conditional writes, scan/upgrade/uninstall and compatible package installation remain open; see `evidence/server-plugins.md`. |
| Home versions / status | `/edit/server/recorded-status` read-only projection | Home now shows the native installation's saved release/check summary with exact UTC check time, explicit missing states and manual reread. It does not invoke the status checker, expose diagnostic reports or prove installed build/client versions or current liveness. Browser/review gates remain open; see `evidence/home-recorded-server.md`. |
| Home recent events / full timeline | `/edit/context-event` | Dedicated recent-dialogue widget #123/#129 and scoped Events link implemented; stable microsecond/ID selection and exact event/read totals. This does not implement the other Home aggregates. See `evidence/home-actions.md`. |
| Home event-type breakdown | `/edit/event-types?playthrough={uuid}` | Read-only full-timeline counts, paged Home dialog and exact-type Events links implemented. No eager group read; browser acceptance pending. See `evidence/home-event-types.md`. |
| Home request completion periods | `/edit/request-outcomes` | Native recorded outcome totals for 24h/72h/week/lifetime, cached period cycling and manual Refresh. Explicit server-wide scope and all-status denominator; monetary totals remain blocked. Browser acceptance pending; see `evidence/home-request-outcomes.md`. |
| Home recent word cloud | `/edit/dialogue-words?playthrough={uuid}` | Complete newest-10000-line aggregate, top-100 SVG cloud, pointer/keyboard count display and local resize implemented. Full count table accompanies the cloud. Browser acceptance pending; see `evidence/home-dialogue-words.md`. |
| Home Detected Mods | `/edit/load-order/status` and bounded `/edit/load-order` | Recorded active-prefix count and full/light load-order dialog implemented; retained rows excluded and counted separately. Server-wide recorded state, not playthrough scope or game liveness. Browser acceptance pending; see `evidence/home-actions.md`. |
| Home Locations | `/edit/location-catalog/status` and bounded `/edit/location-catalog` | Shared game/curated locations plus selected-playthrough player locations. Counts and paged stable identities implemented; no runtime trace ID is presented as a travel target. Browser acceptance pending; see `evidence/home-actions.md`. |
| Home Skyrim stats, diary and relationship history | Gameplay observation, diary and relationship owners | No verified misc-stat current-state reader, durable diary-entry/audio contract or relationship change-history producer. Delivered word cloud, locations, event types and request completion are listed separately above. Missing counters are not zero. |
| Roleplay Events, filters, pagination and details | `/edit/context-event` read-only | Dedicated scoped list/details #118 with people/location labels and recorded clocks. Descending native clock/ID order and bounded numbered navigation apply before/over native 50-row pages, with one stale-offset correction. Generic API defaults remain unchanged. Live monitoring awaits the best-effort versus commit-ordered-feed choice after a real late-commit miss was reproduced. Deletes (selected rows or the latest 5–100, previewed with their dependent memories and diaries, undoable for 30 days from Recently deleted, audited) go through `/edit/event-edits/{playthrough}` and `ContextEventRemoval`, the same path as the in-game delete. Shared hide preferences/type mapping remain a gap; native text-only search is not an established donor full-payload-search requirement. See `evidence/roleplay-events.md`, `evidence/event-log-order.md`, `evidence/event-log-pages.md` and `evidence/event-log-filter-contract.md`. |
| Roleplay AI Responses / detail | `/edit/playthrough/{id}/responses` read projection | Dedicated bounded scoped projection/UI #131–132, with Prompt Copy/manual fallback. Generated/provider states remain separate from delivery/spoken proof. Clean/export, Oghma provenance and combined timing remain gaps; current dedicated donor has no per-row Delete action. See `evidence/roleplay-responses.md`. |
| Roleplay Memories / detail | `/edit/playthrough/{id}/memories` read projection | Dedicated scoped list/detail, owner/participant/search filters and paging. Edit, Forget/Restore (selected), make one NPC forget everything, Forget all and History with Undo go through `/edit/memory-edits` (`MemoryEditor`); forgotten memories keep their rows so no worker writes them again. The latest digest can be edited or regenerated, and all of one NPC's digests rebuilt. Sync now wakes the memory workers (`MemorySync`) after showing what is waiting. |
| Books / detail | `/edit/book` plus scoped `book.read` events | Dedicated read-history/current-text adapter. Donor row deletion, historical content, physical diaries and summary semantics remain gaps; see `evidence/books-actions.md`. |
| Adventure Log | Native context events, game clock, month counts and bounded day records | UTC/game calendar, scoped day paging, readable native/UTC times, current people/place labels, consecutive location grouping and complete day/all CSV within explicit size bounds are implemented. Donor-only producer parity, browser acceptance and independent review remain open; see `evidence/adventure-clock-labels.md`, `evidence/adventure-exports.md` and `evidence/adventure-export-contract.md`. |
| CHIM Diaries / diary audio | No matching durable entry/author/audio administration contract verified | Requires diary producer/storage, scoped administration/recovery and entry-bound audio ownership. Separate subsystem-plan choice pending; memory summaries are not diary entries. See `evidence/adventure-diary-contract.md`. |
| Soulgaze Gallery / picker / visual-context Save/Lock/Remove / asset Delete / transforms | Native transient vision description is separate from owned gallery assets and authored visual records | Storage/serving, portrait references, authored consumption and deletion/recovery contracts remain missing; three donor transformation references lack pinned handlers. Gallery-plan choice pending; see `evidence/gallery-contract.md`. |
| Active Quests / detail | No durable native quest-list projection verified; context rejects `quest` events | Private question-bound journal RPC objectives are not a persisted Active Quests list. Stable quest/playthrough identity, producer and read scope remain missing; see `evidence/quest-agent-contract.md`. |
| AI Quest Manager | No verified matching quest administration/producer contract | The active nested shell has seven tabs, including reference datasets, logs and traditional quests. Native authoring/progression and reference-table semantics remain owner blockers; a separate subsystem-plan choice is pending. See `evidence/donor-file-coverage.md`; no endpoint or empty-success catalog is fabricated. |
| Background Life / history / rumors / larger map | Location catalog/state; rumors are Dynamic Oghma entries (Add Rumor, lifetimes, the rumor judge) | Seven donor endpoints audited in `evidence/background-life-contract.md`: enrollment/scheduling, activity/diary history, command/spawn/tracking and map assets lack verified native contracts. Native BGL phases 1 and 2 now supply the roster, positions, Run now and the journal (thoughts, diary, letters), shown on Roleplay → Background Life; rumors live on Oghma Infinium → Dynamic Oghma; the map remains open. |
| Request Logs / detail | `/edit/llm-request-log` | Dedicated bounded list and fresh literal payload dialogs #117. Clear remains unsupported; preserve the local access boundary. See `evidence/control-actions.md`. |
| Cost Breakdown | LLM request records | Today, Date, and Week controls show the recorded USD total, plus a pie chart and breakdown by request purpose. Missing costs and recorded zeros have separate counts. |
| Response Queue | `/edit/message-queue` read-only | Dedicated paged list/full payload adapter #117. Reading never consumes delivery. No reset/retry/delete API. See `evidence/response-queue.md`. |
| Relationship Logs | `GET /edit/relationship-logs` | Read-only learned changes for the active playthrough and applied save checkpoint. Authored edits remain independent of saves. |
| Oghma Audit | Correlated NPC retrieval decisions | Native read-only audit with bounded history, topic reasons and routing or request filters. |
| Server Logs | External dashboard destination in donor | Read-only log viewer over `GET /edit/server-logs` (all journal events, the fixed journal views and the PHP/Apache runtime sources with redacted message text): source picker, time range, level chips, search with highlight, live mode, collapse repeats, wrap, previous/next error, copy line, download, component and exact correlation ID filters, Refresh and cursor-based Load older. Only the selected source is read. 403, 409 (log rotated) and 503 show fixed text. The tab stays first and is opened by its explicit `tab=srvlogs` link; it is not the Control Panel default. |
| Audio & Image Cache | Published dialogue audio is separate from samples, previews and private narrator audio | A local, bounded, read-only audio inventory is available. Playback and gallery assets require separate ownership and serving contracts. See `evidence/cache-viewer-contract.md`. |
| Playthrough Management | `/edit/playthrough`, `/edit/save-point`, background and directed relationships | Preserve existing-only workflows. Archive/delete/restore is not implemented by read-only entities. Standalone retention audit in `evidence/retention-contract.md` covers protection/policy/preview/run/worker gaps; event-age preview never deletes events. Separate storage-plan choice pending. |
| Database Manager, backup, restore, import, maintenance | Control Panel › Database, `GET/POST /edit/database-backups`, `bin/db-backup.php` | Manual and cron-scheduled backups of the whole chim database: `pg_dump` custom format as the application role, leftover test schemas excluded, verified with `pg_restore --list`, SHA-256 and a `manifest.json` (schema version, build, playthroughs, row counts) in `database_backup_directory`. The page reads manifests only and never starts a backup on open; scheduled backups keep the newest `database_backup_keep_scheduled`, skipping protected ones. Backups can be protected, deleted (confirmed by ID), downloaded as a `.chim-backup` tar through a single-use token, and uploaded in chunks; an upload is checked (archive shape, manifest, SHA-256, full `pg_restore --list`, public schema and allowlisted plugins only, not newer than this build) and kept, never restored. Restore is a preview (manifest, schema same/older/newer, single-use token) plus a typed RESTORE, queued for the root helper `bin/chim-dbadmin` (one sudoers rule, no arguments; settings in `/etc/chim/dbadmin.json`; examples in `examples/services/chim-dbadmin.*`). The helper checks the backup, makes a verified pre-restore safety backup, loads the dump into a new database as the application role (plugins are created separately as postgres, so the dump's SQL never runs as a superuser), closes connections and swaps names, runs pending migrations and waits for health, and swaps back on failure. The previous database is kept as `<db>_rp_<job>` until deleted from the page. Maintenance runs as the application role on request only: Check database (sizes, top dead-row tables, leftover schemas from PostgreSQL statistics), VACUUM (ANALYZE), compacting the system catalogs one table at a time with a 3-second lock timeout, and dropping leftover `chim_test_<hex>` schemas that interrupted test runs leave in the configured database; retired schemas are only listed. Factory reset (Danger zone) clears the game data only: every table with a `playthrough_id` (found from the schema), the per-playthrough rows of `core_location` and `core_playthrough`, with cascades; queues and the LLM request log only when asked. It runs as the application role in one transaction holding the timeline control row, and only after a verified `pre-reset` backup made in the same request succeeds. Settings, profiles, connectors, NPC registrations, Oghma, the location catalog, prompts, plugins and backups stay. A full reset to an empty database is not offered. With `backup_directory` in `/etc/chim/lifecycle.json`, `bin/chim-lifecycle backup` also lists its verified dump as a `pre-update` backup (hard link plus a format-1 manifest, pruned to `backup_keep_pre_update`); its rollback snapshot is unchanged. The restore helper leaves such dumps' CREATE DATABASE entry and leftover test or retired schemas out of the restore. Do not transplant donor SQL or target the old server. |

## Reachability distinctions

The donor navbar's old Configuration, voice management, profile backup/restore,
Chrome speech and troubleshooting links are CSS-hidden or commented. They are
not extra visible hub destinations. The wizard profile overlay, connection
tests, regenerate-character-map and old import/delete handlers remain separate
historical workflows. Hub playthrough/dbmgr panes have no matching tab button.
Handler files under `cmd`, `api` and `tools` are operations, not screens.

The pinned file-level audit is in `evidence/donor-file-coverage.md`: all 1159
original candidate lines account for 76 files, while the filtered UI tree also
contains nine standalone scripts and 124 PHP/HTML files with no candidate row.
All nine scripts have source/contract classifications; the addon findings are
in `evidence/donor-addon-script-contracts.md`. Native compatibility, installation
and browser/audio gates remain open. These are source-container
counts, not accepted-action counts or evidence that direct/older paths are dead.
The 124 support files are now indexed in `evidence/donor-support-files.csv`,
with source hashes and lexical reference witnesses. At that inventory snapshot,
ten had literal workflow evidence references and 114 had none under its rule.
Later focused traces now join the remaining 34 other-UI/addon/template/quest
rows in `evidence/donor-remaining-support-evidence.csv`; all 34 pinned hashes and
document witnesses were verified. The original lexical counts are historical.
These are evidence-joining states, not accepted/unimplemented counts. Settings
session selection and the separate configuration ZIP exporters are distinguished
in `evidence/donor-support-file-coverage.md`.

The visible hub has 16 buttons. Roleplay includes Events, AI Responses,
Memories, CHIM Diaries, Books, Soulgaze Gallery, Active Quests,
AI Quest Manager and Background Life. The Adventure Log is the Adventure subtab
of Events (`?section=roleplay&tab=events&view=adventure`); old
`tab=adventure` links redirect there with their arguments. Control Panel's tabs include Database,
the native backup page that replaces the donor's conditional Database Manager. External wiki/social/dashboard destinations
are external links, not chim features.

## Evidence required before acceptance

- Compare donor and branch at 1440, 768 and 390 pixels. Inspect screenshots,
  keyboard access, clipping and horizontal overflow; captures alone are not a pass.
- Verify navigation, direct links, Back, reload and installation subpaths.
- On isolated real CHIM 4 database records, verify global inheritance, profile
  override, revert, reload, untouched fields, failed writes and unsaved edits.
- Exercise destructive operations only on disposable copies, with recovery.
- Record reviewed/tested SHA, exact open draft PR head and public sanitized evidence.

Current source is not deployed. No whole-port parity, provider or in-game
acceptance is claimed by this ledger. The inventory still needs an exhaustive
subordinate dialog/action pass against the full donor source; this table records
known mappings and gaps rather than declaring that pass complete.

## Current audit findings

- Profiles and Rules now have bounded 50-row navigation that preserves the
  current editor and drafts. Profiles retains its selected ID and list offset
  in record links/history; Rules retains temporary deletion recovery. Stored
  profile slots are read independently of the sidebar page. Browser acceptance
  remains open. Rules' profile choices now also page 50 records and pin the
  selected ID outside the current page; registration is unchanged.
- Profile named presets now have a native slice over native profile settings
  (`evidence/profile-settings-presets.md`). Global presets, donor built-in
  presets and runtime default switching still await their decisions. Settings
  portability and Copy to all profiles do not implement those donor actions.
- Model lookup has no supported registry operation in the inspected connector
  wrappers. Provider tests remain separate from readiness; neither action is
  proved by saving a connector or by clone/CSV browser checks.
- Cost Breakdown treats every finite recorded amount as USD and groups it by
  saved request purpose. The pie shows positive group totals. The breakdown
  and overall total also reflect zero and negative amounts.
- Earlier browser evidence applies only to the recorded slice and fixture.
  Latest integrated screenshots, keyboard/width checks, network faults and
  independent review remain unverified. The Windows browser URL-policy gate
  and unavailable Claude quota have not been treated as acceptance.
- The seven merged lanes (#269, #270, #271, #273, #274, #275, #276) each had
  individual browser checks. The follow-up combined browser pass covered 25
  routes at 1440, 768 and 390 pixels with zero page-level horizontal overflow.
  The tab measurements in `evidence/shell-browser.md` describe earlier labels.

These findings do not exhaust the donor action inventory. No unsupported action
has become an accepted exception merely because its prerequisite is absent.

## Player adapter

Player now has dedicated Information, Bio and Voice panels over the existing
guarded editors. Active and explicit playthrough selection are supported.
Legacy name/appearance, diary, statistics and inventory remain gaps. See
[evidence/player.md](evidence/player.md); browser acceptance is still open.

## Oghma adapter

Dedicated catalog/additions lists, supplied article detail and authored entry
creation/editing now use the existing domain API. No catalog or gameplay writes
were added. See [evidence/knowledge.md](evidence/knowledge.md) for validation and
remaining donor actions; browser and full-parity acceptance remain open.

## Profile Rules adapter

Profiles now opens a Rules dialog for the existing exact-match registration API,
including creation/editing and in-dialog deletion recovery under a new ID.
Donor regex/alternatives/name/faction/metadata actions remain unsupported by the
registration contract. See [evidence/profile-rules.md](evidence/profile-rules.md).

## Profile creation adapter

New now performs the donor blank-profile workflow through a deliberate POST.
Import/Clone close and unload handling now protects pending or unknown creates.
Profile deletion now follows the user-selected block-references policy in
#121–122; see `evidence/profile-delete.md`. Direct SQL still retains SET NULL
semantics, and profile recreation is not reassignment recovery. Profile presets
are a separate native store; global presets remain a gap.
See [evidence/profile-create.md](evidence/profile-create.md).

## Control Panel adapter and action audit

The original eight ordinary destinations are now distinct from Configuration.
Server Logs was the default when this adapter landed (the linked evidence
records that state); bare or unknown-tab Control Panel now opens Request Logs,
and Server Logs is reached through its own first-position tab. Request Logs
and Response Queue have dedicated paged tables and payload dialogs.
Cost Breakdown shows the USD total and request-purpose distribution for one
UTC day or ISO week.
Clear Log remains unavailable through its read-only API. The donor's conditional
Database Manager is replaced by Control Panel › Database, which makes, lists, downloads, uploads and restores backups. See
[evidence/control-actions.md](evidence/control-actions.md) for individual actions,
owners and missing contracts. Home/Roleplay and exhaustive full-inventory
acceptance remain unfinished.

## Roleplay Events adapter

The original three groups and ten destinations now have their own Roleplay
route; Events is the default. Its list and detail reads are playthrough-scoped,
with current participant/location labels and the existing game-clock formatter.
Memories, Books, AI Responses and Adventure Log also have scoped read
adapters. Background Life has its own page on the native BGL APIs (roster,
Run now, journal). Four other destinations (CHIM Diaries, Soulgaze Gallery,
Active Quests, AI Quest Manager) show an Unavailable in CHIM 4 panel. Payload search, live monitoring, persisted hide rules,
secondary timestamp ordering and deletion remain unfinished. See
[evidence/roleplay-events.md](evidence/roleplay-events.md).

## Shared shell acceptance carried forward

The released shell handoff required correction/verification of tab font
and wrapping, narrow navigation height, emblem size and real NPC-to-detail
navigation by ID. The integrated shell now matches the measured reference at
1440/768/390 and passed scoped read-only real-record browser checks. See
[evidence/shell-browser.md](evidence/shell-browser.md). Earlier #109 evidence
still applies only to its own head; full NPC and other page parity remain open.

## Home adapter

Home has its own dashboard rather than falling through to NPCs; it is what
bare `/ui/` renders, and the brand menu now marks it as current there. The
seven-widget description below is the adapter as first delivered:
active timeline, recent dialogue, recorded clocks, mode/history and exact event
and reading counts use current read APIs. The word cloud, Detected Mods,
Locations, event-type and request-completion readers were delivered later
(see their rows above). Diaries/audio, relationship history, Skyrim stats and
the other donor counters listed in the Home unavailable panel remain explicit
gaps. See [evidence/home-actions.md](evidence/home-actions.md) for the individual
action map and real browser evidence. This does not complete Home parity.

## Roleplay AI Responses adapter

AI Responses now reads the playthrough-scoped response projection, with bounded
preview pages and fresh prompt, response and HTTP detail dialogs. Generation
and dialogue-request status remain separate. Clean/delete/export, Oghma
provenance and combined LLM/TTS timing remain explicit gaps. Six Roleplay
destinations showed their unported contracts at that point; five do now that
Adventure Log is ported. See
[evidence/roleplay-responses.md](evidence/roleplay-responses.md).

## NPC Biographies reusable storage prerequisite

The approved authored template store now has bounded CRUD, optimistic revisions,
recoverable deletion and previewed atomic create-only imports. This is separate
from the existing one-time CLI importer. Explicit actor/base matching now applies
templates atomically to new NPCs, with durable revision
and field reports. The bundled catalog now has paged read-only detail and reviewed
identity bindings; alphabet filtering runs on the server for both stores. The
dedicated UI now supports browsing, authoring and single-template recovery;
complete native transfer APIs are verified. Native/CSV transfer controls now have
codec and HTTP checks. Previewed atomic bulk deletion/recovery is implemented;
biography Oghma previews now use current saved or draft tags. Transfer, bulk and
Oghma browser acceptance remain pending.
See [evidence/biography-templates.md](evidence/biography-templates.md).

## Profile setting copy prerequisite

The donor's per-setting Copy to all profiles operation now has a bounded,
previewed atomic backend for existing profile-scoped ConfigManager definitions.
Source absence copies inheritance, and other metadata/core fields are preserved.
The dedicated per-setting control now has DOM and HTTP checks; browser acceptance
remains pending. Profile presets are a separate native store; global presets
and runtime default switching are separate contracts awaiting user decisions. See
[evidence/profile-setting-copy.md](evidence/profile-setting-copy.md).

## Roleplay Memories adapter

Memories now has a bounded playthrough/owner/participant-scoped read API with
exact bigint IDs, short list previews and full literal detail. Its dedicated UI
has DOM and HTTP checks; browser acceptance is pending. Donor Edit/Delete/Sync
remain separate memory-owner contracts; generic memory CRUD is not proof of
embedding/cursor reconciliation or recovery.
See [evidence/roleplay-memories.md](evidence/roleplay-memories.md).
