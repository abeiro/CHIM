# S57 same-character voiced narration

This paired source slice supports `character_voice` with one whole WAV. It is
qualified offline with synthetic providers, native adapters and disposable data.
It has not been deployed or verified in Skyrim. Mode controls were kept disabled for S57; their later activation is recorded in
[S58](s58-character-voice-controls.md).

## Request and reply

Single-mode native requests and browser test chat can request
`presentation_format: "narration_voice_v1"`. This declares support for ordered
role-tagged text and a whole WAV containing both dialogue and descriptive asides.
There is still one model request, one accepted character voice and one TTS request.
The existing limit is 1–8 segments and 400 total characters including separators.

`reply.text` (browser `reply_text`) stays the dialogue-only projection. The ordered
manifest is `reply.segments` (browser `reply_segments`). A voiced-narration audio
descriptor has `content: "ordered_segments"`. Both clients refuse mixed audio
without that explicit descriptor, a valid manifest and the matching effective
format. Native progressive and ordinary speech readers reject ordered content.

The effective format follows the accepted settings:

| Request and frozen setting | Effective result |
| --- | --- |
| New capability, character voice and speech enabled | Same-character whole-WAV narration |
| New capability, missing character voice or speech disabled | `narration_text_v1`; asides stay unvoiced |
| New capability, text-only mode | Existing text-only narration |
| Old/omitted capability with character-voice mode | Existing plain dialogue; no mixed audio |
| Off or unavailable default narrator | Existing plain dialogue |
| New narration capability plus progressive speech | Request refused |

Missing voice follows the existing dialogue voice rules. A configured voice
mismatch, provider failure or invalid response fails the turn; it does not select
another narrator. Frozen voice data is never exposed in the public descriptor.

## Durable binding and delivery

Migration `Version20261023000006` adds `audio_content` (legacy default `dialogue`)
and a private `audio_plan` to native speeches and browser turns. Ordered plans
contain the exact synthesis text, frozen `{engine, voice_id}` and ordered
`{kind, text}` manifest. Publication recomputes them while holding the existing
turn locks. Reply/history and audio reads recheck the same binding. A digest alone
is insufficient; even an equal-text role swap is refused. The native immutable
audio trigger covers the new fields. Browser publication retains its one-shot
claim comparison, and Clear scrubs the plan and role manifest together.

Native playback uses the existing single speech ID and original ownership/load/
turn fences. Only a confirmed whole-WAV spoken receipt grants delivery. Interrupted
or unknown playback cannot release the turn's action or make it a learning/diary
source. Duplicate hints and receipts do not repeat synthesis or execution.
Browser generated-dialogue eligibility keeps its existing policy; it is not a
claim that audio was heard. Every source projection excludes descriptive asides.

## Offline evidence and limits

Focused checks cover plan/role tampering, frozen voice changes after acceptance,
capability negotiation, native and browser publication/audio ownership, clear and
in-flight cancellation, source and diary privacy, old/plain/text-only behavior,
progressive regressions, and actual relay composition with compiled native code.
The browser displayed and reloaded the manifest and completed a synthetic 0.6 s
WAV without a media error; desktop and 390 px layouts were inspected.

The Release x64 build has input diagnostics disabled. No real provider calls,
installed settings changes, laptop actions, deployment or publication occurred.
Default narrator/persona selection, per-segment voice, progressive narration,
human-heard fidelity and live game behavior remain outside this qualification.
