Scriptname CHIM_API Hidden
{Game API for CHIM 4 plugins, game API 1, level 2. chim.dll registers these natives from build step 3.
Compile against this file; never ship CHIM_API.pex, the CHIM 4 mod ships it.
Spec: docs/extensions/game-api.md}

; ----- Host -----

; Returns 1, or 0 when chim.dll is not loaded.
Int Function GetApiVersion() Global Native

; Returns the additive level within version 1. Level 0 is the first release.
Int Function GetApiLevel() Global Native

; ----- Events and comments -----

; Records one context event "ext.<id>.<name>" declared by an enabled extension. actors and roles have
; the same length, at most 16. payloadJson is a JSON object of at most 16 KiB with a "text".
; Returns True when queued.
Bool Function SendContextEvent(String eventType, Actor[] actors, String[] roles, String payloadJson) Global Native

; Asks speaker for one unprompted line about an extension event. The extension writes the prompt on
; the server. detailsJson is a JSON object of at most 2 KiB, or "". Returns True when queued.
; Level 2: every True return ends with mod event CHIM_ExtensionCommentResult (sender = speaker,
; strArg = JSON with extension_id, event, status, reason; numArg 1 spoken, 0 skipped, -1 failed).
Bool Function RequestComment(Actor speaker, String eventType, String detailsJson) Global Native

; Level 2: RequestComment whose line may be asked for and played while the player or speaker fights.
Bool Function RequestCommentInCombat(Actor speaker, String eventType, String detailsJson) Global Native

; ----- Busy mouth and overrides -----

; Marks or clears an NPC whose mouth an animation uses. The server is told. Marks end on load.
Function SetMouthBusy(Actor npc, Bool busy) Global Native

; Returns True while npc is marked busy.
Bool Function IsMouthBusy(Actor npc) Global Native

; Starts a scoped override: key "mute", "busy", "listen_distance" or "comment_cooldown". Ends on
; EndOverride, a game load or a cell change. Returns True when applied.
Bool Function BeginOverride(Actor npc, String key, String value, String scopeId) Global Native

; Ends every override started with scopeId. Returns True when one was active.
Bool Function EndOverride(String scopeId) Global Native

; ----- NPC control -----

; Stops CHIM's companion orders, Background Life driving and schedule tasks for npc until ResumeActor
; or a game load. Returns True when released.
Bool Function ReleaseActor(Actor npc, String scopeId) Global Native

; Gives control back to CHIM for the NPC released with scopeId. Returns True when one was released.
Bool Function ResumeActor(String scopeId) Global Native

; ----- Player confirmation -----

; Shows Allow and Cancel with text. The answer arrives as mod event CHIM_Confirmed (strArg = token,
; numArg 1 allowed, 0 cancelled, -1 timed out). Returns False when the prompt cannot be shown.
Bool Function Confirm(Actor npc, String text, String token) Global Native

; ----- Extension status and settings -----

; Returns 0 absent, 1 pending, 2 enabled, 3 disabled by the player, 4 incompatible, 5 failed,
; 6 missing a required plugin.
Int Function GetExtensionStatus(String id) Global Native

; Returns the version the game knows for id, or "".
String Function GetExtensionVersion(String id) Global Native

; Returns True when id is enabled and at least minVersion ("" = any version).
Bool Function IsExtensionEnabled(String id, String minVersion) Global Native

; Returns the current value of an extension setting as text, or "" when unknown.
String Function GetExtensionSetting(String id, String key) Global Native

; ----- Live actor state -----

; Shows a short fact (1-160 characters) about npc in nearby NPCs' prompts for ttlSeconds (1-3600).
; key is "<extension id>.<name>". npc may be the player (chevo 1.12+). Returns True when set.
Bool Function SetActorState(Actor npc, String key, String text, Int ttlSeconds) Global Native

; Removes a fact set by SetActorState. Returns True when it was set.
Bool Function ClearActorState(Actor npc, String key) Global Native

; ----- Actions -----

; Reports the outcome of an extension action chim.dll passed to <script>.OnChimAction. status is
; succeeded, failed, skipped or unknown; detail at most 200 bytes. Exactly one call returns True.
Bool Function CompleteRequest(String requestId, String status, String detail) Global Native

; Same as CHIMInteractExtensions: registers a Papyrus-handled action for the current load.
Int Function RegisterAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native

; Same as CHIMInteractExtensions: registers an action NPCs may choose in dialogue.
Int Function RegisterDialogueAction(Form handler, String actionId, String description, Int targetFlags, Int itemRequirement, Float minValue, Float maxValue, Bool wholeNumber) Global Native

; Same as CHIMInteractExtensions: removes an action registered by handler.
Bool Function UnregisterAction(Form handler, String actionId) Global Native

; Same as CHIMInteractExtensions: True while the request step is open for handler.
Bool Function IsActionPending(Form handler, String requestId, Int step) Global Native

; Same as CHIMInteractExtensions: reports the outcome of a registered action.
Bool Function CompleteAction(Form handler, String requestId, Int step, String status, String detail) Global Native

; ----- Player surroundings and input (level 1) -----

; Returns how many living actors within radius game units of the player are hostile to the player or in
; combat. radius is 1 to 8192. Returns -1 for a radius out of range or while no game is loaded.
Int Function GetHostilesNearPlayer(Float radius) Global Native

; Returns True while a CHIM window (chat, prompts, menus) has the keyboard, so hotkeys should not act.
Bool Function IsInputCaptured() Global Native
