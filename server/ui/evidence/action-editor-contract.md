# Action Editor authoring boundary

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/function_editor.php` and `lib/core/action_catalog.php`.
Native source: the draft stack through `37504aab92edeb3c2dfebe2647e1aafe0a09972c`.
No Action Editor mutation or generic executor is delivered by this audit.

## Donor operations

The editor reads merged base/custom action definitions, with search and
enabled/scope/game-function/custom filters. View Active Actions groups catalog
entries into NPC, Followers, Narrator and Dynamic scopes. Those catalog flags
are not proof that a native NPC may execute an action in its current dialogue.

The pinned source has exactly eight POST handler branches, including
compatibility handlers; this is not a claim that each is a separate currently
visible button:

| Handler | Donor behavior / native prerequisite |
| --- | --- |
| toggle_action | Stores a custom enable/disable override. Needs a native action identity, eligibility/ownership policy and actual consumer; a prompt flag alone is insufficient. |
| update_action_basic_fields | Changes action name and description, checks name conflicts and normalizes player/NPC placeholders. Native protocol action names cannot be renamed as display labels. |
| update_action_advanced | Saves return message, normalized parameter schema and non-promoted config in a transaction. Needs a native definition/validation model and consumer-compatible parameter/return semantics. |
| save_behavior_bulk | Validates and transactionally saves promoted behavior fields across submitted actions. Promoted keys are confirmation_required, followup_enabled and followup_use_functions_again. Native companion capability/acknowledgement is not interchangeable with those flags. |
| update_action_config | Updates declared per-action configuration. No equivalent authored config/guarded administration contract is verified. |
| update_action_parameters | Normalizes and stores custom parameter JSON. Arbitrary JSON schemas do not establish native parser or executor support. |
| update_action_text_fields | Saves name, description and return message, with conflict checks and text normalization. Requires a reviewed authored-text boundary distinct from protocol identity and producer-owned responses. |
| reset_action_override | Removes an existing custom override only when its base action exists. This is reset-to-base, not a generic delete-action operation. Native authored base/override storage and recovery are absent. |

No new create/delete/import/export action is inferred from the editor's handler
list. Complete subordinate-dialog/field visual acceptance remains open.

## Existing native action paths

- `ActionsManager::actionsFor()` returns read_book as a name/description entry;
  resume_reading and stop_reading join only while a reading is paused. `BookManager` and dialogue handling
  own their admission and execution. A static list does not prove possession,
  reading progress or permission to perform an action for a particular actor.
- `CompanionOrders` defines follow_player, wait_here and end_order. Context and
  dialogue handling offer them only for a bound direct player line when the
  game supplies capability. The reply binds the allowlisted verb to that line,
  listener and character; the game checks it again. No administration toggle
  may bypass that gate or turn these names into arbitrary actor/place commands.
- `ExtensionManager` has an `ActionProvider` interface. `HostRegistrar::action`
  requires declared hooks and a manifest-declared action name. Providers supply
  context-sensitive descriptions and handle the chosen reply. This is a
  code/manifest extension boundary, not a persistent authored-action CRUD API.
- The current edit catalog advertises no action entity. No read projection of
  all effectively available actions for a selected dialogue is verified. Listing
  just the six core definitions as all active actions would omit conditional
  eligibility and extension contributions.

The absence is an authored-administration contract and donor compatibility,
not an absence of all native action execution. Preserve book, companion-order,
extension and active dialogue/context ownership.

## Decision and required contract

The user was asked whether these editor operations should remain gameplay-owner
blockers or also receive a separate authored-action implementation plan. No
answer is assumed and no owner message has been sent.

A plan must settle stable action/protocol identity, supplied/custom overrides,
context/actor/playthrough eligibility, extension collision/ownership, parameter
validation, confirmation/follow-up semantics, supported execution and game
acknowledgement, guarded atomic saves and reset/recovery. The port must not
transplant donor SQL, mutate source templates, invent an executor or expose
unrestricted extension registration through a web form.

## Evidence and limits

Controller artifacts: `artifacts/chim-web-action-editor-contract` in CHIM.
The eight handler names are extracted from the pinned source. Pure native
definition reads confirm the three book and three companion names and their
name/description shape without application autoload, database, provider or
worker boot. Six GET-only root/nested checks confirm catalog and route absence.
These do not execute an action or prove its eligibility for any actual dialogue.

Donor handlers were source-inspected, not executed or data-replayed. Extension
registration and native execution gates were source-inspected, not newly
integration-tested. No product code, test/dependency, runtime settings, worker,
production deployment, merge, browser or game acceptance changes.
