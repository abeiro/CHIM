Scriptname CHIMInteractExtensions Hidden
{Public API for plugin-owned actions. See docs/design/plugin-actions.md. This is not the Interact window, and chim.dll does not start these actions.
Deprecated: every function here is also on CHIM_API with the same name and rules (docs/extensions/game-api.md). These names stay as aliases that log one warning per game load.}

; Registrations are not saved. They belong to the current game load only and are discarded when a
; save is loaded or a new game starts. A new game's OnInit can run before that load begins, so CHIM
; sends the mod event "CHIM_InteractActionsReady" once per load when it is ready. In OnInit and in a
; player alias's OnPlayerLoadGame, call RegisterForModEvent("CHIM_InteractActionsReady", ...) and
; register immediately; register again whenever the event arrives.
;
; actionId: "namespace:action", lowercase letters, digits and underscores, each part 1-31 characters,
;   starting with a letter. The namespace "chim" is reserved. One handler form owns an ID per load.
; description: 1-240 bytes of UTF-8 without control characters. It is shown to the player window as data.
; targetFlags: sum of 1 (living actor), 2 (dead actor), 4 (non-actor reference).
; itemRequirement: 0 optional, 1 a selected inventory item is required, 2 no item may be selected.
; minValue/maxValue: finite inclusive bounds within -1000000 to 1000000. wholeNumber requires integers.
;
; RegisterAction returns 1 registered, 2 updated by the same handler, or an error:
; -1 invalid handler, -2 invalid ID, -3 invalid description, -4 invalid target flags,
; -5 invalid item requirement, -6 invalid bounds, -7 ID owned by another handler, -8 registry full.
Int Function GetApiVersion() Global Native
Int Function RegisterAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native

; RegisterDialogueAction uses the same arguments and the same return codes. It opts the id into a
; direct player line. A later RegisterAction by the same handler clears that opt-in. An item
; requirement of 1 is refused with -5. Each successful call gets a new revision for this load.
; The handler event is OnCHIMDialogueAction, not OnCHIMInteractAction.
Int Function RegisterDialogueAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native
Bool Function UnregisterAction(Form handler, String actionId) Global Native

; When a player surface starts one registered action, CHIM sends one event to the owning handler form:
;   Event OnCHIMInteractAction(String requestId, Int step, String actionId, ObjectReference target, Form itemBase, Float value)
; This building block always uses step 0. itemBase is read-only context: the base form of the selected
; item, or None. It does not identify an enchanted, tempered or otherwise unique instance. Never move
; or remove inventory through it. A dialogue opt-in does not send this event. It sends:
;   Event OnCHIMDialogueAction(String requestId, Int step, String actionId, Actor actor, ObjectReference target, Float value)
; actor is the speaking NPC. target is the reference the action named. step is 0. There is no item.
;
; IsActionPending is the live check. It is true only while this handler's exact request step is open:
; before its 15-second real-time deadline, while this handler still owns the registration, the load is
; still ready, and the target is still loaded and eligible. It becomes false if this handler changes
; or removes the target, or unregisters the action. The 15 seconds keep running while the game is paused.
; CompleteAction reports "succeeded", "failed", "skipped" or "unknown" with up to 200 bytes of detail.
; It uses the attempt captured at dispatch: request id, step, owner form, ready load and deadline.
; It still returns True after that handler changes or removes the target. UnregisterAction by that same
; form does not cancel an attempt already sent, and CompleteAction from that form still returns True.
; Another form cannot complete it. Exactly one call returns True; a second call is a replay and returns
; False. It also returns False for a stale id or step, a load that is no longer ready, or a passed
; deadline. There is no cancel call. A load drops the attempt with no report. Results are labelled as
; plugin-reported. CHIM records "unknown" if no result arrives within 15 seconds of real time.
Bool Function IsActionPending(Form handler, String requestId, Int step) Global Native
Bool Function CompleteAction(Form handler, String requestId, Int step, String status, String detail) Global Native
