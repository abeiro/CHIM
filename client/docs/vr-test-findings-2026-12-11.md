# Skyrim VR test findings, 11 to 12 December 2026

Findings from one evening of play on Skyrim VR 1.4.15 (SKSEVR, a large Mod Organizer 2 list), on `unstable` at `e484d59d` plus the local fixes now in pull request #266. Dialogue ran on a single-provider OpenAI-compatible connector, the decision step on `typesafe/jev-1.13`, and voice on Inworld (`inworld-tts-2`). Three followers were in the party.

Each finding says what was seen, what it is based on, and a suggested change. Nothing here is fixed by this document. Fixes already sent are listed at the end.

## Orders and actions

### 1. The target step sees only one line
The player named an enemy, then said "Go take him out." The dialogue model chose `attack`. The decision step returned no target (confidence 0.89), and nothing happened. It receives only the current player line and the NPC's reply, so a target named one line earlier is lost.

Suggested: pass the last few conversation lines, the nearby actors with distances, and the crosshair target to the target step.

### 2. Names are matched by spelling
Speech-to-text wrote the same orc's name three ways across three attempts. None matched the actor.

Suggested: match heard names to nearby actors by sound (a phonetic key plus edit distance), and give the model the candidate names. When two fit, prefer the crosshair target, then the nearest, else have the NPC ask.

### 3. An ordered attack was not chosen
With `attack` enabled, the dialogue model agreed in words and returned an empty action. Rewording the action's summary and description on the test server, to say the action must be chosen when the player orders an attack and the NPC agrees, made the model choose it on the next attempt (one trial).

Suggested: review the default `attack` wording for the ordered case.

### 4. No reason is shown when an action is dropped
In findings 1 to 3 the follower said she would attack, nothing happened, and the player saw nothing. The conversation history still holds the agreement.

Suggested: a short on-screen reason (target unclear, action disabled, not supported on this runtime), and record an action as done only after its receipt.

### 5. An order reaches one NPC
"Everyone, attack him" reaches only the NPC who answers. Each follower has to be told separately.

Suggested: group words address every follower meant.

## Voice

### 6. NPCs with an unknown voice type are silent
Two NPCs whose voice types had no voice on the account (`malenordaltfour`, `hjoromirvoice`) replied with text and no audio.

Suggested: fall back to a voice matched by sex and race, or to a local engine, and tell the player once.

### 7. The player line logs an error on every turn
With no player voice chosen, each player line logs `Player line sent without audio: TTS connector #7 (inworld) needs a voice ID for every request` at ERROR level.

Suggested: treat "no player voice chosen" as a setting, not an error, and point to it in the portal.

### 8. Stage directions stay in the subtitle
Pull request #266 removes written directions such as "(quiet whisper)" from the Inworld audio. The subtitle still shows them, because the text is split before the driver.

Suggested: remove them where the reply is parsed, so every driver and the subtitle benefit.

### 9. Common emotions get no delivery
The dialogue model returned `adoring`, `devoted`, `devotion`, `adoration`, `affectionate`, `playful` and `amused`. None is in the Inworld driver's emotion list or map, so those lines were sent without a tag.

Suggested: extend `EMOTION_MAP`, or constrain the emotion field to the listed values in the reply format.

## Cost and speed

### 10. Dynamic biography is most of the request volume
From the first dialogue request after the update to the end of the session, `core_llm_request_log` holds 268 `worker.dynamic-biography` requests and 49 `dialogue` requests. In a 49-request sample the biography requests averaged about 5,300 tokens each. Eight or more NPCs were updated, the busiest 49 times. Requests continued for about three hours after the last dialogue line. This matches the documented default (on for every active NPC, one call per field plus recent developments); the volume is the finding, not a fault. Cost was not recorded for this connector.

Suggested: a lower default rate or a per-session budget, followers first, and a clear setting in the portal that shows what it is spending.

### 11. Time to the first voiced line
Six consecutive turns from `DialogueTiming`:

| Stage | Range |
|---|---|
| Request received to model request sent | 0.1 to 0.45 s |
| Model request sent to first reply text | 0.9 to 1.8 s |
| First reply text to reply finished | 0.4 to 1.1 s |
| Reply finished to first line voiced | 0.5 to 0.9 s |
| Total | 2.4 to 3.6 s |

The third row is waiting: the first line goes to the voice engine after the whole reply is written. Turbo did not apply, since the connector has one provider.

Suggested: send the first sentence to the voice engine while the reply streams, and allow a race or hedge across two connectors.

## VR

### 12. Main-menu freeze
A stock build of `e484d59d` hung at the main menu on VR. Fix in pull request #266.

### 13. Companion orders are unsupported
Follow, wait and similar orders report `unsupported_runtime` on VR, as `client/docs/design/vr.md` says. This is the largest gap for VR play with followers.

### 14. The confirmation dialog is unverified in a headset
Pull request #255 fixed a crash when the dialog opened. Whether it is visible and answerable with controllers has not been seen.

### 15. A hook is refused
The player update hook was refused on this install because another plugin (`SPS.dll`) holds the slot. No effect was traced to it.

### 16. No VR check before release
Findings 12 and 14, and the crash fixed in #255, were found by playing.

Suggested: a short VR checklist per release (menu loads, a save loads, one spoken exchange with audio, one confirmed action), until an in-game test runner exists.

## Already sent

- #255 (merged): crash when the confirmation dialog opens on VR.
- #266 (open): VR main-menu freeze, a Visual Studio 2026 compile error, stage directions spoken by Inworld.

## Limits of these findings

One player, one mod list, one evening, VR only. Nothing was run on SE or AE. Finding 3 rests on a single before-and-after trial. Finding 10 counts requests; it does not measure money.
