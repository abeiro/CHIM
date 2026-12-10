Scriptname CHIM_API Hidden
{Shared game API for CHIM extensions, game API 1, level 0. Provided by chim.dll (CHIM 4) and
CHIMTurbo.dll (CHIM Turbo). This file is the source of truth in CHIM_4 docs/extensions/; both
products ship an identical copy. Spec: docs/extensions/game-api.md}

; ----- Host -----

; Returns the game API major version (1), or 0 when no CHIM host DLL is loaded.
Int Function GetApiVersion() Global Native

; Returns the additive feature level within the major version. Starts at 0.
Int Function GetApiLevel() Global Native

; Returns "chevo" under CHIM 4 or "turbo" under CHIM Turbo. Empty when no host is loaded.
String Function GetHost() Global Native

; ----- Context events and comments -----

; Records one context event of an extension type "ext.<id>.<name>". actors and roles have the same
; length, at most 16. payloadJson is a JSON object of at most 16 KiB with a "text" of 1 to 512 bytes.
; Returns True when the event was queued.
Bool Function SendContextEvent(String eventType, Actor[] actors, String[] roles, String payloadJson) Global Native

; Asks speaker for one unprompted line. commentId is "ext.<id>.<name>" from data/comments.json.
; detailsJson is a JSON object of at most 2 KiB, or "". Returns True when the attempt was queued.
Bool Function RequestComment(Actor speaker, String commentId, String detailsJson) Global Native

; ----- Busy mouth -----

; Marks or clears an actor whose mouth an animation uses. Marks are forgotten on game load.
Function SetMouthBusy(Actor npc, Bool busy) Global Native

; Returns True while npc is marked busy.
Bool Function IsMouthBusy(Actor npc) Global Native

; ----- Dynamic actions (registered at run time) -----

; Registers an Interact action "namespace:action" handled by handler. Returns 1 registered,
; 2 updated, or a negative error code (see game-api.md).
Int Function RegisterAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native

; Registers an action NPCs may choose in dialogue. Same arguments and codes as RegisterAction.
Int Function RegisterDialogueAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native

; Removes an action registered by handler. Returns True when it was removed.
Bool Function UnregisterAction(Form handler, String actionId) Global Native

; Returns True while the request is open for handler.
Bool Function IsActionPending(Form handler, String requestId, Int step) Global Native

; Reports the outcome of a dynamic action. status is succeeded, failed, skipped or unknown.
; detail is at most 200 bytes. Exactly one call per request returns True.
Bool Function CompleteAction(Form handler, String requestId, Int step, String status, String detail) Global Native

; ----- Declared actions (data/actions.json) -----

; Reports the outcome of a declared action dispatched to OnChimAction. Same status words, detail
; limit and 15-second deadline as CompleteAction. Exactly one call per request returns True.
Bool Function CompleteRequest(String requestId, String status, String detail) Global Native

; ----- Extension status -----

; Returns 0 absent, 1 pending sync, 2 enabled, 3 disabled by the player, 4 incompatible, 5 failed,
; 6 missing a required plugin.
Int Function GetExtensionStatus(String id) Global Native

; Returns the version the host knows for id, or "" when absent.
String Function GetExtensionVersion(String id) Global Native

; Returns True when id is enabled (status 2) and its version is at least minVersion ("" = any).
Bool Function IsExtensionEnabled(String id, String minVersion) Global Native
