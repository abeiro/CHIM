# NPC Prompt Head and Copy Current boundary

Audit: donor `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`, native parent
`d5667d45aeaae62b20fcaa7671a454279a043425`. The editor now explains the native
behavior beside Prompt head and links to separate shared-guidance settings.
It does not add Copy Current or change prompt generation.

## Donor action

`ui/core/npc_master.php`, lines 3311–3340, presents Prompt Head Override and
Copy Current. Its help promises that an empty NPC value inherits from the
selected profile or Global Settings. The button takes the current profile-select
value, copies that profile's inherited head (or the global head) into the NPC
textarea and dispatches input; it does not itself persist the draft.

The source lookup uses profile metadata `PROMPT_HEAD`, falling back to global
`PROMPT_HEAD` when the profile text is empty. It does not copy an arbitrary
native profile.prompt column. This audit observes donor source, not donor runtime.

## Current native path

- `AbstractNpc::getProfileTexts()` returns the NPC's prompt_head directly.
- `CharacterManager::profile()` forwards those texts plus dynamic state.
- `ContextManager::buildSections()` passes that character profile into context.
- `PromptManager::character()` escapes a supplied string head and places it at
  the start of the character section. It does not resolve a profile/global head.
- Native `AbstractProfile` has a prompt column, but that column and legacy
  metadata.PROMPT_HEAD are not inherited as the NPC head by this path.
- `ConfigManager` has no PROMPT_HEAD/prompt_head/dialogue.prompt_head setting.
  Its supported `dialogue.roleplay_guidance` has global/profile scope: a profile
  override replaces global text, with blank suppressing it. The dialogue endpoint
  resolves it separately and the renderer uses a shared_roleplay_guidance section.

Consequently, copying profile.prompt or shared guidance into an NPC head would
invent an inheritance model and can duplicate/move instructions. Native hooks
may customize context; no claim is made about arbitrary extensions or unpublished
owner changes. No renderer, context/config manager, dialogue endpoint or worker
is changed by this UI slice.

## Owner decision and implementation boundary

The user was asked whether to keep Copy Current blocked and preserve this model,
or plan an inheritance contract with the prompt owner. That choice is pending.
The editor's hint and existing NPC-only field do not assume an answer. Shared
guidance is exposed as its actual separate setting, not relabeled as inherited
Prompt Head.

An owner-backed donor port would need explicit source precedence, null/blank
semantics, selected-draft vs saved profile identity, and the relationship to
shared guidance/character placement. The runtime consumer and the editor must
agree before offering inherited-value preview or copying. Any async copy must
protect the current profile and edited textarea; it should remain a draft action
until the existing Save. Do not implement a UI-only inheritance algorithm.

Active owner PR #175 at `e60ab82e7365a7567010be06ead425e1c67c9414` changes Rechat
and ordinary-turn prompt construction. Its refreshed diff does not supply prompt-head inheritance.
Those runtime paths remain with that owner; no owner message was sent.

## Verification

Controller artifacts: `artifacts/chevo-web-npc-prompt-head-contract` in CHIM.

- 36 native checks use a uniquely owned PostgreSQL schema and the actual
  character reader, config explanation and prompt renderer. Five cases cover
  two assigned profiles, unassigned default, null/blank and explicit NPC heads.
  Distinct profile.prompt and donor metadata.PROMPT_HEAD sentinels never become
  the NPC head. Own text is retained and escaped inside character; configured
  shared guidance remains a separate section. Unknown global head keys refuse.
  All owned NPC/profile/config rows remain unchanged after reads/render; shared
  rows are unchanged and the schema is dropped.
- This probe does not execute the complete dialogue/context endpoint, call an
  LLM, test arbitrary hooks, accept the owner's PR or prove in-game rendering.
- 62 simulated full-client DOM scenarios pass (previous 61 plus hint/link/value/
  no-request verification). The help is under General, preserves the existing
  textarea and adds no enabled Copy Current control. Events/forms are simulated.
- Fifteen root/nested HTTP checks verify routes, exact module, native head-field
  shape, refusal of the donor global key and the separate guidance schema. Private
  texts are not stored in HTTP evidence. Script syntax and diff checks pass.

Claude quota was unavailable; authorized Codex fallback used. Independent review
and real-browser help/link layout, keyboard, dirty-navigation and reload acceptance
remain open under the recorded URL-policy gate. No repository tests/dependencies,
production deployment, merge, provider request or native-game claim.
