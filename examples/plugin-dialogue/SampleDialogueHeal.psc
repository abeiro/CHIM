Scriptname SampleDialogueHeal extends Quest
{Sample dialogue heal. Not shipped in CHIM.esp. Register it on the mod's own start-game-enabled quest.}

String Property HealActionId = "sample:heal" AutoReadOnly

Event OnInit()
	Subscribe()
EndEvent

; Registrations are not saved. A player alias calls this from OnPlayerLoadGame as well.
Function Subscribe()
	RegisterForModEvent("CHIM_InteractActionsReady", "OnActionsReady")
	RegisterActions()
EndFunction

; CHIM sends this once per load when that load is ready.
Event OnActionsReady(String eventName, String strArg, Float numArg, Form sender)
	RegisterActions()
EndEvent

Function RegisterActions()
	; Living actor, no item, value fixed at 0. This is the dialogue opt-in, not the player chooser.
	Int result = CHIMInteractExtensions.RegisterDialogueAction(Self, HealActionId, "Restore 10 points of health to the caster or player.", 1, 2, 0.0, 0.0, True)
	If result < 0
		Debug.Trace("[SampleDialogueHeal] registration failed with code " + result)
	EndIf
EndFunction

; caster is the speaking NPC. target is who the line named. value is the fixed zero for this sample.
; Zero selects the fixed effect. CHIM does not read the actor afterward.
Event OnCHIMDialogueAction(String requestId, Int step, String actionId, Actor caster, ObjectReference target, Float value)
	If actionId != HealActionId || !CHIMInteractExtensions.IsActionPending(Self, requestId, step)
		Return
	EndIf
	If !caster || !target
		CHIMInteractExtensions.CompleteAction(Self, requestId, step, "failed", "The actor or the target was missing.")
		Return
	EndIf
	Actor healed = target as Actor
	If !healed || healed.IsDead() || value != 0.0
		CHIMInteractExtensions.CompleteAction(Self, requestId, step, "failed", "The target is unavailable or the value is invalid.")
		Return
	EndIf
	healed.RestoreActorValue("Health", 10.0)
	CHIMInteractExtensions.CompleteAction(Self, requestId, step, "succeeded", "Requested the fixed 10-point heal.")
EndEvent
