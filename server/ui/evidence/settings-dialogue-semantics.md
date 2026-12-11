# Dialogue, language and translation settings

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Native source: stack through `263a22233ed049a1c1638ce2e76f02d3c8823690`;
fetched target `3a810f24c20d745774271be85e75f4a095bc5e44`.
This traces 26 editor rows: seven global Prompt & Rechat, five profile LLM,
three profile Rechat and eleven global Translation selections.

[`donor-dialogue-setting-semantics.csv`](donor-dialogue-setting-semantics.csv)
uses the pinned manifest's scope/section/source/line identity and a readable
control label. Exact donor field names remain in `donor-settings-editor-fields.csv`;
the identity join checked every selected row. No donor transfer support is added.

## Native counterparts are deliberately narrower

- Shared prompt head: native `dialogue.roleplay_guidance` adds escaped authored
  guidance with global/profile replacement. It is separate from fixed roleplay
  templates and NPC-only prompt head. It does not establish donor inheritance,
  mood instructions or prompt-head formatting parity.
- Compact history: native `context.history_mode` selects `standard` or `compact`.
  The donor boolean has a different type, and the history producers differ.
  No automatic boolean-to-enum transfer is implemented.
- Rechat: donor `tight`, `conversational`, `group` and `random` choose responders.
  Native `llm.conversation_mode` chooses `standard`, `fast`, `powerful` or
  `experimental` profile slots. These controls cannot be substituted. The donor
  turn-count, chance, strict-reply and actions flags require the Rechat owner's
  explicit contract rather than aliases to history limits or companion comments.
- Reply language: native `dialogue.reply_language` defaults to `auto` and accepts
  `en/de/es/fr/ja`. The donor declares Japanese as `jp`. A mapped language choice
  still supplies model instructions, not post-generation translation or a
  provider-specific response-language toggle.
- Reply length: native `dialogue.reply_word_target` accepts 0–200 and asks for
  approximately that many spoken words. Zero adds no target instruction. The
  broader donor word-limit field is not a lossless alias or hard native limit.
- Randomizer/fallback and relationship-update chance: no corresponding accepted
  configuration controls are established. Explicit native mode selection,
  stored inactive fallback references and acknowledged relationship evaluation
  retain their own semantics and owners.

PR #175 is now merged into the fetched target, verified on 2026-11-14. Its
speech-only Rechat response contract is not permission to add donor action
controls or change responder selection. The published UI stack has not integrated
those target commits; `target-composition.md` records separate compatibility
checks. The older authoring audit is updated to distinguish that current state
from its historical draft/source snapshot.

## CHIM 4 Prompt & Rechat parity (2026-11-23)

Donor: HerikaServer `origin/unstable` `47eaae92`, `lib/core/prisma_settings_catalog.php`
lines 11–27 and 72. Each field is traced to its donor consumer and a native owner.

- `PROMPT_HEAD`: existing native `dialogue.roleplay_guidance` (Prompt & Rechat >
  Dialogue). The donor raw system head is not copied; native shape and data stay.
- `COMPACT_CHAT_ENABLED`: existing native `context.history_mode` (Context & Knowledge >
  History and event context). The native default stays `standard`, not the donor `true`.
- `EMOTEMOODS`: new `dialogue.emotions`, a list of words for global, profile or NPC.
  When set, it adds one reply-preference line. It changes the prompt only, like the donor
  `setResponseTemplate()`. The donor default list and alias expansion are not copied.
- `RECHAT_MODE`: new global `dialogue.rechat.mode`. The default `game` keeps the
  request's mode. It is applied only to an exchange the game opened. It never creates
  an audience or roster. Group follows donor `chimResolveServerSideRechatTarget()`
  bystander-first order. Random is rolled once per exchange, not per two-minute group.
- `ENFORCE_STRICT_RECHAT_RESPONSE`: new global `dialogue.rechat.strict_reply`, off.
  It covers follow-ups only. The donor's directed-player branch
  (`chimGetStrictDirectedPlayerListenerName()`) is not ported.
- `RELATIONSHIP_UPDATE_CHANCE`: new global `relationships.update_chance`. It defaults
  to 100, not the donor 50, so current admission is unchanged. The gate is at
  acknowledged-exchange admission, which is deterministic per grant and exchange.
- `PROMPT_HEAD_MARKDOWN_ENABLED`: global `dialogue.compact_prompt_info` (off).
  Generated outer information sections use Markdown headings. Authored text
  stays escaped and quoted within its section. Nested structured data keeps
  its tags and managed templates keep their text.
- `END_CONVERSATION_COOLDOWN`: no native counterpart. The former global
  `dialogue.rechat.end_conversation_cooldown` is retired, as are the Rechat
  JEV next-speaker keys `dialogue.rechat.jev_decision` and
  `dialogue.rechat.jev_connector_id`. Settings has no row for them, and
  Settings import skips them as retired settings.

## Translation needs a distinct runtime contract

The donor translation class gates NPC subtitles, NPC audio and saved translated
text separately from player audio and saved player text. The player-TTS marker
selects the player path and excludes the NPC path. Saving player translation
requires player-audio translation, not merely a saved-text flag.

The eleven controls also include service selection, endpoint and separate NPC/
player source and target languages. No corresponding native post-generation
transport/persistence contract is established in the traced configuration and
dialogue paths. Native reply language asks the model how to speak; PlayerRespeech
uses authored background to restyle player voice text. Neither proves subtitle,
audio or original/translated saved-text equivalence.

A user choice is pending between retaining explicit translation-owner blockers
and preparing a separate backend plan. Such a plan needs original/translated
provenance, subtitle/audio/save ordering, player/NPC scope, service access/cost,
failure behavior and persistence ownership. No service, rewrite of saved dialogue
or new provider call is introduced here.

## Verification and limits

On 2026-11-14, 24 checks passed against the exact extracted donor responder-mode
helper, donor translation boolean gates and current native validation/instructions.
They cover the four disjoint mode choices, accepted/rejected language codes,
automatic/zero guidance, approximate 200-word instruction, rejected 201-word
target and NPC/player/disabled translation gates. Only pure gates were invoked;
translation, transport, conversion and shell-command methods were not called.
Source hashes are retained in `chevo-web-dialogue-setting-semantics/results.json`;
`identity-results.json` records all 26 exact manifest joins. Both are local
controller artifacts outside Git. Whitespace checks passed.
The disjoint coverage reconciliation retains all 156 editor identities: 105
now have bounded semantic/profile-column traces, and 51 still require consumer
tracing. `coverage-results.json` retains that remainder; 105 is not an accepted
feature count or proof of functional equivalence.

This is contract evidence, not implemented dialogue/translation parity, browser
acceptance or independent review. Authorized Codex fallback applies under the
reported worker usage limit. No database, provider, worker, game/rig, deployment
or merge operation occurred. Other untraced settings and existing owner decisions
remain open.
