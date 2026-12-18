# NPC editor categories and field boundaries

Pinned donor `ui/core/npc_master.php` at
`748f62d48dfcc9519320bcfd9a585cb1cc23a4ab` defines seven editor tabs at lines
2176–2182 and groups its controls in `fieldSections`/`initNpcEditorTabs`.
The native form now has those seven categories. This delivers organization of
existing native fields; it does not accept all donor fields/actions as ported.

## Field and action mapping

| Category | Native editor delivery / remaining donor boundary |
| --- | --- |
| General | NPC name, assigned profile, recorded lock/favorite flags, base description, Oghma tags, voice ID/filter, dynamic flag and prompt head. Existing native settings and voice preview appear separately after the record form. A lazy profile name picker is delivered in `npc-assigned-profile-picker.md`. `npc-prompt-head.md` verifies that inherited head/Copy Current have no native equivalent; the NPC-only field now explains that distinction. |
| General actor data | Donor gender/race/refid are not columns of the native NPC row: `AbstractNpcActor` stores gender/race and plugin/reference/base identity. Those require an explicit actor selection and registration-aware contract. Base description is never submitted as a stable base/plugin identity. No actor mapping is invented here. |
| General memory/diary/greeting controls | Native settings remain under their own inherited/override contracts. Donor middle-term, individual-memory, auto-diary/wait and greeting checkboxes cannot be copied by assuming equivalent semantics. Named mapping/acceptance remains open. |
| Roleplay | Core, background, appearance, personality, occupation and speech style retain native editors. `npc-structured-goals.md` adds native goal rows, explicit legacy replacement and draft recovery; free-text editing/Background Life semantics remain incompatible. Retired skills stay out of editing; expertise belongs in background. Existing separate Custom guidance is retained. Appearance-from-picture and AI profile generation lack verified picture/provider/transaction contracts. |
| Relationships | Legacy text remains editable with an explicit distinction from directed settings. Saved NPCs now embed the existing native pair editor after an explicit verified playthrough choice, starting with the current NPC as source. Pair and NPC drafts remain separate; the Playthroughs link remains. Bulk build, latest-summary presentation, change history and full donor field parity remain separate; see `npc-directed-relationships.md`. |
| Info | Existing remaining fields, including keys/times, emotes, metadata/extended data and extension-owned data, stay visible under their metadata permissions. Unknown future fields also fall here rather than disappearing. Metadata retains its revision expectation. |
| Actions | Visit, Teleport and Return run in the game through POST `/api/v1/npc-travel` and the `npc.travel` game call, for the load the page was opened on and the NPC's one canonical actor (as the live Info read). Only the game's echoed outcome counts; an unconfirmed move is never retried. Do not substitute a stored location or generic event POST. Say a line goes through POST `/api/v1/npc-say` as `plugin.say`; a line the game took is recorded as the NPC's spoken dialogue to the player in the event log. |
| Background Life | Enrollment, auto actions, letters, tracking, requests and Set Thought are explicitly unavailable here. Structured goals/JSON metadata do not supply the scheduler, delivery or owner contracts. |
| History | Profile-version browsing/restore and AI evolution reports are explicitly unavailable here. Native gameplay save snapshots are not a donor profile-version archive; do not expose restore through raw history-row CRUD. |

The donor header's export/import/reset, diary, profile versions and AI generation
are still separate action contracts. Picture selection remains blocked on asset
catalog/assignment/serving ownership: current native cards use the fixed
`npc-default.png`; no portrait renderer or gallery API was found in the audited
native UI/entity/API sources. This is source evidence, not a claim about all
external assets or unpublished owner work. Lock/deletion semantics remain as
verified in `npc-lock-delete.md`.

## Preserved form behavior

`npc-editor.js` moves existing labels/controls into sections of the same record
form. It does not clone/recreate inputs or disable hidden fields. The original
action footer remains outside the tab panels. Native settings and voice preview
keep separate forms outside the record form, grouped after it and associated with
General through aria-controls. Existing changed-field submission, Custom/filter
handling, metadata revision and dirty/unload behavior remain authoritative.

The tabs provide selected/controls/labelledby roles, roving tabindex, arrows with
wrap and Home/End. Only the selected tab name is remembered in local storage;
storage denial falls back to General. Required-field validation and JSON parse
errors reveal their field's category. Detached controls cannot change a new
view's selection or focus. Read-only/Create forms retain their native permissions
and required fields. Switching tabs issues no reads or writes.

## Evidence and gates

Controller artifacts: `artifacts/chim-web-npc-editor-tabs` in CHIM.

- 49 full-client simulated DOM scenarios pass: the previous 36 list/filter/
  order/Favorite/pager cases plus 13 editor groups. They check all seven tabs,
  field completeness, unknown fields, single/separate forms, cross-tab drafts,
  keyboard/focus state, remembered tab, validation recovery, exact changed-field
  and metadata-expected payloads, unchanged/concurrently changed fields,
  read-only/Create modes, detached controls and a voice-preview stub retaining
  its exact filter control and separate form. Forms/focus/native-invalid are
  simulated; the harness accounts for its textarea entity/tabindex differences.
- Two actual full-client DOM-to-HTTP writes use native metadata/record/settings
  reads in a unique owned PostgreSQL schema: change personality from Roleplay,
  save while viewing Info, reopen, then restore the original text. A unique
  fixture read precedes every write. Both payloads contain only personality.
  Four fixture checks confirm identity, complete owned NPC restoration,
  unchanged owned profile fields and unchanged shared NPC fields. The owned
  server is stopped and schema dropped; the port has no listener afterward.
- 18 root/nested HTTP checks verify module dependency order, exact scripts/CSS
  and native card reads. Both changed scripts pass syntax checks; changed PHP
  lints and diff checks pass. No repository tests or dependencies added.

Claude quota remains unavailable; authorized Codex fallback used. Independent
review and actual browser widths, tab keyboard/validation focus, storage, Back/
reload and unsaved navigation remain open under the Windows URL-policy gate.
No provider call, production deployment, merge, native-game or full NPC parity
claim. The candidate inventory still needs a complete accepted action pass.
