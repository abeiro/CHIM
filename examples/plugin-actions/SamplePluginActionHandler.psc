Scriptname SamplePluginActionHandler extends Quest
{Sample registration for CHIMInteractExtensions. Not shipped in CHIM.esp. See docs/design/plugin-actions.md.}

String Property SampleActionId = "sample:acknowledge" AutoReadOnly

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
	; Living actor, no item, value fixed at 0. The description is data for the player window.
	Int result = CHIMInteractExtensions.RegisterAction(Self, SampleActionId, "Sample action that reports the event and changes nothing.", 1, 2, 0.0, 0.0, True)
	If result < 0
		Debug.Trace("[SamplePluginAction] registration failed with code " + result)
	EndIf
EndFunction

; step is 0. itemBase is read-only and unused. This sample does not change the target.
Event OnCHIMInteractAction(String requestId, Int step, String actionId, ObjectReference target, Form itemBase, Float value)
	If actionId != SampleActionId || !CHIMInteractExtensions.IsActionPending(Self, requestId, step)
		Return
	EndIf
	If !target
		CHIMInteractExtensions.CompleteAction(Self, requestId, step, "failed", "The target was missing.")
		Return
	EndIf
	CHIMInteractExtensions.CompleteAction(Self, requestId, step, "skipped", "Sample handler saw the event and changed nothing.")
EndEvent
