# Dynamic profile command handlers

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces seven `ui/cmd/action_dynamic_profile_*.php` files: the batch handler
`b1`, five individual field handlers, and `relationships`. It does not complete
the 41-file command-support audit.

## Reachability and mutations

`ui/conf_wizard.php` dynamically constructs five individual handler names around
line 438. Buttons appear for non-default profiles at the corresponding long-text
fields: personality, occupation, skills, speech style and goals. The helper posts
the wizard's form context as JSON. This is an actual constructed source witness
missing from the earlier literal-filename scan, not proof of current browser
navigation or acceptance. No equivalent call was found in the inspected current
NPC master page.

The five handlers load a posted legacy profile file, gather dialogue history,
select the legacy diary connector, generate one field and immediately rewrite
that profile file. Their returned new_value is a saved result, not an unsaved
proposal awaiting the main form's Save. Generated text is sanitized before the
file write. Native editable NPC fields or connector readiness do not implement
that generation, context, identity or persistence contract.

The batch handler supports only personality, occupation, skills, speechstyle and
goals; its fallback selection is personality and occupation. Each selected field
is generated and saved separately. The relationship endpoint is a deprecation-only
JSON error directing callers to relationship metadata; it performs no generation.

## Bounded checks

Pinned source hashes cover all seven handlers. Source checks identify the five
individual profile-file writes. The relationship endpoint ran by itself and
returned its deprecation error, without bootstrap, database or provider work.
Extracted batch selection/aggregation ran with a fake updater. Four checks passed:

- Unsupported relationship selection is removed before counting.
- Duplicate supported selections remain and execute twice.
- One successful field permits overall success despite another field failing.
- total_requested counts the filtered selection, not the original input list.

These checks do not execute actual generation, file persistence or the complete
wizard. No real profile, provider or service state changed.

## Native boundary

The native editor retires skills as a separate authored column; expertise belongs
in background. Goals use structured id/text/status entries, retaining an existing
legacy string only unchanged. Free-text generated goals cannot be assigned as a
new native value. See `npc-editor-tabs.md` and `npc-structured-goals.md`.

The existing AI profile generation owner-plan blocker must cover per-field versus
batch generation, explicit NPC identity and history scope, connector ownership,
preview versus immediate persistence, revision/conflict handling, partial failure
and typed output validation. A dynamic flag or shared model selector does not
supply those consumers. This trace does not authorize a legacy file writer.

External evidence: `chevo-web-dynamic-profile-contract/source-results.json`,
`batch-results.json` and `relationship-results.json`. Native source was inspected;
browser, real generation/write, independent review and game acceptance remain
open. No merge or deployment is included.
