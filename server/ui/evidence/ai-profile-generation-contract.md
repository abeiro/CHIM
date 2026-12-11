# AI profile preview, regeneration and appearance

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces five command-support files: action_ai_profile_context_preview,
action_ai_regen_profile, action_ai_update_appearance, ai_profile_generation_helper
and ai_profile_generation_service (all PHP under ui/cmd). The focused command
traces now cover 27 distinct files from the 41-file inventory.

## Context preview and submitted selection

Preview resolves an NPC by name and clamps the requested limit to 10–200. Its
helper combines filtered historic dialogue, recent letters/journal notes and
later background-action descriptions. Dialogue ownership includes assistant-role
attribution; other selection uses legacy names. Preview IDs incorporate array
position and content/game-time hashes, rather than durable event identity.
total_available describes the assembled candidate pool, not every stored event.

Regeneration accepts selected event objects from the caller. Normalization trims
and sorts submitted content; it does not re-read those objects by durable ID.
Unknown wrappers and duplicate IDs survive. An explicitly empty selection means
no history; absent selection triggers preview construction. A native port needs
an explicit distinction between reviewed stored evidence and authored context.

## Persistence boundaries

Regeneration resolves the NPC and connector, builds biography/memory/context
instructions, requests seven XML fields and parses their text. At least one
nonempty field is required. It calls saveDynamicProfileUpdates immediately and
then returns a success summary, without checking that helper's return value.
The active save helper loads the NPC by name, applies supplied fields, stamps
generation metadata, backs up the NPC and invokes its update method. Its old
profile-file writer is commented, unlike the separate legacy per-field handlers.
Missing parsed fields are still present as empty strings in the supplied map;
field count is not an all-fields validation or persistence acknowledgment.

Appearance is different: it locates a legacy portrait path, calls the configured
vision implementation and returns appearance text. Its metadata-editor caller
puts that text in the appearance control; it does not save the NPC there. This
draft-only path must not be confused with immediate regeneration persistence.

The service also contains automatic-autofill state, lock/narrator checks,
pending flags and retry timing. Those paths are runtime consumers, not activated
by this audit. Their complete downstream producer/consumer acceptance is open.

## Bounded evidence

Five donor-helper checks passed with fake history/database inputs:

- Preview clamps a request below ten and asks for a 200-entry historic pool;
  assistant rows are attributed to the named NPC.
- Submitted content, unknown wrappers and duplicate IDs remain after normalization.
- History groups dialogue before structured events instead of globally interleaving.
- Changing the array index changes an otherwise identical preview ID.
- Explicit empty selection builds no-history instructions.

Narrator visibility was stubbed in this fixture; its actual filtering is not
certified. No full preview/regen/appearance handler, real history read, provider,
portrait read or NPC write ran. Eight pinned hashes, including callers and the
out-of-UI save helper, are retained in external `chevo-web-ai-profile-contract`.

## Native prerequisite

The existing native AI-generation blocker remains: exact NPC/playthrough identity,
context provenance, model/vision and portrait ownership, bounded typed output,
draft versus immediate persistence, revisions and recovery. Native goals are
structured and skills retired as separate authoring; raw seven-field XML cannot
be copied directly. See `npc-editor-tabs.md`, `npc-structured-goals.md` and
`dynamic-profile-command-contract.md`. No generated-field writer is added.

Independent review and native/browser/game acceptance remain open. Documentation
only; no merge or deployment.
