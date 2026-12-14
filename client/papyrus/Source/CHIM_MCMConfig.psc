; CHIM page in SkyUI's Mod Configuration Menu. Configuration pages show the settings chim.dll uses,
; and the Status page shows the plugin's state when the page was opened. Every value comes from the
; CHIM_Functions getters, and every setting row can be changed and has a Default (its built-in value):
; - Keys (Controls page): a new key applies at once, without a restart, through setConfigKey, which
;   also writes the line back into chim.ini. SkyUI's conflict prompt guards keys of the game and other
;   mods; a key another CHIM control has is moved after asking, since no two CHIM keys share a code.
;   The unmap button unbinds a key.
; - Rechat mode: a menu; applies at once through setConfigText and is saved to chim.ini.
; - On/off settings, numbers (sliders) and the server addresses (text input): saved to chim.ini through
;   setConfigFlag, setConfigNumber and setConfigText, and used from the next time the game starts.
;   chim.dll checks every value against the setting's range, step or allowed form before saving it.
; Status rows are not settings and stay read-only.
; - Send All Factions (Status page): sends every faction of the load order to the server, as the previous
;   CHIM's Send Factions/Locations option did. The player starts it and stays on the page: the option
;   shows the progress and a message box the final result. chim.dll also runs it once on its own for
;   each new load order, and notifies the end when the page was left.
; It overrides SkyUI's OnConfigManagerReady, which SkyUI's SDK copy of SKI_ConfigBase.psc leaves
; out, so it compiles against SkyUI's full script sources (see docs/build-and-deploy.md). Those sources
; are SkyUI 4's and have no text input option; the game's SkyUI 5.2 has one (option type 8, with the
; OnOptionInputAccept event), so the address rows are added through AddOption, which both versions
; share. SkyUI 5.2's own setter for the input box's starting text cannot be called from here, so the
; box opens empty.
Scriptname CHIM_MCMConfig extends SKI_ConfigBase

; Name of this menu in the MCM list. CHIM.esp sets no ModName on the quest, and SkyUI does not
; list a menu registered under an empty name.
string property MOD_NAME = "CHIM" autoReadonly

string property PAGE_CONTROLS = "Controls" autoReadonly
string property PAGE_VOICE = "Voice & Audio" autoReadonly
string property PAGE_DIALOGUE = "Dialogue & HUD" autoReadonly
string property PAGE_WORLD = "NPCs & World" autoReadonly
string property PAGE_STATUS = "Status" autoReadonly
; Most options one page shows; the help and row lookups have room for this many. Papyrus array sizes
; must be literals, so OnPageReset repeats this number.
int property MAX_PAGE_OPTIONS = 48 autoReadonly

; Kinds of setting rows.
int property ROW_KEY = 1 autoReadonly
int property ROW_FLAG = 2 autoReadonly
int property ROW_NUMBER = 3 autoReadonly
int property ROW_ADDRESS = 4 autoReadonly
int property ROW_MENU = 5 autoReadonly
; SkyUI 5's text input option type (OPTION_TYPE_INPUT in its SKI_ConfigBase).
int property OPTION_TYPE_INPUT_SKYUI5 = 8 autoReadonly
; Longest the Send All Factions option waits on the page for the export to end, in seconds of menu time.
float property MAX_FACTION_WAIT = 300.0 autoReadonly

; Help text of each option on the current page, by option ID; rebuilt on every page reset.
int[] helpOptions
string[] helpTexts
int helpCount

; Setting rows of the current page: option ID, kind, chim.ini name and label, and for numbers the
; slider range and interval, the display format and the text shown for 0 ("" when 0 is a plain value).
; Rebuilt on every page reset.
int[] rowOptions
int[] rowKinds
string[] rowSettings
string[] rowLabels
float[] rowMin
float[] rowMax
float[] rowStep
string[] rowFormats
string[] rowZeroTexts
int rowCount

; The Send All Factions option of the Status page, or -1 on other pages.
int leftPulse = -1
int rightPulse = -1
int testCaption = -1
int refreshVr = -1
int micPicker = -1
int micRefresh = -1
int micTest = -1
int micReconnect = -1
int micCalibrate = -1
int micStatus = -1
int micOpen = -1
bool calibrateOnClose = false
int sendFactionsOption = -1
int exportVoicesOption = -1
; Counts page resets, so a running Send All Factions stops updating an option of a page that was rebuilt.
int pageGeneration

; The base event initializes new games too. Refresh subscriptions once per load.
event OnGameReload()
	parent.OnGameReload()
	if CHIM_Functions.isDependencyLoaded("VR") && CHIM_Functions.isDependencyLoaded("VRIK") && CHIM_Functions.getConfigFlag("VR.Gestures")
		RegisterGesture("CHIM_VoiceChat", "CHIM Voice Chat")
		RegisterGesture("CHIM_CancelReply", "CHIM Cancel Reply")
		RegisterGesture("CHIM_OpenMic", "CHIM Open Mic")
		RegisterGesture("CHIM_ActivateNPC", "CHIM Activate NPC")
		RegisterGesture("CHIM_Interact", "CHIM Interact")
		RegisterGesture("CHIM_Chat", "CHIM Chat")
		RegisterGesture("CHIM_Menu", "CHIM Menu")
		RegisterGesture("CHIM_HUD", "CHIM HUD")
		RegisterGesture("CHIM_Narrator", "CHIM Narrator")
		RegisterGesture("CHIM_HaltAIActions", "CHIM Halt AI Actions")
		RegisterGesture("CHIM_RepeatLast", "CHIM Repeat Last")
		RegisterGesture("CHIM_Soulgaze", "CHIM Describe Scene")
	endif
endEvent

; Re-registering an existing action must not duplicate its callback.
function RegisterGesture(string a_eventName, string label)
	UnregisterForModEvent(a_eventName)
	RegisterForModEvent(a_eventName, "OnChimGesture")
	VRIK.VrikAddGestureAction(a_eventName, label)
endFunction

; The plugin rechecks eligibility when it dispatches this event.
event OnChimGesture(string a_eventName, string text, float value, Form sender)
	CHIM_Functions.vrGesture(a_eventName)
endEvent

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
	helpOptions = new int[48]
	helpTexts = new string[48]
	helpCount = 0
	rowOptions = new int[48]
	rowKinds = new int[48]
	rowSettings = new string[48]
	rowLabels = new string[48]
	rowMin = new float[48]
	rowMax = new float[48]
	rowStep = new float[48]
	rowFormats = new string[48]
	rowZeroTexts = new string[48]
	rowCount = 0
	leftPulse = -1
	rightPulse = -1
	testCaption = -1
	refreshVr = -1
	micPicker = -1
	micRefresh = -1
	micTest = -1
	micReconnect = -1
	micCalibrate = -1
	sendFactionsOption = -1
	exportVoicesOption = -1
	pageGeneration += 1
	SetCursorFillMode(TOP_TO_BOTTOM)

	if CHIM_Functions.getChimVersion() == ""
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
	elseif a_page == "VR Controls"
		ShowVrControls()
	elseif a_page == "VR Interface"
		ShowVrInterface()
	elseif a_page == "VR Status"
		ShowVrStatus()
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
	int row = RowOf(a_option, ROW_KEY)
	if row >= 0
		RequestKey(row, a_keyCode, a_conflictControl, a_conflictName)
	endif
endEvent

; Default restores the built-in value of any setting row.
event OnOptionDefault(int a_option)
	int row = RowOf(a_option, 0)
	if row < 0
		return
	endif
	int kind = rowKinds[row]
	string setting = rowSettings[row]
	if kind == ROW_KEY
		int defaultCode = CHIM_Functions.getConfigKeyDefault(setting)
		if defaultCode < 0
			return
		endif
		string conflictControl = ""
		if defaultCode > 0
			conflictControl = Input.GetMappedControl(defaultCode)
		endif
		RequestKey(row, defaultCode, conflictControl, "")
	elseif kind == ROW_FLAG
		SaveFlag(a_option, setting, CHIM_Functions.getConfigFlagDefault(setting))
	elseif kind == ROW_NUMBER
		float defaultValue = CHIM_Functions.getConfigNumberDefault(setting)
		if defaultValue >= 0.0
			SaveNumber(a_option, row, defaultValue)
		endif
	elseif kind == ROW_MENU && setting == "VR.TargetMode"
		SaveTargetMode(a_option, 0)
	elseif kind == ROW_MENU
		SaveMenu(a_option, setting, CHIM_Functions.getConfigTextDefault(setting))
	elseif kind == ROW_ADDRESS
		string defaultText = CHIM_Functions.getConfigTextDefault(setting)
		if ShowMessage("Set " + rowLabels[row] + " back to " + AddressText(defaultText) + "?\n\nIt is used from the next time the game starts.", true, "$Yes", "$No")
			SaveAddress(setting, defaultText)
		endif
	endif
endEvent

; Selecting an on/off setting switches it and saves it to chim.ini for the next game start.
event OnOptionSelect(int a_option)
	if refreshVr >= 0
		if a_option == refreshVr
			ForcePageReset()
		elseif a_option == testCaption
			SetTextOptionValue(a_option, CHIM_Functions.vrStatus(12))
		elseif a_option == leftPulse
			SetTextOptionValue(a_option, CHIM_Functions.vrStatus(10))
		elseif a_option == rightPulse
			SetTextOptionValue(a_option, CHIM_Functions.vrStatus(11))
		elseif a_option == micTest
			TestMicrophone()
		endif
		return
	endif
	if micPicker >= 0
		if a_option == micRefresh || a_option == micReconnect
			if a_option == micReconnect
				CHIM_Functions.microphoneSetup("reconnect")
			endif
			RefreshMicrophones()
			return
		elseif a_option == micTest
			TestMicrophone()
			return
		elseif a_option == micCalibrate
			calibrateOnClose = !calibrateOnClose
			SetTextOptionValue(micCalibrate, StatusText(calibrateOnClose, "On close", "Start"))
			return
		endif
	endif
	if a_option == exportVoicesOption && exportVoicesOption >= 0
		if ShowMessage("Send game voice samples to your CHIM server?\n\nThe export continues after you close this menu.", true, "$Yes", "$No")
			ShowMessage(CHIM_Functions.startVoiceExport(), false)
		endif
		return
	endif
	if a_option == sendFactionsOption && sendFactionsOption >= 0
		SendAllFactions(a_option)
		return
	endif
	int row = RowOf(a_option, ROW_FLAG)
	if row >= 0
		SaveFlag(a_option, rowSettings[row], !CHIM_Functions.getConfigFlag(rowSettings[row]))
	endif
endEvent

; Opens a number's slider at its current value, with its built-in value as the dialog's default. The
; range grows to take in a chim.ini value outside it, so opening the slider never changes the value.
event OnOptionSliderOpen(int a_option)
	int row = RowOf(a_option, ROW_NUMBER)
	if row < 0
		return
	endif
	float value = CHIM_Functions.getConfigNumber(rowSettings[row])
	float defaultValue = CHIM_Functions.getConfigNumberDefault(rowSettings[row])
	float low = rowMin[row]
	float high = rowMax[row]
	if value < low
		low = value
	endif
	if value > high
		high = value
	endif
	SetSliderDialogStartValue(value)
	SetSliderDialogDefaultValue(defaultValue)
	SetSliderDialogRange(low, high)
	SetSliderDialogInterval(rowStep[row])
endEvent

event OnOptionSliderAccept(int a_option, float a_value)
	int row = RowOf(a_option, ROW_NUMBER)
	if row >= 0
		SaveNumber(a_option, row, a_value)
	endif
endEvent

; Rechat mode: the modes the server accepts, current one selected.
event OnOptionMenuOpen(int a_option)
	if micPicker >= 0 && a_option == micPicker
		SetMenuDialogOptions(CHIM_Functions.microphoneChoices())
		SetMenuDialogStartIndex(0)
		SetMenuDialogDefaultIndex(0)
		return
	endif
	int row = RowOf(a_option, ROW_MENU)
	if row < 0
		return
	endif
	if rowSettings[row] == "VR.TargetMode"
		SetMenuDialogOptions(VoiceTargets())
		SetMenuDialogStartIndex(CHIM_Functions.getConfigNumber("VR.TargetMode") as int)
		SetMenuDialogDefaultIndex(0)
		return
	endif
	SetMenuDialogOptions(RechatModes())
	SetMenuDialogStartIndex(RechatModeIndex(CHIM_Functions.getConfigText(rowSettings[row])))
	SetMenuDialogDefaultIndex(RechatModeIndex(CHIM_Functions.getConfigTextDefault(rowSettings[row])))
endEvent

event OnOptionMenuAccept(int a_option, int a_index)
	if micPicker >= 0 && a_option == micPicker
		string result = CHIM_Functions.microphoneSetup("select", a_index)
		if result == "Could not save microphone" || result == "Refresh devices"
			ShowMessage(result, false)
		endif
		RefreshMicrophones()
		return
	endif
	int row = RowOf(a_option, ROW_MENU)
	if row >= 0 && rowSettings[row] == "VR.TargetMode"
		SaveTargetMode(a_option, a_index)
		return
	endif
	string[] modes = RechatModes()
	if row >= 0 && a_index >= 0 && a_index < modes.Length
		SaveMenu(a_option, rowSettings[row], modes[a_index])
	endif
endEvent

; SkyUI 5's text input dialog was accepted for a server address. An empty entry changes nothing, since
; the box opens empty; Default restores the built-in address.
event OnOptionInputAccept(int a_option, string a_input)
	int row = RowOf(a_option, ROW_ADDRESS)
	if row >= 0 && a_input != ""
		SaveAddress(rowSettings[row], a_input)
	endif
endEvent

; Lets SkyUI warn other mods' menus about a key CHIM uses.
string function GetCustomControl(int a_keyCode)
	return KeyOwner(a_keyCode, "")
endFunction

; Page order: Controls first, Status last.
function SetPages()
	if CHIM_Functions.isDependencyLoaded("VR")
		Pages = new string[8]
		Pages[5] = "VR Controls"
		Pages[6] = "VR Interface"
		Pages[7] = "VR Status"
	else
		Pages = new string[5]
	endif
	Pages[0] = PAGE_CONTROLS
	Pages[1] = PAGE_VOICE
	Pages[2] = PAGE_DIALOGUE
	Pages[3] = PAGE_WORLD
	Pages[4] = PAGE_STATUS
endFunction

; VR-only bindings and feedback settings.
function ShowVrControls()
	AddHeaderOption("Conversation")
	AddKey("Cancel Reply", "VR.CancelReplyKey", "Stop recording or cancel the current reply and its pending actions.")
	AddFlag("Controller Haptics", "VR.Haptics", "Pulse on voice input, mute changes, confirmations and item handovers.")
	AddNumber("Haptic Strength", "VR.Strength", 0.0, 100.0, 1.0, "{0}", "", "Pulse duration as a percentage. Zero disables feedback.")
	AddNumber("Haptic Hand", "VR.HapticHand", 0.0, 2.0, 1.0, "{0}", "", "0 automatic, 1 right, 2 left. Handovers use the hand holding the item.")
	AddFlag("Left Hand Dominant", "VR.LeftHanded", "Use the left hand when the input device is unknown.")
	AddFlag("Show Conversation Target", "VR.ShowTarget", "Briefly show the initial listener when voice input starts.")
	string[] targets = VoiceTargets()
	int targetOption = AddMenuOption("Conversation Target", targets[CHIM_Functions.getConfigNumber("VR.TargetMode") as int])
	AddRow(targetOption, ROW_MENU, "VR.TargetMode", "Conversation Target")
	AddHelp(targetOption, "Choose how to address nearby NPCs. Focus keeps the last conversation partner while you look away. Restart after changing.")
	AddFlag("Head Gestures", "VR.HeadGestures", "After an NPC answers, look at them and nod or shake twice to respond silently. Experimental. Restart after changing.")
	AddFlag("Wave to Greet", "VR.Wave", "Look at a nearby NPC and wave an empty hand twice. Requires hand tracking through HIGGS. Experimental. Restart after changing.")
	AddFlag("VRIK Gestures", "VR.Gestures", "Register CHIM actions in VRIK. Restart the game after changing this.")
endFunction

; Headset presentation preferences.
function ShowVrInterface()
	AddHeaderOption("Wrist")
	AddNumber("Wrist Display", "VR.WristMode", 0.0, 2.0, 1.0, "{0}", "", "0 off, 1 glance, 2 always visible. Requires controller tracking. Restart after changes.")
	AddNumber("Display Hand", "VR.WristHand", 0.0, 2.0, 1.0, "{0}", "", "0 non-dominant, 1 right, 2 left.")
	AddHeaderOption("Subtitles")
	AddFlag("Directional Subtitles", "VR.Directional", "Add speaker details to native NPC dialogue. Restart after changes.")
	AddFlag("Speaker Names", "VR.CaptionNames", "Disable if another subtitle renderer adds names.")
	AddFlag("Direction Indicators", "VR.CaptionArrows", "Show left, right or behind at the start of each line.")
	AddNumber("Maximum Captions", "VR.CaptionLimit", 1.0, 8.0, 1.0, "{0}", "", "Maximum simultaneous CHIM subtitles. Other speakers are preserved.")
endFunction

; Status labels distinguish installation from runtime capability and player-confirmed feedback.
function ShowVrStatus()
	int generation = pageGeneration
	ScanMicrophones()
	if generation != pageGeneration
		return
	endif
	AddHeaderOption("Game")
	AddStatus("Skyrim VR", CHIM_Functions.vrStatus(0), "Runtime version. Reaching this menu does not verify every address.")
	AddStatus("CHIM", CHIM_Functions.getChimVersion(), "Running client build.")
	AddStatus("Server", StatusText(CHIM_Functions.isServerConnected(), "Connected", "Offline"), "Check the server address if offline.")
	AddStatus("VR Address Library", CHIM_Functions.vrStatus(13), "Checks for the VR database file. Individual addresses are not verified.")
	AddStatus("Player update", CHIM_Functions.vrStatus(1), "Input fallback keeps CHIM running when another plugin owns the update hook.")
	AddHeaderOption("Integrations")
	AddStatus("VRIK", CHIM_Functions.vrStatus(2), "Assign CHIM gestures in VRIK to verify delivery.")
	AddStatus("HIGGS", CHIM_Functions.vrStatus(3), "Hand interaction requires a connection to HIGGS.")
	AddStatus("Spell Wheel VR", CHIM_Functions.vrStatus(4), "Install the separate CHIM preset and enable menu orbs.")
	AddStatus("Magelight UI", CHIM_Functions.vrStatus(5), "Checks the active host for VR support.")
	AddStatus("Controllers", CHIM_Functions.vrStatus(6), "Use the pulse tests to check feedback.")
	SetCursorPosition(1)
	AddHeaderOption("Voice")
	AddStatus("Microphone", CHIM_Functions.microphoneSetup("device"), "Use Voice & Audio to test or change this device.")
	AddStatus("Open mic", CHIM_Functions.microphoneSetup("status"), "Use Voice & Audio for calibration and recovery.")
	AddStatus("Recognition", CHIM_Functions.microphoneSetup("recognition"), "Last open mic settings reported by the server.")
	AddStatus("Playback", CHIM_Functions.vrStatus(7), "Audio output initialization. Listen to a reply to verify sound.")
	AddHeaderOption("Conversation")
	AddStatus("Targeting", CHIM_Functions.vrStatus(9), "Current voice targeting mode.")
	AddStatus("Listener", CHIM_Functions.vrStatus(8), "Initial recipient if you speak now.")
	AddHeaderOption("Tests")
	leftPulse = AddTextOption("Left controller", "Pulse")
	rightPulse = AddTextOption("Right controller", "Pulse")
	micTest = AddTextOption("Test microphone", "Start")
	testCaption = AddTextOption("Test subtitles", "Preview")
	refreshVr = AddTextOption("Refresh status", "Refresh")
endFunction

; Bind ordinary controls on all runtimes.
function ShowControls()
	AddHeaderOption("Chat & Tools")
	AddKey("CHIM Menu", "Menu.ToggleKey", "Opens and closes the CHIM menu while you play. The titles of the chat and Utilities windows open it too.")
	AddKey("Chat", "Chat.ToggleKey", "Opens the CHIM chat window.")
	AddKey("Context Window", "Chat.ContextKey", "Shows or hides the Recent Context viewer while you play, like the switch in the CHIM menu.")
	AddKey("Push-to-Talk", "Voice.PushToTalkKey", "Hold while speaking to the NPC under the crosshair or the nearest one.")
	AddKey("Open Mic", "Voice.OpenMicKey", "Press to mute or unmute open mic; hold to calibrate. Open mic also needs the server's open mic setting. Unbinding it turns open mic off fully only after the game restarts.")
	AddKey("Soulgaze", "Soulgaze.Key", "Sends the game window or single-eye VR mirror to the vision server. Unbind to disable, including chat and gestures.")
	AddFlag("Soulgaze Gestures", "Soulgaze.Gestures", "Tap: store this place's look. Double-tap: the crosshair NPC's look and portrait. Hold: the NPC comments. Off: every press comments.")

	SetCursorPosition(1)
	AddHeaderOption("NPC Controls")
	AddKey("Activate NPC", "Npcs.ActivateKey", "Makes the actor under the crosshair AI-driven.")
	AddKey("Release CHIM Orders", "Npcs.ResetKey", "Ends every companion order and Background Life task CHIM holds on the NPC under the crosshair.")
	AddKey("Interact", "Interact.Key", "Opens Interact on what the crosshair points at, like the Interact power.")
	AddKey("Configure CHIM NPC", "Npcs.EditKey", "Opens CHIM Settings on the NPC editor of the NPC under the crosshair, or of the NPC you last spoke to: bio, roleplay texts, voice, profile and per-NPC settings.")
endFunction

; How AI voice lines are played and recorded.
function ShowVoice()
	AddHeaderOption("Playback")
	AddNumber("Main Volume", "Audio.Volume", 0.0, 200.0, 5.0, "{0}%", "", "Volume of every AI voice line. chim.ini allows up to 500%.")
	AddNumber("Head Voice Volume", "Audio.HeadVoiceVolume", 0.0, 200.0, 5.0, "{0}%", "", "Applied on top of Main Volume to the narrator's and your own lines. chim.ini allows up to 500%.")
	AddFlag("Directional Audio", "Audio.Spatial", "Places each voice at the speaker. Off plays every voice centred.")
	AddFlag("Multichat (Experimental)", "Audio.Multichat", "Nearby NPCs can talk among themselves while you speak to your group. Restart the game to apply.")
	if CHIM_Functions.getConfigFlag("Audio.Multichat")
		AddNumber("Group members", "Audio.MultiMembers", 1.0, 6.0, 1.0, "{0}", "", "Maximum NPCs in your conversation.")
		AddNumber("Order recipients", "Audio.MultiOrders", 1.0, 5.0, 1.0, "{0}", "", "Maximum companions in one order.")
		AddNumber("Dynamic overlap", "Audio.MultiOverlap", 0.0, 100.0, 1.0, "{0}%", "", "Chance to offer an early start in dynamic dialogue.")
		AddNumber("Maximum overlap", "Audio.MultiOverlapMs", 0.0, 400.0, 1.0, "{0} ms", "", "Maximum early start for a dynamic line.")
		AddNumber("Conversations", "Audio.MultiConversations", 1.0, 3.0, 1.0, "{0}", "", "Includes your own conversation.")
		AddNumber("Simultaneous voices", "Audio.MultiVoices", 1.0, 4.0, 1.0, "{0}", "", "Total voices, including short reactions.")
		AddNumber("Concurrent generations", "Audio.MultiGenerations", 1.0, 2.0, 1.0, "{0}", "", "Limit simultaneous dialogue requests.")
		AddNumber("Background volume", "Audio.MultiBackgroundVolume", 1.0, 60.0, 1.0, "{0}%", "", "Other voices while you speak or listen to your group.")
		AddNumber("Minimum idle lines", "Audio.MultiMinLines", 4.0, 8.0, 1.0, "{0}", "", "Fewest lines in a nearby conversation.")
		AddNumber("Maximum idle lines", "Audio.MultiMaxLines", 4.0, 8.0, 1.0, "{0}", "", "Most lines in a nearby conversation. The minimum cannot exceed this limit.")
		AddNumber("Pair cooldown", "Audio.MultiPairCooldown", 1.0, 900.0, 1.0, "{0} s", "", "Seconds before the same pair may start again.")
	endif
	AddFlag("Pause in Menus", "Audio.PauseWithMenus", "Pauses speech while a menu pauses the game.")
	if CHIM_Functions.isDependencyLoaded("VR")
		; Wait only for the device list. No microphone is opened by this request.
		int micGeneration = pageGeneration
		ScanMicrophones()
		if micGeneration != pageGeneration || !UI.IsMenuOpen("Journal Menu")
			return
		endif
		AddHeaderOption("Microphone")
		micPicker = AddMenuOption("Voice input", CHIM_Functions.microphoneSetup("device"))
		AddHelp(micPicker, "Choose the push-to-talk microphone. Open mic uses it unless you selected a separate device in CHIM Settings.")
		micOpen = AddTextOption("Open mic device", CHIM_Functions.microphoneSetup("open"), OPTION_FLAG_DISABLED)
		micStatus = AddTextOption("Open mic status", CHIM_Functions.microphoneSetup("status"), OPTION_FLAG_DISABLED)
		micRefresh = AddTextOption("Refresh devices", "Scan")
		micTest = AddTextOption("Test microphone", "Start")
		AddHelp(micTest, "Speak for five seconds. Shows the local voice input level without sending audio.")
		micReconnect = AddTextOption("Reconnect microphone", "Retry")
		micCalibrate = AddTextOption("Calibrate open mic", StatusText(calibrateOnClose, "On close", "Start"))
		AddHelp(micCalibrate, "Start calibration when you close the menu. Open mic must be enabled and unmuted.")
	endif

	SetCursorPosition(1)
	AddHeaderOption("Voice & Face")
	AddNumber("Max Recording Time", "Voice.MaxSeconds", 1.0, 15.0, 0.5, "{1} s", "", "A push-to-talk recording still held at this length is discarded. 1 to 15 seconds.")
	AddNumber("Lip-Sync Intensity", "LipSync.Intensity", 0.0, 5.0, 0.1, "{1}", "", "Strength of the mouth movement while a line plays. 0 to 5.")
	AddFlag("Better Facial Animations", "LipSync.BetterFacialAnimations", "Lets Better Facial Animations animate the face when it is installed. The Status page shows whether it is loaded.")
endFunction

; Let the existing listener finish its scan without blocking the game thread.
function RefreshMicrophones()
	int generation = pageGeneration
	ScanMicrophones()
	if generation == pageGeneration && UI.IsMenuOpen("Journal Menu")
		SetMenuOptionValue(micPicker, CHIM_Functions.microphoneSetup("device"))
		SetTextOptionValue(micOpen, CHIM_Functions.microphoneSetup("open"))
		SetTextOptionValue(micStatus, CHIM_Functions.microphoneSetup("status"))
	endif
endFunction

; Enumeration runs on the listener thread even when open mic is disabled.
function ScanMicrophones()
	CHIM_Functions.microphoneSetup("refresh")
	int tries = 0
	while tries < 20 && CHIM_Functions.microphoneSetup("scan") == "Scanning"
		Utility.WaitMenuMode(0.1)
		tries += 1
	endWhile
endFunction

; A bounded meter, with a separate native timeout if the menu disappears.
function TestMicrophone()
	int generation = pageGeneration
	string result = CHIM_Functions.microphoneSetup("test")
	if result != "Testing"
		ShowMessage(result, false)
		return
	endif
	int ticks = 0
	while ticks < 25 && generation == pageGeneration && UI.IsMenuOpen("Journal Menu")
		SetTextOptionValue(micTest, CHIM_Functions.microphoneSetup("level"))
		Utility.WaitMenuMode(0.2)
		ticks += 1
	endWhile
	CHIM_Functions.microphoneSetup("stop")
	if generation == pageGeneration && UI.IsMenuOpen("Journal Menu")
		SetTextOptionValue(micTest, "Start")
	endif
endFunction

; Leave the menu before calibration so the player can see the instructions.
event OnConfigClose()
	if calibrateOnClose
		calibrateOnClose = false
		CHIM_Functions.microphoneSetup("calibrate")
	endif
endEvent

; Rechat follow-ups between NPCs and the Recent Context viewer.
function ShowDialogue()
	AddHeaderOption("Rechat")
	AddRechatMode("Rechat", "Dialogue.RechatMode", "Off, Tight, Conversational, Group or Random: whether NPCs keep talking to each other after a reply, and who answers first.")
	AddNumber("Max Follow-ups", "Dialogue.RechatMaxTurns", 0.0, 20.0, 1.0, "{0}", "Unlimited", "NPC follow-ups allowed after the first reply to your line while Rechat is on. Unlimited (0): they talk until you speak, cancel or load.")
	AddFlag("Stop While Sneaking", "Dialogue.RechatOffWhileSneaking", "No follow-up is requested while you sneak.")

	SetCursorPosition(1)
	AddHeaderOption("HUD")
	AddFlag("Recent Context at Startup", "Chat.ShowRecentContext", "Shows the Recent Context viewer when the game starts; off by default. The CHIM menu and the Context Window key still show or hide it until you quit.")
	AddFlag("Info HUD at Startup", "Menu.ShowInfoHud", "Shows the Info HUD (target, server link, voice, open mic, LLM mode and profile) once a game is loaded; off by default. The CHIM menu's Info HUD switch still turns it on or off until you quit.")
endFunction

; Distances that decide which NPCs CHIM sees and hears, and the Sit companion order.
function ShowWorld()
	AddHeaderOption("Ranges")
	AddNumber("NPC Discovery Range", "Npcs.AddDistance", 0.0, 16384.0, 256.0, "{0} units", "No limit", "NPCs farther than this are registered once they come closer. No limit (0) registers every loaded NPC at once. About 70 units per metre.")
	AddNumber("Hearing Range", "Context.ListenDistance", 256.0, 16384.0, 128.0, "{0} units", "", "Ambient dialogue farther than this is not reported. About 70 units per metre.")
	AddNumber("Nearby Actor Range", "Context.NearbyDistance", 512.0, 32768.0, 256.0, "{0} units", "", "Actors within this distance are sent with each of your lines, so the line can name them.")

	SetCursorPosition(1)
	AddHeaderOption("Seats")
	AddNumber("Seat Search Range", "Seat.SearchRadius", 100.0, 8100.0, 100.0, "{0} units", "", "Seats farther than this from you are not considered for Take a seat.")
	AddNumber("Seat Duration", "Seat.DurationGameHours", 0.5, 72.0, 0.5, "{1} game hours", "", "How long a seated NPC stays seated, in in-game hours.")
endFunction

; The plugin's state when the page opened on the left, the server addresses on the right.
function ShowStatus()
	AddHeaderOption("Status When Opened")
	AddStatus("chim.dll", CHIM_Functions.getChimVersion(), "Version and build of the running CHIM plugin.")
	AddStatus("Server", StatusText(CHIM_Functions.isServerConnected(), "Connected", "Not connected"), "Connected once the server link is open and the server has greeted the plugin.")
	AddStatus("PrismaUI", StatusText(CHIM_Functions.isDependencyLoaded("PrismaUI"), "Loaded", "Not loaded"), "Whether PrismaUI.dll is loaded. PrismaUI draws the chat, Utilities and other CHIM windows.")
	AddStatus("Better Facial Animations", StatusText(CHIM_Functions.isDependencyLoaded("BetterFacialAnimations"), "Loaded", "Not loaded"), "Whether the optional Better Facial Animations plugin is loaded. It animates the face for AI lines.")

	AddHeaderOption("Server Catalog")
	int[] progress = CHIM_Functions.getFactionExportProgress()
	exportVoicesOption = AddTextOption("Export Game Voices", "Send")
	AddHelp(exportVoicesOption, "Sends one available sample per voice type to your CHIM server. Use TTS Studio to prepare provider voices after the export finishes.")
	sendFactionsOption = AddTextOption("Send All Factions", StatusText(progress.Length == 6 && progress[0] == 1, "Running", "Send"))
	AddHelp(sendFactionsOption, "Sends every faction of your load order, all plugins, so the server's Factions page lists them before you meet their members. Runs once on its own for each new load order; use this after adding faction mods mid-game. Stay on this page until the final message.")

	SetCursorPosition(1)
	AddHeaderOption("Server Address")
	AddAddress("API", "Connection.ApiUrl", "Address chim.dll sends requests to, as http://host[:port][/path], for example http://127.0.0.1 or http://192.168.1.20/chim.")
	AddAddress("Socket", "Connection.SocketUrl", "Address the server pushes messages through, as ws:// or http://host[:port]/path. From API URL (empty, the default) uses the API address + /ws.")
endFunction

; Send All Factions: starts chim.dll's faction export and waits on this page, showing the progress on the
; option, until it ends; then shows the result. Leaving the page or the menu stops only the waiting: the
; export goes on, and chim.dll notifies its end.
function SendAllFactions(int a_option)
	if !ShowMessage("Send every faction of your load order to the server?\n\nThis takes up to a minute. Stay on this page until the final message.", true, "$Yes", "$No")
		return
	endif
	int generation = pageGeneration
	CHIM_Functions.startFactionExport()
	int[] progress = CHIM_Functions.getFactionExportProgress()
	float waited = 0.0
	while progress.Length == 6 && progress[0] == 1 && waited < MAX_FACTION_WAIT
		if generation != pageGeneration || !UI.IsMenuOpen("Journal Menu")
			return
		endif
		SetTextOptionValue(a_option, progress[2] + " / " + progress[1])
		Utility.WaitMenuMode(0.5)
		waited += 0.5
		progress = CHIM_Functions.getFactionExportProgress()
	endWhile
	if generation != pageGeneration || !UI.IsMenuOpen("Journal Menu")
		return
	endif
	if progress.Length != 6
		SetTextOptionValue(a_option, "Send")
		ShowMessage("chim.dll did not report the export. Check chim.log.", false)
	elseif progress[0] == 1
		SetTextOptionValue(a_option, "Running")
		ShowMessage("Still sending (" + progress[2] + " of " + progress[1] + " factions). It goes on in the background, and a notification reports the end.", false)
	else
		SetTextOptionValue(a_option, StatusText(progress[5] == 1, "Done", "Failed"))
		ShowMessage(CHIM_Functions.getFactionExportMessage(), false)
	endif
endFunction

; A status row: read-only, since it is not a setting, and checked once, when the page opened.
function AddStatus(string a_label, string a_value, string a_help)
	AddHelp(AddTextOption(a_label, a_value, OPTION_FLAG_DISABLED), a_help + " Checked when this page opened; reopen the page to check again.")
endFunction

; Records a setting row of the current page and returns its index, or -1 when the page is full.
int function AddRow(int a_option, int a_kind, string a_setting, string a_label)
	if rowCount >= MAX_PAGE_OPTIONS
		Debug.Trace("CHIM_MCMConfig: more than " + MAX_PAGE_OPTIONS + " setting rows on one page; " + a_setting + " cannot be changed.")
		return -1
	endif
	rowOptions[rowCount] = a_option
	rowKinds[rowCount] = a_kind
	rowSettings[rowCount] = a_setting
	rowLabels[rowCount] = a_label
	rowCount += 1
	return rowCount - 1
endFunction

; Index of a_option among the setting rows of this page, or -1. a_kind 0 matches any kind.
int function RowOf(int a_option, int a_kind)
	int i = 0
	while i < rowCount
		if rowOptions[i] == a_option
			if a_kind == 0 || rowKinds[i] == a_kind
				return i
			endif
			return -1
		endif
		i += 1
	endWhile
	return -1
endFunction

; A key setting the player can change: its key, or none when it is unbound. The unmap button unbinds it.
function AddKey(string a_label, string a_setting, string a_help)
	int keyCode = CHIM_Functions.getConfigNumber(a_setting) as int
	if keyCode <= 0
		keyCode = -1
	endif
	int option = AddKeyMapOption(a_label, keyCode, OPTION_FLAG_WITH_UNMAP)
	AddRow(option, ROW_KEY, a_setting, a_label)
	AddHelp(option, a_help + " Applies at once and is saved to chim.ini's " + a_setting + ". Default restores the built-in key; the unmap button unbinds it.")
endFunction

; Label of the CHIM key that has a_keyCode, other than a_except (a chim.ini name), or "".
string function KeyOwner(int a_keyCode, string a_except)
	if a_keyCode <= 0
		return ""
	endif
	string[] settings = new string[11]
	string[] labels = new string[11]
	settings[0] = "Menu.ToggleKey"
	labels[0] = "CHIM Menu"
	settings[1] = "Chat.ToggleKey"
	labels[1] = "Chat"
	settings[2] = "Chat.ContextKey"
	labels[2] = "Context Window"
	settings[3] = "Voice.PushToTalkKey"
	labels[3] = "Push-to-Talk"
	settings[4] = "Voice.OpenMicKey"
	labels[4] = "Open Mic"
	settings[5] = "Soulgaze.Key"
	labels[5] = "Soulgaze"
	settings[6] = "Npcs.ActivateKey"
	labels[6] = "Activate NPC"
	settings[7] = "Npcs.ResetKey"
	labels[7] = "Release CHIM Orders"
	settings[8] = "Interact.Key"
	labels[8] = "Interact"
	settings[9] = "Npcs.EditKey"
	labels[9] = "Edit NPC"
	settings[10] = "VR.CancelReplyKey"
	labels[10] = "Cancel Reply"
	int i = 0
	while i < 11
		if settings[i] != a_except && (CHIM_Functions.getConfigNumber(settings[i]) as int) == a_keyCode
			return "CHIM " + labels[i]
		endif
		i += 1
	endWhile
	return ""
endFunction

; Gives key row a_row the code a_keyCode (-1 or 0 unbinds it) after the conflict prompts: another
; CHIM key with that code is unbound once the player agrees; SkyUI's usual prompt covers the game's
; controls and other mods' keys.
function RequestKey(int a_row, int a_keyCode, string a_conflictControl, string a_conflictName)
	string setting = rowSettings[a_row]
	if a_keyCode < 0
		a_keyCode = 0
	endif
	if a_keyCode == (CHIM_Functions.getConfigNumber(setting) as int)
		return
	endif
	if a_keyCode > 0
		string owner = KeyOwner(a_keyCode, setting)
		if owner != ""
			if !ShowMessage("This key is already used by " + owner + ".\n\nUse it for CHIM " + rowLabels[a_row] + " and unbind " + owner + "?", true, "$Yes", "$No")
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

; A numeric setting with a slider from a_min to a_max in steps of a_step. When a_zeroText is given, 0
; has that special meaning: the slider's lowest value (0) shows as that text.
function AddNumber(string a_label, string a_setting, float a_min, float a_max, float a_step, string a_format, string a_zeroText, string a_help)
	float value = CHIM_Functions.getConfigNumber(a_setting)
	int option = AddSliderOption(a_label, value, NumberFormat(a_format, a_zeroText, value))
	int row = AddRow(option, ROW_NUMBER, a_setting, a_label)
	if row >= 0
		rowMin[row] = a_min
		rowMax[row] = a_max
		rowStep[row] = a_step
		rowFormats[row] = a_format
		rowZeroTexts[row] = a_zeroText
	endif
	AddHelp(option, a_help + NextStartHelp(a_setting))
endFunction

; The slider's display format for a_value: a_zeroText (no number) when a_value is 0 and 0 has a meaning.
string function NumberFormat(string a_format, string a_zeroText, float a_value)
	if a_zeroText != "" && a_value == 0.0
		return a_zeroText
	endif
	return a_format
endFunction

; Saves a number row's new value; chim.dll checks its range and step.
function SaveNumber(int a_option, int a_row, float a_value)
	string setting = rowSettings[a_row]
	int result = CHIM_Functions.setConfigNumber(setting, a_value)
	if result < 0
		ShowMessage("chim.dll refused this value for " + rowLabels[a_row] + ". Check chim.log.", false)
	elseif result == 0
		ShowMessage(NotSavedText(), false)
	endif
	float value = CHIM_Functions.getConfigNumber(setting)
	SetSliderOptionValue(a_option, value, NumberFormat(rowFormats[a_row], rowZeroTexts[a_row], value))
endFunction

; An on/off setting. Selecting it saves the other value to chim.ini, for the next game start.
function AddFlag(string a_label, string a_setting, string a_help)
	int option = AddToggleOption(a_label, CHIM_Functions.getConfigFlag(a_setting))
	AddRow(option, ROW_FLAG, a_setting, a_label)
	AddHelp(option, a_help + NextStartHelp(a_setting))
endFunction

function SaveFlag(int a_option, string a_setting, bool a_value)
	if CHIM_Functions.setConfigFlag(a_setting, a_value)
		SetToggleOptionValue(a_option, a_value)
	else
		ShowMessage(NotSavedText(), false)
	endif
endFunction

; Indices match the plugin's VR.TargetMode setting.
string[] function VoiceTargets()
	string[] choices = new string[5]
	choices[0] = "Automatic"
	choices[1] = "Headset"
	choices[2] = "Right hand"
	choices[3] = "Left hand"
	choices[4] = "Conversation focus"
	return choices
endFunction

; Only show a saved target mode.
function SaveTargetMode(int a_option, int a_index)
	string[] choices = VoiceTargets()
	if a_index >= 0 && a_index < choices.Length
		if CHIM_Functions.setConfigNumber("VR.TargetMode", a_index) == 1
			SetMenuOptionValue(a_option, choices[a_index])
		else
			ShowMessage("Could not save the conversation target.", false)
		endif
	endif
endFunction

; Rechat mode as a menu of the modes the server accepts. It applies at once.
function AddRechatMode(string a_label, string a_setting, string a_help)
	int option = AddMenuOption(a_label, RechatModeName(CHIM_Functions.getConfigText(a_setting)))
	AddRow(option, ROW_MENU, a_setting, a_label)
	AddHelp(option, a_help + " Applies at once, like the chat's Rechat control, and is saved to chim.ini's " + a_setting + ". Default: Off.")
endFunction

function SaveMenu(int a_option, string a_setting, string a_mode)
	int result = CHIM_Functions.setConfigText(a_setting, a_mode)
	if result < 0
		ShowMessage("chim.dll refused this mode. Check chim.log.", false)
		return
	elseif result == 3
		ShowMessage("The mode works now, but chim.ini could not be saved, so it lasts only until you quit.", false)
	endif
	SetMenuOptionValue(a_option, RechatModeName(CHIM_Functions.getConfigText(a_setting)))
endFunction

; Rechat modes as the menu lists them; chim.dll accepts these names in any case.
string[] function RechatModes()
	string[] modes = new string[5]
	modes[0] = "Off"
	modes[1] = "Tight"
	modes[2] = "Conversational"
	modes[3] = "Group"
	modes[4] = "Random"
	return modes
endFunction

; Index of a_mode in RechatModes (case ignored, as Papyrus compares strings); 0 (Off) when unknown.
int function RechatModeIndex(string a_mode)
	int index = RechatModes().Find(a_mode)
	if index < 0
		return 0
	endif
	return index
endFunction

string function RechatModeName(string a_mode)
	string[] modes = RechatModes()
	return modes[RechatModeIndex(a_mode)]
endFunction

; A server address, edited in SkyUI 5's text input dialog and saved for the next game start.
function AddAddress(string a_label, string a_setting, string a_help)
	int option = AddOption(OPTION_TYPE_INPUT_SKYUI5, a_label, AddressText(CHIM_Functions.getConfigText(a_setting)), 0.0, 0)
	AddRow(option, ROW_ADDRESS, a_setting, a_label)
	AddHelp(option, a_help + " Select to type a new address; the box opens empty, and an empty entry changes nothing. Only plain http and ws links work (this chim.dll has no TLS). Saved to chim.ini's " + a_setting + "; the connection keeps its current address until the game restarts. Default restores the built-in address.")
endFunction

; How an address shows: the empty socket address is made from the API address.
string function AddressText(string a_address)
	if a_address == ""
		return "From API URL"
	endif
	return a_address
endFunction

function SaveAddress(string a_setting, string a_address)
	int result = CHIM_Functions.setConfigText(a_setting, a_address)
	if result == -2
		ShowMessage("https and wss addresses cannot be used: this chim.dll connects without TLS. Use http:// (or ws:// for the socket).", false)
		return
	elseif result < 0
		ShowMessage("\"" + a_address + "\" is not an address chim.dll can use.\n\nType it as http://host[:port][/path], for example http://127.0.0.1 or http://192.168.1.20/chim.", false)
		return
	elseif result == 0
		ShowMessage(NotSavedText(), false)
		return
	endif
	ShowMessage("Saved. Restart the game to connect to the new address.", false)
	ForcePageReset()
endFunction

; Help ending for a setting saved for the next start.
string function NextStartHelp(string a_setting)
	return " Saved to chim.ini's " + a_setting + " and used from the next time the game starts. Default restores the built-in value."
endFunction

string function NotSavedText()
	return "CHIM could not save this setting to chim.ini. Check that the file is not read-only."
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
