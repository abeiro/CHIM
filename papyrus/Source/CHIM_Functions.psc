; Native functions provided by chim.dll (src/skyrim/Papyrus.cpp). CHIM's own scripts and other
; mods call them as global functions, for example: String v = CHIM_Functions.getChimServerVersion()
; Every function declared here must be registered in Papyrus::registerFunctions, and the other way round.
Scriptname CHIM_Functions

; Version of the CHIM server the plugin talks to. Stub: returns "unknown" until the server
; reports its version to the plugin.
String function getChimServerVersion() Global Native

; Dialogue actions that finish in the game (see docs/design/dialogue-actions.md). actionId is the one
; CHIM passed to the helper that runs the action, such as CHIM_Helpers.InspectTarget.
; Reads what npc sees of target now: the worn gear of a living target, everything a dead one carries.
; False when CHIM has no such action running for these actors.
bool function sendActionObservation(Actor npc, Actor target, String actionId) Global Native
; Sends that observation to the server, so npc comments on it, and ends the action. False when
; nothing was sent.
bool function requestActionDialogue(Actor npc, String actionId) Global Native
