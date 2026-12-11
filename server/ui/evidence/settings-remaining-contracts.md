# Remaining settings contract assessments

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Native stack: `f0fcfa43c2d2da370a52038861164d5b06814874`;
fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.
This assesses the 51 rows left by the previous settings coverage reconciliation.
It does not implement missing consumers or establish full semantic equivalence.

[`donor-remaining-setting-contracts.csv`](donor-remaining-setting-contracts.csv)
retains all 51 exact scope/section/field/source/line identities. Nine have related
native settings with explicit incompatibilities; 42 retain an unverified owner
contract. All 156 editor rows now have a bounded assessment or prior trace.
That closes row accounting, not field acceptance. Some donor declarations still
need exact active-consumer proof; their presence in a catalog is not that proof.

## Native contracts that cannot be substituted

- Player speech: native `player.respeech` is global, default false, and requires
  Player TTS. Its model route can inherit Characters & World. Related donor
  flags/defaults and connector IDs need explicit transformation/identity mapping.
- Relationship evaluation: `RelationshipWorkState::connector()` chooses
  Characters & World, then the default background model. A dedicated donor
  relationship connector cannot be reproduced by changing that shared route
  without affecting other work. Directed authoring and qualified acknowledged
  evaluation remain separate from a legacy master enable flag.
- Other task connectors: declaring a connector or reserved Decisions route does
  not supply scene classification, profile autofill, a director or Background
  Life. Independent task-enabled flags cannot be represented losslessly by
  clearing a shared connector. Existing owner-plan decisions remain pending.
- Books: native `book.passages_before_comment` accepts 1–10, default 3, captured
  at reading start/resume. It counts passages before comments. The donor's line
  batch and reading-voice flag are different contracts; comments-enabled is not
  a reading-audio enable switch.
- Dialogue history: native `context.max_events` accepts 1–200; donor history
  count declares 0–200. Native eligibility, pending lines, token budget and the
  target's recency selection are separate from an integer cap. Zero cannot be
  silently transferred into the native setting.
- Follower comments: native enabled/chance controls concern post-combat follower
  comments. Donor level-up/bleedout selections, bored events, combat-bark timing
  and quest comments require their own producers. A matching 0–100 range does
  not make these events interchangeable.

## Context filters and capture ownership

Donor `EVENT_TYPE_FILTER` is a comma-separated runtime prompt-history exclusion
list. Its pure helper trims/lowercases entries and reclassifies marked `chat`
rows as `chat_background` before filtering. It is distinct from the saved Event
Log display exclusions audited in `event-log-filter-contract.md`. Native typed
history switches and `ambient_dialogue` names are not automatic donor aliases.

Native location/time fields do not supply the donor optional history timestamp
subdividers. Disabling all location history is not a location-name blacklist;
ordinary history or inventory visibility is not a magic/item blacklist. Capture
thresholds and detection switches also belong to producers, not read filters.
Described-only ground/inventory policies, ambient combat suppression,
transformation/power detection, pickup-value logging and reanimation tracking
remain explicit boundaries in the CSV. Clear Reanimation's separate destructive
owner decision remains unchanged.

## Registration, generation, Diaries and quests

`NpcRegistrar`/`NpcManagementPolicy` own activation and registration; reusable
biography templates are separate from automatic model-authored regeneration.
A stored `dynamic_profile` flag does not prove the donor update trigger, field
selection, history window or preserve-Custom policy. Current lock protection is
also narrower than donor promises; do not copy an automatic-lock checkbox as a
claim of broad save/load/delete protection.

All seven declared Diary controls need durable entry/producer/materialization
and prompt ownership. Memory summary timing and latest middle-term text do not
stand in for them. Exact active use of every declared donor diary key is not
claimed, including the wait flag's naming boundary. Quest progression and
automatic quest comments require quest-owned producers; private explicit-question
journal reads remain a different operation. See the linked owner audits per row.

## Verification and remaining gates

On 2026-11-14, 20 focused checks passed against pinned donor event filtering and
current native type/range/scope declarations. They cover empty/normalized/marked
legacy filters, non-equivalence of a native type name, accepted/rejected native
history/book/chance limits, player flag values, native scopes and book default.
Seven native source fingerprints and the donor helper hash were retained.
All related native keys were checked against the current 52-key catalog; no
saved values were read. The 51-row mapping matched the exact retained remainder
and original 156-row manifest, with evidence links checked.

Local evidence: `chevo-web-remaining-setting-contracts/results.json` and
`identity-results.json`, with probe/generator code outside Git. Whitespace passed.
No application/database boot, worker run, provider, RPC, browser or game test.
No runtime aliases, feature activation, product code, repository tests,
dependencies, schema, deployment or merge. Independent review remains unavailable
under the reported usage limit; authorized Codex fallback applies.

Full handler/action coverage, unresolved consumers, unsupported runtime plans,
donor transfer, browser acceptance and target integration remain separate gates.
Do not read the complete 156-row accounting as a completed settings port.
