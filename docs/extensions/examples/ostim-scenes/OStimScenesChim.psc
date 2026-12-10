Scriptname OStimScenesChim Hidden
{Example CHIM extension script for the ostim-scenes worked example. It reports scene starts and
ends to CHIM and runs the declared action offer_embrace. Spec: docs/extensions/}

; Called by the author's scene-start hook (for example a player alias script).
; Holds the partner's mouth, marks them busy and records the event.
Function OnSceneStart(Actor partner, String sceneName) Global
    If !CHIM_API.IsExtensionEnabled("ostim-scenes", "1.0.0")
        Return
    EndIf
    CHIM_API.SetMouthBusy(partner, True)
    CHIM_API.SetActorState(partner, "ostim-scenes.in_scene", "{\"text\":\"the player\"}", 600)
    ; Names are inserted as written; a name with a quote would need escaping.
    String text = partner.GetDisplayName() + " and the player shared a private moment."
    SendSceneEvent("ext.ostim-scenes.scene_started", partner, \
        "{\"text\":\"" + text + "\",\"scene\":\"" + sceneName + "\",\"intensity\":1}")
EndFunction

; Called by the author's scene-end hook. Releases the partner, records the end and asks for a
; short comment.
Function OnSceneEnd(Actor partner, String sceneName) Global
    If !CHIM_API.IsExtensionEnabled("ostim-scenes", "1.0.0")
        Return
    EndIf
    CHIM_API.SetMouthBusy(partner, False)
    CHIM_API.ClearActorState(partner, "ostim-scenes.in_scene")
    String text = "A private moment between " + partner.GetDisplayName() + " and the player ended."
    SendSceneEvent("ext.ostim-scenes.scene_ended", partner, \
        "{\"text\":\"" + text + "\",\"scene\":\"" + sceneName + "\"}")
    CHIM_API.RequestComment(partner, "ext.ostim-scenes.after_scene", \
        "{\"scene\":\"" + sceneName + "\",\"mood\":\"warm\"}")
EndFunction

; Sends one context event with the partner in the "partner" role.
Function SendSceneEvent(String eventType, Actor partner, String payloadJson) Global
    Actor[] actors = new Actor[1]
    actors[0] = partner
    String[] roles = new String[1]
    roles[0] = "partner"
    CHIM_API.SendContextEvent(eventType, actors, roles, payloadJson)
EndFunction

; Declared action entry point from data/actions.json. CHIM calls it; no registration is needed.
; Must report back with CHIM_API.CompleteRequest within 15 seconds.
Function OnChimAction(String requestId, String actionId, Actor akActor, ObjectReference akTarget, Form akItem, Float afValue) Global
    If actionId != "ostim_scenes:offer_embrace"
        CHIM_API.CompleteRequest(requestId, "skipped", "unknown action")
        Return
    EndIf
    Bool started = False ; start the embrace scene between akActor and akTarget here
    If started
        CHIM_API.CompleteRequest(requestId, "succeeded", "")
    Else
        CHIM_API.CompleteRequest(requestId, "failed", "scene did not start")
    EndIf
EndFunction
