# Filter candidates and speech-preview APIs

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/api/filter_candidates.php`, `npc_voice_filter_preview.php` and
`tts_pronunciation_preview.php`. No speech provider or real runtime data was used.

## Candidate suggestions

The candidate reader supports magic, location, item and event-type filters. It
starts with the global newest 5000 legacy event rows, then filters/parses types,
aggregates display names and sorts by count/name. Its counts are occurrences in
that sample, not complete history or unique native object totals. Name parsers
and case/whitespace grouping do not supply stable actor/item/location identities.
It has no explicit playthrough argument or authored filter mutation in this API.

Native filter consumers and observation vocabulary need their own bounded
identity/scope contract. A native type aggregate or location catalog alone does
not reproduce these legacy narrative parsers or make their filter meanings equal.
Existing event-filter/context-option decisions remain separate.

## Speech auditions

Both preview handlers accept POST, use a per-session recent-request window and
invoke real legacy speech generation. NPC voice-filter preview permits a chosen
connector or assigned-profile connector, voice ID and filter preset, using a
fixed sample sentence. It returns a soundcache URL without persisting the chosen
NPC voice/filter. Its preset override is cleared afterward.

Pronunciation preview takes connector, installed voice and supplied text up to
240 characters. It explicitly bypasses pronunciation rewriting during synthesis.
The handler does not accept/persist a rule set. Its cache URL is not a native
private preview stream or proof of unsaved-rule scope semantics. Request limits
are 20/minute for voice filters and 30/minute for pronunciation; invalid requests
consume attempts because bookkeeping precedes field validation. Neither is a
global provider concurrency or cost bound.

Native `VoicePreview` already supports saved NPC routing plus an auditioned filter,
and TTS Studio supports a chosen connector/game voice. It uses temporary preview
audio with cleanup and applies saved shared pronunciation through TTSWrapper.
These remain supported native actions, not generic equivalents for raw legacy
voice IDs, legacy presets or a rewrite-bypassed draft pronunciation audition.
The existing pronunciation-scope/unsaved-audition contract is still unresolved;
see `pronunciations.md`. No persisted rule scope is broadened by this audit.

## Bounded evidence

Five pure/extracted groups passed:

- Whitespace/case grouping keeps first display label/sample and counts occurrences.
- Magic/item parsers extract names from legacy narrative text.
- Type filtering follows the global 5000-row window in the generated query.
- Each preview's session expression drops entries exactly 60 seconds old and
  nonnumeric entries, while retaining newer timestamps (two groups).

Fake database inputs and local session-array fixtures were used; no SQL, real
session, audio, file/cache write or provider request ran. External
`chevo-web-preview-filter-contract` retains three pinned hashes and
`pure-results.json`. Full provider/cleanup/stop behavior, heard-audio proof,
independent review and native/browser acceptance remain open. No merge or deploy.
