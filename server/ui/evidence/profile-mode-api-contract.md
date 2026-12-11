# Profile mode and slot-read APIs

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/api/chim_profile_llm_mode.php`, `ui/api/chim_profiles.php` and
their profile-mode/randomizer helpers. It is separate from the legacy current
model marker toggle and the native global conversation-mode setting.

## Target and mutation scope

The mode API resolves an NPC by name or the narrator's configured profile. Its
GET payload contains that shared profile, configured connector slots, fixed/random
selection, five profile task defaults, assignment count and slot-profile choices.
Changing a shared profile affects its other assignees; it is not a private
per-NPC preference. Narrator ownership comes from narrator configuration, not a
reserved NPC ID inferred by the UI.

POST optionally checks an expected profile ID, then replaces metadata to change
random selection or one of the declared task-default flags. The expected ID
detects reassignment only when supplied and positive; it is not a metadata
revision witness. Random selection requires at least one configured slot. The
five flags concern dynamic profiles, middle-term memory and diary behavior;
their presence does not establish native consumers for those legacy tasks.

The separate profiles reader selects at most one record per numbered profile
slot, with no ordering specified for duplicate slot assignments, and returns
connector labels/models/drivers. It is not an assignment or slot-uniqueness
contract. Native slot listing must preserve ambiguity rather than assume a
chosen duplicate represents all saved data.

## Runtime selection

The donor randomizer uses configured positive connector slots and increasing
switch probability with consecutive use. It stores current slot/use count in
NPC metadata; narrator state has a separate configuration store. Fixed mode uses
the global slot, and random mode with one configured slot persists state without
rotation. A maximum-use state forces switching to a different configured slot.
This is persistent runtime routing, not a display-only random choice.

Four donor-class groups passed with fake database/NPC persistence:

- Fixed mode returns the global slot without writing randomizer state.
- Single-slot random selection persists state and caps the use count.
- Maximum-use state switches to the other configured slot and resets count.
- Valid metadata edits preserve unrelated keys; malformed JSON decodes to empty.

These do not certify probability distribution, every runtime override/fallback,
API concurrency or gameplay. External `chevo-web-profile-randomizer-contract`
retains four pinned source hashes and `pure-results.json`. No full API/bootstrap,
real profile/NPC/configuration write, provider or game operation ran.

## Native boundary and decision

Current `NpcDialogueModel` captures standard/fast/powerful/experimental from the
global mode and resolves saved connector columns with inheritance. The inspected
native core/managers/API paths have no donor randomizer-key consumer. A metadata
toggle alone would therefore not port this behavior.

The user decision is pending: keep random selection explicitly blocked or plan a
separate runtime-owned contract covering profile versus NPC/narrator state,
exchange capture, concurrent requests, shared-profile guards, persistence and
recovery. Existing native fixed-mode controls remain unchanged. Independent
review and native/browser/game acceptance stay open. No merge or deployment.
