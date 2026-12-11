; Native functions provided by chim.dll (src/skyrim/Papyrus.cpp). CHIM's own scripts and other
; mods call them as global functions, for example: String v = CHIM_Functions.getChimServerVersion()
; Every function declared here must be registered in Papyrus::registerFunctions, and the other way round.
Scriptname CHIM_Functions

; Version of the CHIM server the plugin is connected to, as the server reported it. Returns "unknown"
; while offline, before the server answered, or when the server is older or answered something invalid.
String function getChimServerVersion() Global Native

; Dialogue actions that finish in the game (see docs/design/dialogue-actions.md). actionId is the one
; CHIM passed to the helper that runs the action, such as CHIM_Helpers.InspectTarget.
; Reads what npc sees of target now: the worn gear of a living target, everything a dead one carries.
; False when CHIM has no such action running for these actors.
bool function sendActionObservation(Actor npc, Actor target, String actionId) Global Native
; Sends that observation to the server, so npc comments on it, and ends the action. False when
; nothing was sent.
bool function requestActionDialogue(Actor npc, String actionId) Global Native
; Reads the exact Inspect target and requests its comment in one game task when needed.
function completeInspect(Actor npc, Actor target, String actionId, String helperToken) Global Native
; InspectTarget stopped before it looked. helperToken is the token chim.dll passed into that call.
; reason is "actors_unavailable", "out_of_reach", "interrupted" or "not_game_thread".
; False when no matching inspect was waiting.
bool function notifyInspectFailed(Actor npc, String actionId, String helperToken, String reason) Global Native
; EquipOwnedItem calls this immediately before EquipItem. True only once, for the token chim.dll
; passed for this npc and item. A false result must not equip.
bool function beginEquipGear(Actor npc, Form item, String token) Global Native
; EquipOwnedItem calls this immediately after EquipItem returns. This is the worn read that can
; report that call. An equip event before this return is not that result.
function noteEquipGear(Actor npc, Form item, String token) Global Native
; CastOwnedSpell calls this immediately before Spell.Cast. True only once, for the token,
; caster, knownSpell and target chim.dll passed. A false result must not cast.
bool function beginCastSpell(Actor caster, Spell knownSpell, Actor target, String token) Global Native
; CastOwnedSpell calls this immediately after Spell.Cast returns. This records that return.
; It does not by itself mean the cast was witnessed on the target.
function noteCastSpell(Actor caster, Spell knownSpell, Actor target, String token) Global Native
; OpenInventoryMenu calls this immediately before the donor menu. True only once, for the token,
; npc and kind chim.dll passed. kind 2 is the gift, kind 1 the follower inventory, kind 0 barter.
; A false result must not open a menu.
bool function beginOpenInventory(Actor npc, int kind, String token) Global Native
; ShowTrainingMenu calls this immediately before Game.ShowTrainingMenu. True only once, for the
; token and npc chim.dll passed. A false result must not open the training menu.
bool function beginTraining(Actor npc, String token) Global Native
; ResistOwnedArrest calls this immediately before SetPlayerEnemy and StartCombat. True only once,
; for the token, guard, player and faction chim.dll passed. A false result must not resist.
bool function beginResistArrest(Actor guard, Actor player, Faction crimeFaction, String token) Global Native
; ResistOwnedArrest calls this immediately after StartCombat returns. This is the hostility and
; combat read that can report that call.
Function noteResistArrest(Actor guard, Actor player, Faction crimeFaction, String token) Global Native

; Shared KeepOffset slot. True only when token may call KeepOffsetFromActor on actor toward target.
; The native reports a refusal if it cannot safely check the live actors.
bool function beginApproachIssue(Actor actor, Actor target, String token, String actionId) Global Native
; Call immediately after KeepOffsetFromActor so a later clear can prove this token issued it.
bool function noteApproachIssued(Actor actor, String token) Global Native
; True while token still holds actor on the current load and chain.
bool function approachOwned(Actor actor, String token) Global Native
; True once when token may ClearKeepOffsetFromActor. A false result must not clear.
bool function beginApproachClear(Actor actor, String token) Global Native
; Call immediately after that clear.
function finishApproachClear(Actor actor, String token) Global Native
; ComeCloser finished. chim.dll measures the distance before it will report arrival.
function notifyComeCloser(Actor npc, String token, String reason) Global Native
; CombatAttack, CombatBrawl or CombatSurrender observed reason for token. chim.dll decides the receipt.
function notifyCombatAction(Actor npc, String token, String reason) Global Native
bool function comeCloserCurrent(Actor npc, String token) Global Native
; GiveGoldApproach finished. chim.dll measures the distance before it will move gold.
function notifyGiveGold(Actor npc, String token, String reason) Global Native
bool function giveGoldCurrent(Actor npc, String token) Global Native
; TakeHeldItemFromPlayer finished. chim.dll measures again before the item moves.
function notifyTakeHeldItem(Actor npc, String token, String reason) Global Native
bool function takeHeldItemCurrent(Actor npc, String token) Global Native
; PickUpLooseItem finished. chim.dll measures again before the item moves.
function notifyPickUpItem(Actor npc, String token, String reason) Global Native
bool function pickUpItemCurrent(Actor npc, String token) Global Native
bool function inspectApproachCurrent(Actor npc, String actionId, String token) Global Native

; The chim.ini settings chim.dll uses, for the CHIM MCM. setting is "Section.Key" as in chim.ini, for
; example "Chat.ToggleKey". Only an allowlisted set of settings is readable (see Papyrus.cpp); any other
; name is logged and gives -1.0, false or "". Keys give the code in use now, which setConfigKey may have
; changed; Rechat mode gives the mode in use now; other settings give the value saved by setConfigFlag,
; setConfigNumber or setConfigText this session, else the startup value.
float function getConfigNumber(String setting) Global Native
bool function getConfigFlag(String setting) Global Native
String function getConfigText(String setting) Global Native
; Gives one CHIM key (setting as above, such as "Voice.PushToTalkKey") a DirectInput code from now on,
; without a restart; 0 or -1 unbinds it. Another CHIM key with that code is unbound. Both changes are
; written to chim.ini. Returns 1 when applied and saved, 0 when applied but chim.ini could not be
; written, -1 when refused (not a CHIM key, or a code above 255).
int function setConfigKey(String setting, int keyCode) Global Native
; The built-in default code of a CHIM key; -1 for any other name.
int function getConfigKeyDefault(String setting) Global Native
; Writes one allowlisted on/off setting to chim.ini. It applies the next time the game starts. False
; when the name is not allowlisted or chim.ini could not be written.
bool function setConfigFlag(String setting, bool value) Global Native
; The built-in value of an allowlisted on/off setting.
bool function getConfigFlagDefault(String setting) Global Native
; Writes one editable number (such as "Audio.Volume") to chim.ini, rounded to its step, for the next
; game start; getConfigNumber reports it until then. 1 saved, 0 chim.ini not written, -1 refused (not
; editable, or outside the setting's range or step).
int function setConfigNumber(String setting, float value) Global Native
; The built-in value of an editable number; -1.0 for any other name.
float function getConfigNumberDefault(String setting) Global Native
; "Dialogue.RechatMode" (Off, Tight, Conversational, Group, Random) applies at once and is saved;
; "Connection.ApiUrl" (http://) and "Connection.SocketUrl" (http:// or ws://; "" = made from ApiUrl)
; are saved for the next game start. 2 applied and saved, 3 applied but not saved, 1 saved for the
; next start, 0 chim.ini not written, -1 refused, -2 https or wss, which chim.dll cannot use.
int function setConfigText(String setting, String value) Global Native
; The built-in value of an editable text setting.
String function getConfigTextDefault(String setting) Global Native

; Live status for the CHIM MCM. "version (commit)" of the running chim.dll; "" means chim.dll is not
; loaded, because a missing native function returns "".
String function getPluginVersion() Global Native
; True while the server socket is open and the server's welcome message arrived.
bool function isServerConnected() Global Native
; True when the optional mod's DLL is loaded: "PrismaUI" or "BetterFacialAnimations".
bool function isDependencyLoaded(String dependency) Global Native

; Send All Factions (CHIM MCM, Status page): starts sending every faction of the load order to the
; server in acknowledged batches, unless it already runs. Returns how many factions it sends; 0 when
; none are loaded and it ended at once. The export goes on without the caller.
int function startFactionExport() Global Native
; [running, total, sent, stored, refused, succeeded] of the current or last faction export; flags are 0 or 1.
int[] function getFactionExportProgress() Global Native
; The progress line, or the final summary once the export ended.
String function getFactionExportMessage() Global Native

; A pending native capture owns the request ID and receives the journal counters.
Function reportSkyrimStats(String requestId, Int[] values) Global Native

; RentRoomGrant calls this immediately before the stock timer. True only once, for this session's
; token, innkeeper and bed. A false result must not register, set Variable09, or assign the bed.
bool function beginRentRoomGrant(Actor innkeeper, ObjectReference bed, String token) Global Native
; Rechecks the token and current save before a helper makes another mutation after yielding.
bool function canContinueRentRoomMutation(Actor innkeeper, ObjectReference bed, String token, bool rollback) Global Native
; Queues grant proof for the game thread. proved is the helper's checked result. This does not
; charge, write the bed, or change the timer.
function noteRentRoomGrant(Actor innkeeper, ObjectReference bed, String token, bool proved) Global Native
; RentRoomRollback calls this before it restores ownership. True only once, while
; this session still owns the token, innkeeper and bed. A false result must not restore ownership.
bool function beginRentRoomRollback(Actor innkeeper, ObjectReference bed, String token) Global Native
; Queues rollback proof for the game thread. proved is the helper's checked result. This does not
; write the bed or change the timer.
function noteRentRoomRollback(Actor innkeeper, ObjectReference bed, String token, bool proved) Global Native
; HireCarriageTravel calls this on the game thread immediately before Game.FastTravel. True only
; once, for the driver, destination and token chim.dll passed. A false result must not fast travel.
; This does not speak, take payment, or move anyone.
bool function beginHireCarriageTravel(Actor driver, ObjectReference destination, String token) Global Native
; Records the helper's travel call. The client checks the player's arrival separately.
function noteHireCarriageTravel(Actor driver, ObjectReference destination, String token) Global Native
; MakeFollower calls this immediately before DialogueFollowerScript.SetFollower. True only once,
; for the npc and token chim.dll passed. A false result must not recruit.
bool function beginMakeFollower(Actor npc, String token) Global Native
; MakeFollower calls this immediately after SetFollower returns. This records that call.
function noteMakeFollower(Actor npc, String token) Global Native
; LetterCourierTrip asks this while its courier walks. True while chim.dll still waits for this trip
; in the load being played; false makes the helper send the courier away.
bool function letterCourierCurrent(String token) Global Native
; The courier reached the player. chim.dll takes the fee into the courier's inventory on the game
; thread and answers the server collected. Nothing is charged for a trip that already ended.
function letterCourierArrived(Actor courier, String token) Global Native
; The courier could not appear or could not reach the player. The server sends the letters without the fee.
function letterCourierFailed(String token, String reason) Global Native

; Integration for other mods (docs/mod-integration.md). The four natives below are deprecated aliases of
; CHIM_API.SendContextEvent, RequestComment, SetMouthBusy and IsMouthBusy (docs/extensions/game-api.md): each
; does what the new call does and logs one warning per game load. New mods call CHIM_API.
; Sends a context event of a CHIM server extension, so NPCs know what happens. eventType is
; "ext.<extension id>.<name>" and the extension must declare it and be enabled on the server.
; actors[i] takes roles[i] (both arrays the same length, at most 16; None entries are skipped).
; payloadJson is a JSON object with the extension's fields, "text" at least (the line NPCs read).
; NPCs near the player are added as witnesses, as for a spoken line. True when the event was queued.
bool function sendContextEvent(String eventType, Actor[] actors, String[] roles, String payloadJson) Global Native
; Asks speaker for one unprompted line about a CHIM server extension's event ("ext.<extension id>.<name>").
; The extension writes the prompt on the server from detailsJson (a small JSON object, "" for none).
; The line follows the automatic comment rules: nothing while the player talks, another line plays or
; a fight goes on, and the speaker must be a registered NPC near the player. True when the attempt was
; queued; the game or the server may still skip it.
bool function requestExtensionComment(String eventType, Actor speaker, String detailsJson) Global Native
; Marks npc's mouth as busy (true) or free (false), for example while an animation uses it. Its AI
; lines wait for the mouth to be free, up to [Audio] MouthBusyWaitSeconds in chim.ini, and are
; skipped after that. Marks end when another save is loaded.
function setMouthBusy(Actor npc, bool busy) Global Native
; True while npc is marked mouth-busy.
bool function isMouthBusy(Actor npc) Global Native
; True while token is the look-at chim.dll wants on npc now. Used by CHIM_Helpers.LookAtTracked.
bool function headTrackingCurrent(Actor npc, int token) Global Native
; LetterNoteToCourier gave the note of token to the vanilla courier.
function letterNoteHandedOff(String token) Global Native
; LetterNoteToCourier could not place the note or reach the vanilla courier; the server's next call places it again.
function letterNoteFailed(String token, String reason) Global Native
