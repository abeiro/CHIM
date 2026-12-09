; CHIM page in SkyUI's Mod Configuration Menu. Configuration pages show the settings chim.dll uses,
; and the Status page shows the plugin's state when the page was opened. Every value comes from the
; CHIM_Functions getters.
; Editable here:
; - Keys (Controls page): a new key applies at once, without a restart, through setConfigKey, which
;   also writes the line back into chim.ini. SkyUI's conflict prompt guards keys of the game and other
;   mods; a key another CHIM control has is moved after asking, since no two CHIM keys share a code.
;   The unmap button unbinds a key and Default restores its built-in key.
; - On/off settings: saved to chim.ini through setConfigFlag and applied the next time the game starts.
; Numbers, text and status rows stay read-only (disabled), so chim.ini is edited for those while Skyrim
; is closed.
; It overrides SkyUI's OnConfigManagerReady, which SkyUI's SDK copy of SKI_ConfigBase.psc leaves
; out, so it compiles against SkyUI's full script sources (see docs/build-and-deploy.md).
Scriptname CHIM_MCMConfig extends SKI_ConfigBase

; Name of this menu in the MCM list. CHIM.esp sets no ModName on the quest, and SkyUI does not
; list a menu registered under an empty name.
string property MOD_NAME = "CHIM" autoReadonly

string property PAGE_CONTROLS = "Controls" autoReadonly
string property PAGE_VOICE = "Voice & Audio" autoReadonly
string property PAGE_DIALOGUE = "Dialogue & HUD" autoReadonly
string property PAGE_WORLD = "NPCs & World" autoReadonly
string property PAGE_STATUS = "Status" autoReadonly
; Most options one page shows; the help lookup has room for this many. Papyrus array sizes must be
; literals, so OnPageReset repeats this number.
int property MAX_PAGE_OPTIONS = 32 autoReadonly

; Help text of each option on the current page, by option ID; rebuilt on every page reset.
int[] helpOptions
string[] helpTexts
int helpCount

; Key options of the current page: option ID, chim.ini name and label; rebuilt on every page reset.
int[] keyOptions
string[] keySettings
string[] keyLabels
int keyCount

; On/off options of the current page: option ID and chim.ini name; rebuilt on every page reset.
int[] flagOptions
string[] flagSettings
int flagCount

; A new game: SkyUI runs this once, from OnInit and before it listens for the menu manager, so the
; name set here is the one the menu is first registered under.
event OnConfigInit()
	if ModName == ""
		ModName = MOD_NAME
	endif
	SetPages()
endEvent

; SkyUI's manager sends this every few seconds; the base script registers the menu on the first one
; and ignores the rest. Saves made with the earlier placeholder ran OnConfigInit without a name, so
; the manager may hold this menu under the empty name and hands that entry back on every later
; registration. Only then is this menu's own entry removed and registered again under MOD_NAME;
; other mods' menus are left as they are. A menu that already has a name is left alone.
event OnConfigManagerReady(string a_eventName, string a_strArg, float a_numArg, Form a_sender)
	if ModName == ""
		SKI_ConfigManager manager = a_sender as SKI_ConfigManager
		if manager == none
			return
		endif
		; -2 means the manager is busy; its next ready event tries again.
		if manager.UnregisterMod(self) == -2
			return
		endif
		ModName = MOD_NAME
		; Forgets the manager the unnamed entry was made with, so the base script registers again.
		OnConfigManagerReset(a_eventName, a_strArg, a_numArg, a_sender)
		Debug.Trace("CHIM_MCMConfig: registering again as " + MOD_NAME + "; the earlier registration had no name.")
	endif
	parent.OnConfigManagerReady(a_eventName, a_strArg, a_numArg, a_sender)
endEvent

; Existing saves ran OnConfigInit with the earlier placeholder, which set no pages, and do not run it
; again. Setting the pages each time the menu opens gives every save the same page order.
event OnConfigOpen()
	SetPages()
endEvent

; Builds one page. SkyUI passes "" before a page is chosen, so Controls is the landing page.
event OnPageReset(string a_page)
	helpOptions = new int[32]
	helpTexts = new string[32]
	helpCount = 0
	keyOptions = new int[32]
	keySettings = new string[32]
	keyLabels = new string[32]
	keyCount = 0
	flagOptions = new int[32]
	flagSettings = new string[32]
	flagCount = 0
	SetCursorFillMode(TOP_TO_BOTTOM)

	if CHIM_Functions.getPluginVersion() == ""
		; Native getters are missing, so every value would be a default and not the real setting.
		AddHeaderOption("CHIM")
		AddHelp(AddTextOption("chim.dll", "Not loaded", OPTION_FLAG_DISABLED), "chim.dll is not loaded, so CHIM settings and status cannot be read. Check that SKSE and the CHIM plugin are installed.")
	elseif a_page == "" || a_page == PAGE_CONTROLS
		ShowControls()
	elseif a_page == PAGE_VOICE
		ShowVoice()
	elseif a_page == PAGE_DIALOGUE
		ShowDialogue()
	elseif a_page == PAGE_WORLD
		ShowWorld()
	elseif a_page == PAGE_STATUS
		ShowStatus()
	endif
endEvent

; Shows the help text recorded for the highlighted option.
event OnOptionHighlight(int a_option)
	int i = 0
	while i < helpCount
		if helpOptions[i] == a_option
			SetInfoText(helpTexts[i])
			return
		endif
		i += 1
	endWhile
endEvent

; A key option got a new key from SkyUI's key dialog, or the unmap button (-1).
event OnOptionKeyMapChange(int a_option, int a_keyCode, string a_conflictControl, string a_conflictName)
	int index = KeyIndex(a_option)
	if index >= 0
		RequestKey(index, a_keyCode, a_conflictControl, a_conflictName)
	endif
endEvent

; Default on a key restores its built-in key, which may be none.
event OnOptionDefault(int a_option)
	int index = KeyIndex(a_option)
	if index < 0
		return
	endif
	int defaultCode = CHIM_Functions.getConfigKeyDefault(keySettings[index])
	if defaultCode < 0
		return
	endif
	string conflictControl = ""
	if defaultCode > 0
		conflictControl = Input.GetMappedControl(defaultCode)
	endif
	RequestKey(index, defaultCode, conflictControl, "")
endEvent

; Selecting an on/off setting switches it and saves it to chim.ini for the next game start.
event OnOptionSelect(int a_option)
	int i = 0
	while i < flagCount
		if flagOptions[i] == a_option
			bool value = !CHIM_Functions.getConfigFlag(flagSettings[i])
			if CHIM_Functions.setConfigFlag(flagSettings[i], value)
				SetToggleOptionValue(a_option, value)
			else
				ShowMessage("CHIM could not save this setting to chim.ini. Check that the file is not read-only.", false)
			endif
			return
		endif
		i += 1
	endWhile
endEvent

; Lets SkyUI warn other mods' menus about a key CHIM uses.
string function GetCustomControl(int a_keyCode)
	return KeyOwner(a_keyCode, "")
endFunction

; Page order: Controls first, Status last.
function SetPages()
	Pages = new string[5]
	Pages[0] = PAGE_CONTROLS
	Pages[1] = PAGE_VOICE
	Pages[2] = PAGE_DIALOGUE
	Pages[3] = PAGE_WORLD
	Pages[4] = PAGE_STATUS
endFunction

; Keys that open CHIM's windows and tools, and the keys that act on the NPC under the crosshair.
function ShowControls()
	AddHeaderOption("Chat & Tools")
	AddKey("CHIM Menu", "Menu.ToggleKey", "Opens and closes the CHIM menu while you play. The titles of the chat and Utilities windows open it too.")
	AddKey("Chat", "Chat.ToggleKey", "Opens the CHIM chat window.")
	AddKey("Context Window", "Chat.ContextKey", "Shows or hides the Recent Context viewer while you play, like the switch in the CHIM menu.")
	AddKey("Utilities", "Utilities.ToggleKey", "Opens the Utilities window, such as Export game voices.")
	AddKey("Push-to-Talk", "Voice.PushToTalkKey", "Hold while speaking to the NPC under the crosshair or the nearest one.")
	AddKey("Open Mic", "Voice.OpenMicKey", "Press to mute or unmute open mic; hold to calibrate. Open mic also needs the server's open mic setting. Unbinding it turns open mic off fully only after the game restarts.")
	AddKey("Soulgaze", "Soulgaze.Key", "Captures the game window for the server to look at. Unbound turns Soulgaze off, chat menu included.")
	AddFlag("Soulgaze Gestures", "Soulgaze.Gestures", "Tap: store this place's look. Double-tap: the crosshair NPC's look and portrait. Hold: the NPC comments. Off: every press comments.")

	SetCursorPosition(1)
	AddHeaderOption("NPC Controls")
	AddKey("Activate NPC", "Npcs.ActivateKey", "Makes the actor under the crosshair AI-driven.")
	AddKey("Release CHIM Orders", "Npcs.ResetKey", "Ends every companion order and Background Life task CHIM holds on the NPC under the crosshair.")
	AddKey("Interact", "Interact.Key", "Opens Interact on what the crosshair points at, like the Interact power.")
	AddKey("Edit NPC", "Npcs.EditKey", "Opens CHIM Settings on the NPC editor of the NPC under the crosshair, or of the NPC you last spoke to: bio, roleplay texts, voice, profile and per-NPC settings.")
endFunction

; How AI voice lines are played and recorded.
function ShowVoice()
	AddHeaderOption("Playback")
	AddNumber("Main Volume", "Audio.Volume", "{0}%", "", "Volume of every AI voice line.")
	AddNumber("Head Voice Volume", "Audio.HeadVoiceVolume", "{0}%", "", "Applied on top of Main Volume to the narrator's and your own lines.")
	AddFlag("Directional Audio", "Audio.Spatial", "Places each voice at the speaker. Off plays every voice centred.")
	AddFlag("Pause in Menus", "Audio.PauseWithMenus", "Pauses speech while a menu pauses the game.")

	SetCursorPosition(1)
	AddHeaderOption("Voice & Face")
	AddNumber("Max Recording Time", "Voice.MaxSeconds", "{1} s", "", "A push-to-talk recording still held at this length is discarded.")
	AddNumber("Lip-Sync Intensity", "LipSync.Intensity", "{1}", "", "Strength of the mouth movement while a line plays.")
	AddFlag("Better Facial Animations", "LipSync.BetterFacialAnimations", "Lets Better Facial Animations animate the face when it is installed. The Status page shows whether it is loaded.")
endFunction

; Rechat follow-ups between NPCs and the Recent Context viewer.
function ShowDialogue()
	AddHeaderOption("Rechat")
	string mode = CHIM_Functions.getConfigText("Dialogue.RechatMode")
	string modeName = "Off"
	if mode == "tight"
		modeName = "Tight"
	elseif mode == "conversational"
		modeName = "Conversational"
	elseif mode == "group"
		modeName = "Group"
	elseif mode == "random"
		modeName = "Random"
	endif
	AddHelp(AddTextOption("Rechat", modeName, OPTION_FLAG_DISABLED), ConfigHelp("Dialogue.RechatMode", "Off, Tight, Conversational, Group or Random: whether NPCs keep talking to each other after a reply, and who answers first."))
	AddNumber("Max Follow-ups", "Dialogue.RechatMaxTurns", "{0}", "Unlimited", "NPC follow-ups allowed after the first reply to your line while Rechat is on. Unlimited (0): they talk until you speak, cancel or load. A fraction rounds down.")
	AddFlag("Stop While Sneaking", "Dialogue.RechatOffWhileSneaking", "No follow-up is requested while you sneak.")

	SetCursorPosition(1)
	AddHeaderOption("HUD")
	AddFlag("Recent Context at Startup", "Chat.ShowRecentContext", "Shows the Recent Context viewer when the game starts; off by default. The CHIM menu and the Context Window key still show or hide it until you quit.")
	AddFlag("Info HUD at Startup", "Menu.ShowInfoHud", "Shows the Info HUD (target, server link, voice, open mic, LLM mode and profile) once a game is loaded; off by default. The CHIM menu's Info HUD switch still turns it on or off until you quit.")
endFunction

; Distances that decide which NPCs CHIM sees and hears, and the Sit companion order.
function ShowWorld()
	AddHeaderOption("Ranges")
	AddNumber("NPC Discovery Range", "Npcs.AddDistance", "{0} units", "No limit", "NPCs farther than this are registered once they come closer. About 70 units per metre.")
	AddNumber("Hearing Range", "Context.ListenDistance", "{0} units", "", "Ambient dialogue farther than this is not reported.")
	AddNumber("Nearby Actor Range", "Context.NearbyDistance", "{0} units", "", "Actors within this distance are sent with each of your lines, so the line can name them.")

	SetCursorPosition(1)
	AddHeaderOption("Seats")
	AddNumber("Seat Search Range", "Seat.SearchRadius", "{0} units", "", "Seats farther than this from you are not considered for Take a seat.")
	AddNumber("Seat Duration", "Seat.DurationGameHours", "{1} game hours", "", "How long a seated NPC stays seated, in in-game hours.")
endFunction

; The plugin's state when the page opened on the left, the server addresses in use on the right.
function ShowStatus()
	AddHeaderOption("Status When Opened")
	AddStatus("chim.dll", CHIM_Functions.getPluginVersion(), "Version and build of the running CHIM plugin.")
	AddStatus("Server", StatusText(CHIM_Functions.isServerConnected(), "Connected", "Not connected"), "Connected once the server link is open and the server has greeted the plugin.")
	AddStatus("PrismaUI", StatusText(CHIM_Functions.isDependencyLoaded("PrismaUI"), "Loaded", "Not loaded"), "Whether PrismaUI.dll is loaded. PrismaUI draws the chat, Utilities and other CHIM windows.")
	AddStatus("Better Facial Animations", StatusText(CHIM_Functions.isDependencyLoaded("BetterFacialAnimations"), "Loaded", "Not loaded"), "Whether the optional Better Facial Animations plugin is loaded. It animates the face for AI lines.")

	SetCursorPosition(1)
	AddHeaderOption("Server Address in Use")
	AddHelp(AddTextOption("API", CHIM_Functions.getConfigText("Connection.ApiUrl"), OPTION_FLAG_DISABLED), ConfigHelp("Connection.ApiUrl", "Address chim.dll sends requests to."))
	AddHelp(AddTextOption("Socket", CHIM_Functions.getConfigText("Connection.SocketUrl"), OPTION_FLAG_DISABLED), ConfigHelp("Connection.SocketUrl", "Address the server pushes messages through. When SocketUrl is not set it is made from ApiUrl."))
endFunction

; A status row: read-only like every other row, and checked once, when the page opened.
function AddStatus(string a_label, string a_value, string a_help)
	AddHelp(AddTextOption(a_label, a_value, OPTION_FLAG_DISABLED), a_help + " Checked when this page opened; reopen the page to check again.")
endFunction

; A key setting the player can change: its key, or none when it is unbound. The unmap button unbinds it.
function AddKey(string a_label, string a_setting, string a_help)
	int keyCode = CHIM_Functions.getConfigNumber(a_setting) as int
	if keyCode <= 0
		keyCode = -1
	endif
	int option = AddKeyMapOption(a_label, keyCode, OPTION_FLAG_WITH_UNMAP)
	if keyCount < MAX_PAGE_OPTIONS
		keyOptions[keyCount] = option
		keySettings[keyCount] = a_setting
		keyLabels[keyCount] = a_label
		keyCount += 1
	endif
	AddHelp(option, a_help + " Applies at once and is saved to chim.ini's " + a_setting + ". Default restores the built-in key; the unmap button unbinds it.")
endFunction

; Index of a_option among the key options of this page, or -1.
int function KeyIndex(int a_option)
	int i = 0
	while i < keyCount
		if keyOptions[i] == a_option
			return i
		endif
		i += 1
	endWhile
	return -1
endFunction

; Label of the CHIM key that has a_keyCode, other than a_except (a chim.ini name), or "".
string function KeyOwner(int a_keyCode, string a_except)
	if a_keyCode <= 0
		return ""
	endif
	string[] settings = new string[10]
	string[] labels = new string[10]
	settings[0] = "Menu.ToggleKey"
	labels[0] = "CHIM Menu"
	settings[1] = "Chat.ToggleKey"
	labels[1] = "Chat"
	settings[2] = "Chat.ContextKey"
	labels[2] = "Context Window"
	settings[3] = "Utilities.ToggleKey"
	labels[3] = "Utilities"
	settings[4] = "Voice.PushToTalkKey"
	labels[4] = "Push-to-Talk"
	settings[5] = "Voice.OpenMicKey"
	labels[5] = "Open Mic"
	settings[6] = "Soulgaze.Key"
	labels[6] = "Soulgaze"
	settings[7] = "Npcs.ActivateKey"
	labels[7] = "Activate NPC"
	settings[8] = "Npcs.ResetKey"
	labels[8] = "Release CHIM Orders"
	settings[9] = "Interact.Key"
	labels[9] = "Interact"
	int i = 0
	while i < 10
		if settings[i] != a_except && (CHIM_Functions.getConfigNumber(settings[i]) as int) == a_keyCode
			return "CHIM " + labels[i]
		endif
		i += 1
	endWhile
	return ""
endFunction

; Gives key option a_index the code a_keyCode (-1 or 0 unbinds it) after the conflict prompts: another
; CHIM key with that code is unbound once the player agrees; SkyUI's usual prompt covers the game's
; controls and other mods' keys.
function RequestKey(int a_index, int a_keyCode, string a_conflictControl, string a_conflictName)
	string setting = keySettings[a_index]
	if a_keyCode < 0
		a_keyCode = 0
	endif
	if a_keyCode == (CHIM_Functions.getConfigNumber(setting) as int)
		return
	endif
	if a_keyCode > 0
		string owner = KeyOwner(a_keyCode, setting)
		if owner != ""
			if !ShowMessage("This key is already used by " + owner + ".\n\nUse it for CHIM " + keyLabels[a_index] + " and unbind " + owner + "?", true, "$Yes", "$No")
				return
			endif
		elseif a_conflictControl != "" && a_conflictName != ModName
			string msg
			if a_conflictName != ""
				msg = "This key is already mapped to:\n\"" + a_conflictControl + "\"\n(" + a_conflictName + ")\n\nAre you sure you want to continue?"
			else
				msg = "This key is already mapped to:\n\"" + a_conflictControl + "\"\n\nAre you sure you want to continue?"
			endif
			if !ShowMessage(msg, true, "$Yes", "$No")
				return
			endif
		endif
	endif
	int result = CHIM_Functions.setConfigKey(setting, a_keyCode)
	if result < 0
		ShowMessage("chim.dll refused this key. Check chim.log.", false)
		return
	elseif result == 0
		ShowMessage("The key works now, but chim.ini could not be saved, so it lasts only until you quit.", false)
	endif
	; Redraws the page, so a CHIM key that gave its code away shows as unbound.
	ForcePageReset()
endFunction

; A numeric setting. When a_zeroText is given, 0 has that special meaning and is shown as text.
function AddNumber(string a_label, string a_setting, string a_format, string a_zeroText, string a_help)
	float value = CHIM_Functions.getConfigNumber(a_setting)
	int option
	if a_zeroText != "" && value == 0.0
		option = AddTextOption(a_label, a_zeroText, OPTION_FLAG_DISABLED)
	else
		option = AddSliderOption(a_label, value, a_format, OPTION_FLAG_DISABLED)
	endif
	AddHelp(option, ConfigHelp(a_setting, a_help))
endFunction

; An on/off setting. Selecting it saves the other value to chim.ini, for the next game start.
function AddFlag(string a_label, string a_setting, string a_help)
	int option = AddToggleOption(a_label, CHIM_Functions.getConfigFlag(a_setting))
	if flagCount < MAX_PAGE_OPTIONS
		flagOptions[flagCount] = option
		flagSettings[flagCount] = a_setting
		flagCount += 1
	endif
	AddHelp(option, a_help + " Saved to chim.ini's " + a_setting + " and used from the next time the game starts.")
endFunction

; Help for a configuration value: what it does, and where chim.dll took the value from. chim.dll
; keeps its built-in default when chim.ini is missing, leaves the setting out or gives an unusable
; value, so the help does not claim the file was read.
string function ConfigHelp(string a_setting, string a_help)
	return a_help + " In use since game start: chim.ini's " + a_setting + ", or the default when it is not set or not valid. Read-only here."
endFunction

; Picks the text for a live yes/no signal.
string function StatusText(bool a_isOn, string a_onText, string a_offText)
	if a_isOn
		return a_onText
	endif
	return a_offText
endFunction

; Records the help text OnOptionHighlight shows for an option of the current page.
function AddHelp(int a_option, string a_text)
	if helpCount >= MAX_PAGE_OPTIONS
		Debug.Trace("CHIM_MCMConfig: more than " + MAX_PAGE_OPTIONS + " options with help on one page; help skipped.")
		return
	endif
	helpOptions[helpCount] = a_option
	helpTexts[helpCount] = a_text
	helpCount += 1
endFunction
