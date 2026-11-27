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

function InspectTarget(Actor npc, Actor target, String actionId, String helperToken) global
	; Called by chim.dll for a dialogue.action "inspect": npc walks to target, kneels by a dead one,
	; looks, then reports what it saw so the server makes npc comment on it. helperToken is echoed
	; only when this call stops before that look, so chim.dll can match the failure to this call.
	if (!npc || !target || npc.IsDead() || npc.IsInCombat())
		Debug.Trace("[CHIM] InspectTarget " + actionId + ": actor unavailable")
		CHIM_Functions.notifyInspectFailed(npc, actionId, helperToken, "actors_unavailable")
		return
	endIf
	Debug.Trace("[CHIM] InspectTarget " + actionId + ": start, distance " + npc.GetDistance(target))

	npc.SetLookAt(target)
	; Close enough (about 5 m) to look without walking. Farther, KeepOffsetFromActor moves npc without
	; blocking this script (PathToReference can wait forever on an NPC held by a follow package or a
	; conversation), and the walk is bounded to 15 s.
	if (npc.GetDistance(target) > 384.0)
		npc.KeepOffsetFromActor(target, 0.0, -80.0, 0.0, 0.0, 0.0, 0.0, 50.0, 20.0)
		float waited = 0.0
		while (waited < 15.0 && npc.GetDistance(target) > 160.0 && !npc.IsDead() && !npc.IsInCombat())
			Utility.Wait(0.5)
			waited += 0.5
		endWhile
		npc.ClearKeepOffsetFromActor()
		npc.EvaluatePackage()
		if (npc.GetDistance(target) > 512.0)
			Debug.Trace("[CHIM] InspectTarget " + actionId + ": could not reach the target, distance " + npc.GetDistance(target))
			npc.ClearLookAt()
			CHIM_Functions.notifyInspectFailed(npc, actionId, helperToken, "out_of_reach")
			return
		endIf
	endIf
	if (npc.IsDead() || npc.IsInCombat())
		Debug.Trace("[CHIM] InspectTarget " + actionId + ": interrupted")
		npc.ClearLookAt()
		CHIM_Functions.notifyInspectFailed(npc, actionId, helperToken, "interrupted")
		return
	endIf
	Debug.Trace("[CHIM] InspectTarget " + actionId + ": arrived, target dead " + target.IsDead())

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
	Debug.Trace("[CHIM] InspectTarget " + actionId + ": observed " + observed)
	if (observed)
		CHIM_Functions.requestActionDialogue(npc, actionId)
	endIf
endFunction
