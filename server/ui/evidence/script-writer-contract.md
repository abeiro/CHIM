# Script Writer contract

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
The page is `ui/addons/scriptwriter/index.php`; its active execution branch
invokes `HerikaScriptWriterv2.php`. The older `HerikaScriptWriter.php` is a
separate support file, not the runner selected by this page.

| POST branch | Actual donor operation |
| --- | --- |
| savescript | Writes submitted text to shared script.json without parsing it here. |
| runscript | Waits five seconds and invokes the v2 command-line runner on the saved script. |
| savetemplate | Writes submitted generator instructions to a shared text file. |
| restoretemplate | Replaces those instructions from a bundled template file. |
| savegeneratedscript | Copies generated output over the saved script, separate from generation. |
| generatorrun | Calls the configured legacy model directly and writes extracted response text to the generated-output file. The posted token limit is coerced numerically; the visible slider is not server validation. |

The runner reads cue JSON and the legacy event timestamp, renders line cues with
the legacy speech path, and inserts ScriptQueue response records carrying
audio/mood/action/animation fields. Control cues can pause execution. Queue
insertion does not prove delivery, acknowledgment or completed game actions.

Source checks retain all six ordered handler identities and SHA-256 hashes of
the page, template and both runners. An extracted v2 loop ran in an isolated PHP
process with fake database, audio, clock and sleep functions. Three checks passed:
two line cues insert two queue records; a pause uses its raw three-second value;
language/voice overrides persist into a following cue that omits those fields.
The full donor page/runner bootstrap was not executed. No real file-store write,
provider call, delay, database queue insertion or game execution occurred.

Native voice preview (`api/v1/tts/voice-preview.php`) supplies bounded preview
audio, not cue execution. Native action authoring already has a separate missing
definition/consumer contract (`action-editor-contract.md`). No ScriptQueue reader,
shared script store, generator or timeline execution API was found in the current
native API/managers/UI paths inspected. That bounded search is not proof that
every external client or extension lacks one.

The user decision is pending: explicitly unsupported addon or a separate owner
plan for script storage/schema/revisions, model route and generation validation,
session/recipient binding, audio/action scheduling, cancellation, delivery and
recovery. No shell runner or arbitrary action submission is added by this audit.

External evidence: `chevo-web-script-writer-contract/source-results.json` and
`loop-results.json`. Browser, provider, game and independent-review acceptance
remain open. This evidence does not establish whole-port parity.
