# Assignment rules dialog evidence

Profiles → **Assignment rules** opens a native dialog laid out as a ladder (left) and a rule editor (right).
It replaced the earlier paged list and form. Rules use the existing `/api/v1/edit/npc-profile-rule` API; the
dialog adds the routes listed in `api/v1/editing/README.md` (preview, choices, order, apply-preview, apply).

## What the dialog does

- Left: **While following you → [profile]** edits `profiles.follower_profile_id` through the config API with its
  expected presence and value. Below it, "Rules run once, when you first meet an NPC", then "A new NPC appears",
  each rule as a sentence with "catches N NPCs now", an on/off switch and a ⋯ menu (Duplicate, Move up, Move
  down, Turn off, Delete…), "+ Add a rule", "Otherwise → Global" and **Apply to existing NPCs…**.
- Reorder by drag or by Move up/down. Every reorder goes through `POST /npc-profile-rule/order`, which renumbers
  all rules 10 apart in one transaction and refuses a list that changed since it was read.
- Right, Basic: "When a new [who] appears, give them [profile]" with "Only: Anyone / Women / Men". The Guards and
  Shopkeepers shortcuts come from factions the server has seen (`GET /npc-profile-rule/choices`); a shortcut that
  cannot be resolved on this install is not offered. A rule with a class, a record ID or more than one "who"
  shows an **Exact conditions** pill and a link to Advanced; its profile can still be changed in Basic.
- Right, Advanced: all ten fields (name, profile, race ID, gender, class, mod plugin file, record ID, faction,
  priority, on/off) with plain hints and the tie-break note. Switching modes keeps the open draft.
- Names are made from the sentence unless typed. "Unsaved changes" shows while the draft differs from the saved
  rule; leaving asks first. Validation is inline (no modal); the server checks the same rules again.
- Live preview: "This catches N of the M NPCs you have met", up to eight names, and a warning naming the rules
  above that take some of them.
- No rules: three example cards (Companions, Guards, Shopkeepers) with live counts open a ready rule; a fourth
  starts a blank one. "An NPC no rule matches gets your Global settings."
- Delete asks in a small confirmation; the toast offers Undo, which recreates the rule under a new ID.
- Phones: under 760 px the list and the editor swap with "← All rules"; at 480 px and below the dialog fills the
  screen. No horizontal scroll at 420 px (checked).
- Removed: Previous/Next/Refresh paging (the hard limit is 128 rules, all shown), "Open existing rule editor in
  another tab", the donor regex note and the internal concurrency wording in the header.

## Apply to existing NPCs

Off until the button is pressed. `apply-preview` returns the exact list (NPC, now, gets, rule). Only NPCs without
a profile by default; "Also change NPCs that already have a profile" adds them, with a note that the server
cannot tell a rule-chosen profile from a hand-picked one. Locked NPCs are listed as skipped. The confirmation
shows the count and the list and says "Change N NPCs". `apply` sends each NPC's expected profile and skips
(and reports) NPCs that changed since, are locked, or whose rule now chooses differently. Writes go through
`EntityEditor::changeRecord()`, the NPC save path, in one transaction. At most 500 per run. Undo sends the old
profiles back with the same expected-value guard. The follower profile and per-NPC settings are not touched.

## Validation (codex/assignment-editor-ladder)

- `php -l` on the changed PHP, `node --check` on `profile-rules.js`.
- Throwaway server on the 5433 regress cluster with seeded NPCs, actors, factions and profiles: real HTTP calls
  to every new route (success, validation errors, stale order, changed-since-preview, locked skip, oversized
  batch, wrong origin and missing marker, query options, wrong method).
- Headless Chrome click-through at 1440 and 420 px: example card, sentence editing, Advanced and back without
  data loss, reorder by menu and drag, disable, duplicate, delete with confirmation, follower row, preview, apply
  with confirmation, undo. Screenshots are attached to the pull request.
- Not checked: the game itself, real installs with thousands of NPCs (only the 50,000 cap and the count query
  shape), and screen readers.
