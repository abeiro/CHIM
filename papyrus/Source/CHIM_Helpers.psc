; Papyrus helper functions
Scriptname CHIM_Helpers

function FakeDialogueWith(Actor npc,Actor listener, int animation,int movehead) global

	; Should be called after NPC starts speech to listener (every sentence)
	
	
	int handle = ModEvent.Create("CHIM_SpeechStarted")
	if (handle)
		Debug.Trace("[CHIM] Sending event CHIM_SpeechStarted");
		ModEvent.PushForm(handle, npc)
		ModEvent.Send(handle)
	endIf
	
	if ((animation > 0) && !npc.IsInCombat())
		npc.PlayIdle(Game.GetForm(animation) as Idle)
	else
		;Debug.SendAnimationEvent(npc, "IdleDialogueExpressiveStart")	
	EndIf
	
	if (movehead == 1)
	
		if (npc!=Game.GetPlayer())
			npc.SetLookAt(listener)
		else 
			Debug.Trace("[CHIM] LookAt on Player, avoiding");
		endif
		
		if (listener!=Game.GetPlayer())
			listener.SetLookAt(npc)
		else 
			Debug.Trace("[CHIM] LookAt on Player, avoiding");
		endif


	endif
	
endFunction

function EndDialogue(Actor npc) global
	; Should be called after NPC stops speech
	npc.ClearLookAt()
	
	int handle = ModEvent.Create("CHIM_SpeechStopped")
	if (handle)
		Debug.Trace("[CHIM] Sending event CHIM_SpeechStopped");
		ModEvent.PushForm(handle, npc)
		ModEvent.Send(handle)
		
	endIf
	
endFunction

function ClearLookAt(Actor npc) global
	; Called by chim.dll when an NPC gets its vanilla voice back after a conversation
	; ([Audio] VanillaVoiceRestoreSeconds), to end head tracking set by FakeDialogueWith.
	npc.ClearLookAt()
endFunction

function InspectTarget(Actor npc, Actor target, String actionId) global
	; Called by chim.dll for a dialogue.action "inspect": npc walks to target, kneels by a dead one,
	; looks, then reports what it saw so the server makes npc comment on it.
	if (!npc || !target || npc.IsDead() || npc.IsInCombat())
		return
	endIf

	npc.SetLookAt(target)
	; PathToReference waits until npc arrives or gives up; a far or unreachable target ends the action.
	if (npc.GetDistance(target) > 128.0)
		if (!npc.PathToReference(target, 1.0) || npc.GetDistance(target) > 256.0)
			Debug.Trace("[CHIM] InspectTarget: could not reach the target")
			npc.ClearLookAt()
			return
		endIf
	endIf
	if (npc.IsDead() || npc.IsInCombat())
		npc.ClearLookAt()
		return
	endIf

	if (target.IsDead())
		; Kneels by the body while searching it.
		Debug.SendAnimationEvent(npc, "IdleSearchingChest")
		Utility.Wait(2.5)
	else
		Utility.Wait(1.0)
	endIf

	bool observed = CHIM_Functions.sendActionObservation(npc, target, actionId)
	Debug.SendAnimationEvent(npc, "IdleForceDefaultState")
	npc.ClearLookAt()
	if (observed)
		CHIM_Functions.requestActionDialogue(npc, actionId)
	endIf
endFunction
