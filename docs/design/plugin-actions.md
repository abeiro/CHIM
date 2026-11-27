# Papyrus plugin actions

Other mods can register game actions for a player Interact window. This is the registry and the
single-action entry that window will call. It is not the Interact window, not an Interact power,
not a plan, and not narration.

The Papyrus names match original CHIM at `3764eea9ecac6b3d98d0173fc80766e33f24608c`
(`CHIMInteractExtensions.psc`, `Plugin/InteractExtensions.*`, and the dispatch and load lifetime in
`Plugin/ItemInteraction.cpp`). The window, the built-in effects, the server plan and the narration
from that feature are not in this plugin.

Dialogue actions (`dialogue.action`, inspect, companion orders, sales, and
`POST /api/v1/dialogue/action-receipt`) are a separate path. They are not listed here and they do
not start a plugin action. See [Dialogue actions](dialogue-actions.md).

## What a mod registers

`CHIMInteractExtensions` (API version 1) stores declarative effects for the current load:

| Field | Limit |
| --- | --- |
| Id | `namespace:action`. Each part is 1–31 characters, a lowercase letter first, then lowercase letters, digits or underscores. The namespace `chim` is reserved. |
| Description | 1–240 bytes of UTF-8 with no control characters. The player window shows it as data. |
| Targets | Any mix of living actor (1), dead actor (2) and non-actor reference (4). |
| Item | Optional (0), required (1) or forbidden (2). |
| Value | Finite inclusive bounds inside ±1,000,000. `wholeNumber` means the value has to be an integer. |

At most 32 actions are stored, 16 from one handler form. `RegisterAction` returns 1 when it adds
an id and 2 when the same form updates it. The errors are -1 handler, -2 id, -3 description,
-4 targets, -5 item, -6 bounds, -7 another form owns the id, and -8 the registry is full.

The handler has to be a persistent form the Papyrus VM can address. A temporary reference (form
id starting with `FF`) is rejected. Registrations are not written to the save. Loading a save or
starting a new game drops them. `CHIM_InteractActionsReady` is sent once on the game thread when
that load is ready, with the API version in the number argument. A quest `OnInit` can run before
the load begins, so the handler subscribes with `RegisterForModEvent` and registers immediately,
then registers again when the event arrives.

`examples/plugin-actions/` is a source sample of that registration. The CHIM build does not compile
it into the mod and there is no quest for it. Copy it into the mod that owns the action, attach it
to that mod's start-game-enabled quest and player alias, and compile it with this script and the
SKSE sources on the import path.

## Starting one action

`PluginActions::beginPlayerAction` is the game-thread entry for the player window. No function in
`chim.dll` calls it, so loading the game does not run a plugin action.

The call takes an action id, a target reference, an optional item base form, and a value. It
refuses a call from any other thread. It then checks, in order:

1. A load is ready.
2. No attempt is already open. A second call is refused. The first is not replayed.
3. The id is registered for this load and the same form still owns it.
4. The value is inside the declared bounds.
5. The item argument matches the declared item rule. The base form is passed through as read-only
   context. It does not identify an enchanted or tempered copy, and this call does not move inventory.
6. The target is loaded, enabled and 3D-loaded, and its kind matches the declared flags.
7. The handler form can still take a Papyrus event.

When those checks pass, the call keeps a copy of the declaration, sends `OnCHIMInteractAction` to
that form only, and returns `STARTED` with a request id. The step is always 0. The handler has 15
seconds of real time. The clock keeps running while the game is paused, and Papyrus does not run
while a pausing menu is open. The future player window must not stay open across a pause after
confirm, or the attempt can time out before the handler event runs. The deadline is one wait on a
timer thread, not a per-frame poll. Shutdown requests that thread to stop, wakes the wait and joins
it; the join does not sit out an open deadline.

`eligible(target, hasItem)` returns at most 16 matching declarations for the player window to show.
Call it when the player picks a target, not every frame.

## One completion

The handler reports `succeeded`, `failed`, `skipped` or `unknown`, with at most 200 bytes of detail,
through `CompleteAction`. Any other word is stored as `unknown`. Exactly one call claims the
attempt. A second call is a replay and returns false.

`IsActionPending` is the live check. It is false after the claim, after the real-time deadline,
after a load, when this form no longer owns the registration, and when the target is no longer
loaded and eligible. `beginPlayerAction` uses that same live target check before it dispatches.

`CompleteAction` does not repeat those live checks. It accepts the form captured when the attempt
was dispatched, and it checks only the captured request id, step, owner, ready load and deadline.
It still returns true after that handler changes or removes the target. There is no cancel call.
False means another form, a stale id or step, a replay, a load that is no longer ready, or a
deadline that has already passed. A load drops the attempt with no report at all.

`UnregisterAction` by the owning form removes the id from later lists and from new begins, and it
makes `IsActionPending` false. It does not cancel an attempt already dispatched to that same form,
and that form may still `CompleteAction`. Another form cannot complete it, even if it registers the
same id afterwards. Unregister before the event is sent is different: the begin call closes the
attempt itself and does not dispatch.

The result is kept in memory for this load and written to `chim.log` as `plugin_action_completed`.
`source=plugin_reported` means the handler said it. `source=native` means the registry closed the
attempt. A native result does not confirm a change in the game. The native texts are:

| When | Outcome | Detail |
| --- | --- | --- |
| The handler form could not be reached and the event was not sent | `failed` | The plugin handler could not be reached; nothing was dispatched. |
| The target or the registration failed the second check and the event was not sent | `skipped` | The captured target no longer matches this plugin action. / The plugin handler is no longer registered; nothing was dispatched. |
| The handler did not report within 15 seconds | `unknown` | The plugin handler did not report within 15 seconds; it will not be repeated. |

`playerCompletion()` returns that one result. The request id ties it to the `beginPlayerAction`
call. Any SaveState epoch move drops an open attempt with `plugin_action_dropped` and stores
nothing. That includes pre-load, new game, revert and a repeated activation of an epoch already
used. The attempt is not sent later and not run again.

This result is not an action receipt. The dialogue receipt post is unchanged.

## Player window

The window is not in this plugin. Before `beginPlayerAction` can be treated as part of play, the
window has to:

1. Open because the player asked, on the game thread. A chat line, a `dialogue.action` message and
   Background Life do not open it and do not call `beginPlayerAction`.
2. Show actions from `eligible` for the reference the player aimed at, and whether an item is
   selected. Show the description as data.
3. On confirm, call `beginPlayerAction` once with that id, that reference, the selected item's base
   form or null, and a value inside the declared bounds.
4. Read `BeginResult`. `STARTED` means the event was sent. A refusal leaves `requestId` empty.
   `TARGET_INELIGIBLE`, `HANDLER_UNAVAILABLE` and `DISPATCH_FAILED` can carry a `requestId` when a
   native completion was stored.
5. Read `playerCompletion()` for that request id. Show `plugin_reported` as the mod's report.
   Show `native` as the registry closing the attempt.
6. Leave the slot alone until the completion arrives. An open attempt stays open until the handler
   reports or 15 seconds of real time end, including while the game is paused and including when
   the target becomes unusable first. Do not leave the window paused after confirm. There is no
   cancel call. A load, the deadline, or the one accepted report is what closes the attempt.
7. After a load, drop the old request id. Do not call `beginPlayerAction` again for it.

## Narration

Narration is not in this plugin. `beginPlayerAction` does not speak, subtitle, or post a line.
A later narrator has to:

1. Wait for `playerCompletion()` whose `requestId` is the one `beginPlayerAction` returned.
2. Treat `succeeded` with `source=plugin_reported` as the handler's report of its own effect.
   The plugin did not check the game for that effect.
3. Keep `failed`, `skipped`, `unknown`, and every `native` result out of any sentence that says the
   effect happened.
4. Stay silent when the log says `plugin_action_dropped`. That attempt has no completion.
5. Speak at most once for that request id.

## Not checked in game

A compile of this plugin does not show that the ready event, the handler event or the completion
occur in Skyrim. Those paths have not been run in the game.
