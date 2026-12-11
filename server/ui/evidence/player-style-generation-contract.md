# Player speech-style generation

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/cmd/action_player_generate_speech_style.php` and its caller in
`ui/core/player_management.php`. The focused command traces now cover 22 distinct
files out of the 41-file command-support inventory.

The POST handler reads up to 200 legacy player-input events, ordered by game
timestamp then timestamp descending. It reverses those rows before constructing
the sample list. Explicit speaker labels must match the configured player name
case-insensitively; unlabeled input remains eligible. Each nonempty utterance has
whitespace collapsed and is capped at 260 characters. The query has no explicit
playthrough/session argument, and label parsing is not native actor ownership.

Generation combines current style, optional guidance and those samples, with a
saved/default prompt. The legacy player model route precedes the profile route;
the handler bounds its token budget to 320–1200. Returned text is collapsed to
one line, stripped of a leading style label and capped at 1400 characters. It
returns new_value rather than persisting a player setting.

The caller posts current textarea/guidance values, replaces the textarea after a
successful response and restores its Generate button after either outcome.
Save Player Settings is a separate action that persists speech_style. This is
different from the immediately saved dynamic NPC field handlers.

## Evidence

Two extracted-caller VM groups passed with fake DOM/fetch: success changes only
the textarea with no Save request; failure retains the prior style and restores
the button. Three pure PHP selection/truncation checks passed: oldest-first
sample order, explicit nonplayer exclusion with unlabeled retention, and
whitespace/sample cap. No product source changed.

External `chevo-web-player-style-contract/source-results.json` retains two pinned
source hashes and caller results; `pure-results.json` retains selection checks.
No real event read, stored-style change, model/provider or browser operation ran.

## Native boundary

Current `PlayerRespeech::capture()` captures the selected playthrough background
and model route. `rewrite()` restyles one supplied line for playback with bounded
JSON output, preserving the original on failure. It does not learn or store a
reusable speech style from history. NPC speech_style is a different owner.

The user choice is pending: keep generation blocked or plan a native scoped
style/generation contract. That plan must define the store and consumer, exact
history/playthrough identity, model route, bounded samples, draft review and
revision-checked persistence. Do not overwrite playthrough background to imitate
a missing style store. Native Player Respeech remains unchanged.

Independent review, real generation/persistence, browser and game acceptance
remain open. Documentation only; no merge or deployment.
