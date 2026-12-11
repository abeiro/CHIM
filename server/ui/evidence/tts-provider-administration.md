# TTS Studio provider administration boundary

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/xtts_clone.php`. Its 88 original source candidates are not 88 unique voice
operations. This is a targeted handler/driver contract audit, not complete
classification or browser acceptance of that page.

## Supported native operations and driver limits

Native Studio already offers the local sample library, sample playback,
guarded upload/replacement and explicit audition. Its three route families are
tts/studio (GET), tts/studio/sample (GET/POST) and tts/studio/audition (POST).
Preserve LocalAccess, same-origin/request-header checks, body limits, the
sample lock and expected SHA-256 replacement guard. Reads contact no provider;
audition is a separate deliberate operation that may cost money.

`TTSWrapper` has cloneVoice/listVoices methods, but interface presence is not
support in every driver:

| Native driver | cloneVoice / listVoices |
| --- | --- |
| Inworld | Implements both. Clone validates name/WAV/size/workspace and returns the provider-assigned identity. Listing follows bounded provider pages. Neither is exposed by a Studio administration route. |
| Cartesia | Both explicitly throw unsupported-operation exceptions; voice creation belongs to the provider account. |
| ElevenLabs | Both explicitly throw unsupported-operation exceptions; voice creation belongs to the provider account. |
| Chatterbox | Both explicitly throw unsupported-operation exceptions; service-side preparation is separate. |
| XTTS FastAPI | Both explicitly throw unsupported-operation exceptions; service speakers are prepared separately. |
| PocketTTS | Both explicitly throw unsupported-operation exceptions. Sample-based synthesis does not imply a verified clone/list endpoint. |
| OmniVoice | Both explicitly throw unsupported-operation exceptions. The driver never uploads/prepares/deletes/reloads voices or switches the active language library. |

This is a source capability matrix, not live provider availability, account
permissions, pricing or game acceptance. Other extension drivers are not
assumed to share these capabilities.

## Remaining donor operations

| Donor workflow | Required native contract / distinction |
| --- | --- |
| Provider tabs and speaker/library status | Donor caches provider speaker lists and detects compatible endpoints/language libraries. Native local sample presence is not provider enrollment or current remote availability. Needs an explicit bounded provider-status operation and connector/workspace identity. |
| Sync/resync one voice and batch processing | Donor can upload local samples and create/update provider mappings. Native sample upload only changes the local cache; automatic remote upload must not be inferred from that success. Needs previewed identity/mapping, bounded batch work, explicit remote-effect/cost confirmation and unknown-outcome reconciliation. |
| Unsync/delete provider voice | Donor provider-specific handlers distinguish cached mappings from remote deletion; local-compatible servers also have a /voices deletion path. Native Studio has no remote-delete or local-sample-delete contract. Do not collapse cache removal, mapping removal and permanent remote deletion into one button. |
| Clear provider cache | Donor clears provider-specific speaker/mapping state. It is not deletion of every native voice sample or general generated-audio cache. Needs owned cache scope and refresh/recovery semantics. |
| Voice tests | Donor test handlers may synchronize samples before synthesis. Native audition does not claim that exact preparation flow, and a successful WAV response does not prove heard audio or the intended in-game voice. |
| Editable race/gender fallbacks | Donor saves fallback overrides. Native NpcVoiceFallback explicitly carries the supplied fallback table without editable core_tts_fallback overrides. Needs authored override storage, typed identity and actual resolution/consumption before adding Save. |
| Pronunciations | Delivered native global editing/preview remains separate; NPC/race/Oghma scope is still a pending decision in pronunciations.md. This audit adds no alternative pronunciation store. |

The user was asked whether unsupported administration should remain TTS-owner
blockers or also receive a separate plan. No answer is assumed. A plan must
preserve connector/key access, sample provenance and exact provider/workspace/
language identities, define supported operations per driver, bound work,
guard mapping updates and settle remote deletion/recovery and uncertain
outcomes. No owner message or live provider request has been sent.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-tts-provider-administration` in CHIM.
Existing Inworld clone/refusal/list tests pass: six tests, 14 assertions with
FakeTtsTransport. Tested driver/test hashes match this worktree. These prove
existing backend behavior under fixtures, not new Studio endpoints or real
provider cloning/listing. An initial shell-regex invocation failed and was
stopped; separate successful Clone and ListVoices runs provide the result.

Six GET-only root/nested checks confirm the local Studio library and absent
provider-voice administration catalog. No sample bytes or private values are
retained. Donor handlers were source-inspected, not executed/data-replayed.
No product code, tests/dependencies, provider calls, worker, production
deployment, merge, browser or native-game acceptance changes.
