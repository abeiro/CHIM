# Prompts Manager authoring boundary

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/prompts_manager.php` and the distinct `ui/customprompteditor.php`.
Native stack inspected through `c7dd045b1d379aeda9bb18b18e1005e21161642a`.
Historical prompt/dialogue owner snapshot: #175 at
`422357b8fb5ea3686a868e4d41df2dea6b9732e9`. It was subsequently merged into
unstable, verified on 2026-11-14; these target commits remain unintegrated in
the UI stack. See `target-composition.md` for separate composition evidence.

## Two different donor editors

| Surface / operation | Donor behavior | Missing native contract |
| --- | --- | --- |
| Prompts Manager list/search/edit dialog | Reads keyed default/custom text, descriptions and active-value previews from the prompts table. Search includes prompt content; the dialog shows the supplied text separately. | A versioned allowlisted prompt catalog and effective/supplied/override read model. Native template filenames and donor keys are not an established one-to-one mapping. |
| update_custom / Save Custom Prompt | AJAX and ordinary POST paths update existing keyed custom text. Trimmed blank text becomes NULL; the height_descriptions client has a special JSON check. | Stored overrides with owner-defined placeholder/schema validation, scope and optimistic revisions. Editing response-format text can affect the parser contract; it is not ordinary shared guidance. |
| clear_custom | Sets one custom value to NULL to restore its default. | Guarded reset-to-supplied semantics and recoverable original override. This is not deletion of a native template file. |
| export_custom | Exports non-NULL, nonempty overrides as prompt_key/custom_prompt CSV in key order. | A complete bounded portable format tied to catalog/schema versions. Do not export private rendered dialogue as if it were authored template text. |
| import_custom | Reads CSV rows, updates recognized keys, counts unknown/failed rows and can retain partial successes. This path stores uploaded text directly, unlike Save's trim-to-NULL normalization. | Explicit missing/null/empty semantics, complete preview/validation, current-value witnesses, atomic apply and recovery. Do not silently filter unknown donor keys or claim source data was replayed. |
| Legacy custom PHP editor Save/Reset | Writes prompts/prompts_custom.php; Reset writes a minimal PHP file. Merely opening it creates that file if absent. | No native web source-code writer. This executable-file workflow remains blocked; it must not become an arbitrary file or code-execution interface. |
| Legacy custom PHP editor Validate/View | Writes a temporary file for PHP lint; separately displays prompts/prompts.php. Its UI calls the lint result JSON validation despite checking PHP. | No matching native file-editor/validation contract. PHP syntax success would not validate native placeholders, response schemas or gameplay prompt behavior. |

The primary Prompts Manager is database-backed; describing all its actions as
arbitrary file editing would be inaccurate. The separate executable editor is
not permission to recreate code writing. Neither workflow is supplied by the
existing settings transfer format.

## Native prompt ownership

`PromptManager` reads fixed text files, replaces supplied `{{name}}` values and
trims the result. Missing files throw. Current stack files are roleplay_instructions,
general_instructions, turn, response_format, first_meeting and new_acquaintance.
There is no persistent keyed override registry or edit API for them. The private
file reader is not an administration API and must not be exposed with a
user-supplied path.

The target implementation from #175 changes ordinary turn quoting and adds Rechat-specific
rendering/templates. Preserve that implementation and its response contracts;
do not build a competing template writer or declare the six current files an
exhaustive final catalog. Any later plan must refresh the owner head again.

Supported native authored inputs remain separate: global/profile
dialogue.roleplay_guidance, profile prompt, NPC-only prompt_head and NPC Custom
each have their own consumption/inheritance boundaries. Shared guidance is not
a substitute for every donor prompt key. See `npc-prompt-head.md` for the
verified absence of inherited NPC prompt-head behavior.

## Decision and prerequisites

The user was asked whether to retain Save/Clear/CSV authoring as owner blockers
or also plan a dedicated validated override contract with the prompt owner.
No answer is assumed. No owner message, source write, new setting or runtime
renderer change occurs here.

A plan must name catalog and consumer ownership, allowlisted identities and
versioning, placeholders and response-schema rules, global/profile/NPC scope,
reload/cache behavior, null/blank/reset semantics, guarded writes and complete
bounded transfer/recovery. It must preserve the active owner's prompt assembly
and prove actual next-prompt consumption without equating it to game acceptance.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-prompts-authoring-contract` in CHIM.
Six pure private-helper template reads verify substitution and unchanged file
hashes; a missing-directory read refuses. These use reflection for inspection,
without application autoload, database, rendered dialogue, provider or worker
boot; they do not create a supported reader API.

Nine GET-only root/nested checks verify absent prompt edit entity/route and the
separate global/profile shared-guidance setting. No private values are retained.
Donor handlers and collaborator changes were source-inspected, not executed,
data-replayed or integrated. No product code, test/dependency, worker,
production deployment, merge, browser or native-game acceptance changes.
