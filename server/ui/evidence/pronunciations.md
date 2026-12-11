# Pronunciations donor action map

The dedicated global editor and pure catalog/text-preview adapter are implemented;
see `pronunciations-editor.md` for controls, recovery and validation. The 1159-row
candidate inventory includes 16 control/link candidates in
`ui/tmpl/tts_pronunciations.php`, under the pinned donor's TTS Studio destination.
That file was absent from the previous destination-level ledger. Candidate
counts are not proof that every rendered action in the entire donor is covered.

## Action mapping

| Donor action | Native contract / remaining work |
| --- | --- |
| Add custom term/spoken spelling; edit; enable/disable; delete | Dedicated rows edit the global source/spoken/enabled list and save through guarded config PATCH. Native validation/consumer remain authoritative. Source matching is normalized; there are no persisted pronunciation row IDs. |
| Filter/clear custom and built-in term lists | Implemented local filtering over the bounded native 256 configured rules and 48 built-ins. Filtering never removes hidden rows from the saved draft. |
| Edit built-in spoken spelling; disable/delete built-in | Configured same-source entries override defaults; disabled same-source entries suppress individual defaults. Removing that override restores the original default when defaults are on. Physical deletion of a built-in constant has no native contract and must not be implied. |
| Master built-in defaults | `tts.pronunciation.defaults` is a global boolean. It is independent of the configured-rule list; two key saves are not one atomic operation. |
| NPC-name/race/Oghma-tag access fields | Donor template lines 176–190 and 301–317. Native rules accept only source/spoken/enabled, and both settings are global-only. Reject incompatible imports rather than drop their access fields or broaden a scoped rule to every NPC. Human runtime-scope choice is pending. |
| Choose preview connector/voice and play/stop | Existing TTS Studio audition accepts connector/voice/text under LocalAccess plus its request marker. It uses saved global rules through TTSWrapper; explicit provider calls may cost money. Preserve this existing action and do not call it during page load or audit. Unsaved/scoped-rule audition is a separate missing contract. |
| Preview rewritten text without audio | Implemented dedicated draft preview through `GET /edit/pronunciations` and `POST /edit/pronunciations/preview`, using `PronunciationDictionary::fromRules(...)->apply(...)`. No JavaScript matching implementation. |

## Exact native boundary

- `lib/PronunciationDictionary.php`: 48 built-ins; maximum 256 configured rules,
  120 source characters, 240 spoken characters and 65536 input/output text bytes.
  Whole-word, Unicode-aware matching is case-insensitive, longest-match first,
  noncascading and literal on replacement. Apostrophe forms and whitespace runs
  normalize. Duplicate normalized sources and unknown object keys are refused.
- `managers/ConfigManager/ConfigManager.php`: both settings are global-only;
  rules use the pronunciation schema and native normalizer. The schema is in the
  config entity catalog; effective value/source are in `/edit/config`.
- `ui/assets/settings.js`: Global Settings already exposes array JSON and the
  boolean, with `{present,value,expected:{present,value}}` one-key writes. A new
  dedicated editor must preserve inherit/default state and stale-write refusal,
  draft recovery, unknown-outcome handling and unchanged-write suppression.
- `drivers/tts/TTSWrapper.php`: pronunciation precedes the existing text hook and
  applies once; caller text/subtitles/history remain written as supplied. Cache
  identity follows the effective provider request. Preserve this runtime owner.
- `api/v1/tts/studio.php` and `managers/TtsStudio/TtsStudio.php`: existing saved
  voice/connector audition remains the supported audio path, with its access,
  voice support, size, cleanup and explicit-call boundaries.

## Verification and pending choice

Twelve pure native probes passed for built-in count/limits, defaults on/off,
same-source override/suppression, whole words, noncascading replacements,
normalization, duplicate rejection and explicit refusal of all three donor access
keys. Six read-only HTTP requests at root, `/chevo` and nested mounts verified
the real config catalog schema and value/source shape. Evidence stores metadata
without rule contents at `artifacts/chevo-web-pronunciation-action-map` in CHIM.
No persistent setting, TTS provider, sample, cache or audio was changed.

The user was asked whether to build the native global editor and preserve
runtime ownership, or plan scoped pronunciation support with its owner. Saved
global-rule audition is already supported; the missing audition case is a draft
or scoped rule. No answer is assumed, and no scope/consumer change is made here.
The independent global editor follow-up is implemented without changing that
runtime scope. Independent review and real-browser acceptance remain open. This
audit does not replace the full donor action-by-action pass.

## Pure catalog and preview adapter

The catalog contains the dictionary's fixed 48 built-ins and native limits. It
does not expose private configuration. Preview accepts exactly rules/defaults/
text, validates strict types and UTF-8/65536 input bytes, then delegates all rule
normalization and matching to the existing native class. Per-rule scope keys are
rejected by that normalizer, never dropped or broadened. Defaults is explicit;
no saved rule or setting is inferred. The response is only output text and a
changed boolean. Both endpoints refuse query options and use no-store.

The native fallback policy is retained: if expanded output would exceed the
limit, the original input is returned with changed:false. The editor must explain
that unchanged output is not proof that no rule matched. Neither persistence
nor TTS execution is changed. There is no preview polling or provider call.
This supplies an independent global UI prerequisite while the runtime-scope
decision stays pending; it does not assume authorization for scoped semantics.

Controller artifacts: `artifacts/chevo-web-pronunciation-preview` in CHIM.

- 82 pure checks include all 48 built-in field-by-field comparisons, native
  limits, defaults on/off, same-source override/suppression, Unicode words and
  character limits, longest matching, whitespace/apostrophe normalization,
  literal/noncascading replacement, exact byte boundary, output overflow,
  256 rules and refusals for excess, duplicate, malformed and scoped rules.
- 48 HTTP checks cover root, /chevo and nested mounts; catalog and explicit
  draft preview, malformed JSON/body/query/path/method refusals, input/request
  size bounds, strict JSON array shape (including empty/numeric-keyed object
  refusal) and output fallback. A digest comparison of the complete config
  response before/after is unchanged; private values are not saved in evidence.
- Existing `TTSWrapperPronunciationTest` passes one test and 13 assertions using
  its fake transport, temporary caches and in-memory database. This is not a
  live provider, heard-audio or native-game test. Both changed PHP files lint;
  diff checks pass. No repository tests or dependencies added.

The authorized Codex fallback remains in use while Claude quota is unavailable.
The subsequent editor follow-up supplies row/default controls, draft recovery
and preview presentation. Independent review and browser acceptance remain open.
No merge or production deployment.
