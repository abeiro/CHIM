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

; Clears KeepOffsetFromActor only when chim.dll still assigns token to npc on this load and chain.
; Does not remove a package. EvaluatePackage runs only after that clear, so the actor's current
; package (companion or Background Life) is left in place and simply runs again.
bool function ReleaseOwnedApproach(Actor npc, String token) global
	if (!npc || !CHIM_Functions.beginApproachClear(npc, token))
		return false
	endIf
	npc.ClearKeepOffsetFromActor()
	npc.EvaluatePackage()
	CHIM_Functions.finishApproachClear(npc, token)
	return true
endFunction

function InspectTarget(Actor npc, Actor target, String actionId, String helperToken) global
	; Called by chim.dll for a dialogue.action "inspect": npc walks to target, kneels by a dead one,
	; looks, then reports what it saw so the server makes npc comment on it. helperToken is echoed
	; only when this call stops before that look, so chim.dll can match the failure to this call.
	; The walk uses the shared approach slot. Clear happens only inside ReleaseOwnedApproach.
	if (!npc || !target || npc.IsDead() || npc.IsInCombat())
		CHIM_Helpers.ReleaseOwnedApproach(npc, helperToken)
		Debug.Trace("[CHIM] InspectTarget " + actionId + ": actor unavailable")
		CHIM_Functions.notifyInspectFailed(npc, actionId, helperToken, "actors_unavailable")
		return
	endIf
	Debug.Trace("[CHIM] InspectTarget " + actionId + ": start, distance " + npc.GetDistance(target))
	if (!CHIM_Functions.inspectApproachCurrent(npc, actionId, helperToken))
		CHIM_Helpers.ReleaseOwnedApproach(npc, helperToken)
		return
	endIf

	npc.SetLookAt(target)
	; Close enough (about 5 m, 384 units) to look without walking. Farther, KeepOffsetFromActor moves
	; npc without blocking this script, and the walk is bounded to 15 s. 160 stops the wait; 512 is
	; still close enough to look. Those three numbers match ActorApproach.
	if (npc.GetDistance(target) > 384.0)
		if (!CHIM_Functions.beginApproachIssue(npc, target, helperToken, actionId))
			Debug.Trace("[CHIM] InspectTarget " + actionId + ": approach not ours")
			CHIM_Helpers.ReleaseOwnedApproach(npc, helperToken)
			if (npc.IsDead() || npc.IsInCombat())
				CHIM_Functions.notifyInspectFailed(npc, actionId, helperToken, "interrupted")
			else
				CHIM_Functions.notifyInspectFailed(npc, actionId, helperToken, "out_of_reach")
			endIf
			npc.ClearLookAt()
			return
		endIf
		npc.KeepOffsetFromActor(target, 0.0, -80.0, 0.0, 0.0, 0.0, 0.0, 50.0, 20.0)
		CHIM_Functions.noteApproachIssued(npc, helperToken)
		float waited = 0.0
		while (waited < 15.0 && npc.GetDistance(target) > 160.0 && !npc.IsDead() && !npc.IsInCombat() && CHIM_Functions.approachOwned(npc, helperToken) && CHIM_Functions.inspectApproachCurrent(npc, actionId, helperToken))
			Utility.Wait(0.5)
			waited += 0.5
		endWhile
	endIf
	bool released = CHIM_Helpers.ReleaseOwnedApproach(npc, helperToken)
	if (!CHIM_Functions.inspectApproachCurrent(npc, actionId, helperToken))
		if (released)
			npc.ClearLookAt()
		endIf
		return
	endIf
	if (npc.GetDistance(target) > 512.0)
		Debug.Trace("[CHIM] InspectTarget " + actionId + ": could not reach the target, distance " + npc.GetDistance(target))
		npc.ClearLookAt()
		CHIM_Functions.notifyInspectFailed(npc, actionId, helperToken, "out_of_reach")
		return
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

function ComeCloser(Actor npc, Actor player, String token) global
	; Walks npc toward the player with the same bounded KeepOffsetFromActor as InspectTarget.
	; Does not take a package. chim.dll reports arrival only after it measures the distance itself.
	if (!npc || !player || !token)
		CHIM_Functions.notifyComeCloser(npc, token, "actors_unavailable")
		return
	endIf
	Debug.Trace("[CHIM] ComeCloser " + token + ": start, distance " + npc.GetDistance(player))
	if (!CHIM_Functions.comeCloserCurrent(npc, token))
		CHIM_Helpers.ReleaseOwnedApproach(npc, token)
		CHIM_Functions.notifyComeCloser(npc, token, "interrupted")
		return
	endIf
	if (npc.IsDead() || npc.IsInCombat())
		CHIM_Helpers.ReleaseOwnedApproach(npc, token)
		CHIM_Functions.notifyComeCloser(npc, token, "interrupted")
		return
	endIf
	if (npc.GetDistance(player) <= 384.0)
		CHIM_Helpers.ReleaseOwnedApproach(npc, token)
		CHIM_Functions.notifyComeCloser(npc, token, "arrived")
		return
	endIf
	if (!CHIM_Functions.beginApproachIssue(npc, player, token, ""))
		CHIM_Helpers.ReleaseOwnedApproach(npc, token)
		if (npc.IsDead() || npc.IsInCombat())
			CHIM_Functions.notifyComeCloser(npc, token, "interrupted")
		else
			CHIM_Functions.notifyComeCloser(npc, token, "movement_held")
		endIf
		return
	endIf
	npc.KeepOffsetFromActor(player, 0.0, -80.0, 0.0, 0.0, 0.0, 0.0, 50.0, 20.0)
	CHIM_Functions.noteApproachIssued(npc, token)
	float waited = 0.0
	while (waited < 15.0 && npc.GetDistance(player) > 160.0 && !npc.IsDead() && !npc.IsInCombat() && CHIM_Functions.approachOwned(npc, token) && CHIM_Functions.comeCloserCurrent(npc, token))
		Utility.Wait(0.5)
		waited += 0.5
	endWhile
	if (!CHIM_Helpers.ReleaseOwnedApproach(npc, token))
		Debug.Trace("[CHIM] ComeCloser " + token + ": offset no longer ours")
		return
	endIf
	if (npc.IsDead() || npc.IsInCombat())
		CHIM_Functions.notifyComeCloser(npc, token, "interrupted")
		return
	endIf
	CHIM_Functions.notifyComeCloser(npc, token, "arrived")
endFunction

function Toast(Actor npc, String token) global
	; Requests the donor ScriptProxy idles: 0x0010528A, then 0x00103656.
	; The second request runs only while chim.dll still owns this token. PlayIdle's return is
	; passed through as accepted or refused. It does not mean the idle finished.
	; Speech still uses FakeDialogueWith with no body idle. This function owns these two requests.
	if (!npc || !token)
		CHIM_Functions.notifyToast(npc, token, "cancelled")
		return
	endIf
	if (!CHIM_Functions.toastCurrent(npc, token))
		CHIM_Functions.notifyToast(npc, token, "cancelled")
		return
	endIf
	Idle startIdle = Game.GetForm(0x0010528A) as Idle
	Idle releaseIdle = Game.GetForm(0x00103656) as Idle
	if (!startIdle || !releaseIdle)
		Debug.Trace("[CHIM] Toast " + token + ": idle missing")
		CHIM_Functions.notifyToast(npc, token, "idle_missing")
		return
	endIf
	bool started = npc.PlayIdle(startIdle)
	if (!CHIM_Functions.noteToastIdle(npc, token, 0x0010528A, started))
		CHIM_Functions.notifyToast(npc, token, "cancelled")
		return
	endIf
	Debug.Trace("[CHIM] Toast " + token + ": start requested " + started)
	float waited = 0.0
	Utility.Wait(0.5)
	waited += 0.5
	while (waited < 45.0 && CHIM_Functions.toastCurrent(npc, token) && !CHIM_Functions.toastMayRelease(npc, token))
		Utility.Wait(0.5)
		waited += 0.5
	endWhile
	if (!CHIM_Functions.toastCurrent(npc, token))
		if (CHIM_Functions.toastStopOwned(npc, token))
			bool stopped = npc.PlayIdle(releaseIdle)
			CHIM_Functions.noteToastIdle(npc, token, 0x00103656, stopped)
			Debug.Trace("[CHIM] Toast " + token + ": release requested after cancel " + stopped)
		endIf
		CHIM_Functions.notifyToast(npc, token, "cancelled")
		return
	endIf
	if (!CHIM_Functions.toastMayRelease(npc, token))
		CHIM_Functions.notifyToast(npc, token, "cancelled")
		return
	endIf
	bool released = npc.PlayIdle(releaseIdle)
	if (CHIM_Functions.noteToastIdle(npc, token, 0x00103656, released))
		Debug.Trace("[CHIM] Toast " + token + ": release requested " + released)
		CHIM_Functions.notifyToast(npc, token, "dispatched")
		return
	endIf
	CHIM_Functions.notifyToast(npc, token, "cancelled")
endFunction
