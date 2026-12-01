; CHIM page in SkyUI's Mod Configuration Menu. This version is read-only: configuration pages show
; the settings chim.dll uses, read from chim.ini when the game started, and the Status page shows
; the plugin's state when the page was opened. Every value comes from the CHIM_Functions getters;
; nothing here changes a setting, so chim.ini is still edited while Skyrim is closed. Every row is
; disabled, so SkyUI offers no Select or Default on it; section headers and help tell settings and
; status apart.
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

; Option IDs of the two vanilla quest switches on the Dialogue page; -1 when not shown as toggles.
int vanillaEnabledOption = -1
int vanillaShadowOption = -1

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
	vanillaEnabledOption = -1
	vanillaShadowOption = -1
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
	AddKey("Soulgaze", "Soulgaze.Key", "Captures the game window for the server to look at.")

	SetCursorPosition(1)
	AddHeaderOption("NPC Controls")
	AddKey("Activate NPC", "Npcs.ActivateKey", "Makes the actor under the crosshair AI-driven.")
	AddKey("Release CHIM Orders", "Npcs.ResetKey", "Ends every companion order and Background Life task CHIM holds on the NPC under the crosshair.")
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
	endif
	AddHelp(AddTextOption("Rechat", modeName, OPTION_FLAG_DISABLED), ConfigHelp("Dialogue.RechatMode", "Off, Tight or Conversational: whether NPCs keep talking to each other after a reply."))
	AddNumber("Max Follow-ups", "Dialogue.RechatMaxTurns", "{0}", "Unlimited", "NPC follow-ups allowed after the first reply to your line while Rechat is on. Unlimited (0): they talk until you speak, cancel or load. A fraction rounds down.")
	AddFlag("Stop While Sneaking", "Dialogue.RechatOffWhileSneaking", "No follow-up is requested while you sneak.")

	SetCursorPosition(1)
	AddHeaderOption("HUD")
	AddFlag("Recent Context at Startup", "Chat.ShowRecentContext", "Shows the Recent Context viewer when the game starts. The CHIM menu still shows or hides it until you quit.")

	; The two switches are the server's; this page shows the values chim.dll last read and writes changes back.
	AddHeaderOption("Vanilla Quests")
	CHIM_Functions.refreshVanillaQuestSettings()
	vanillaEnabledOption = AddServerSwitch("Quest Lines From Dialogue", "enabled", false, "After an NPC answers you, the quest lines the game would offer that NPC are sent to the server, which decides whether your exchange meant one of them. Stored on the server (quest.vanilla.enabled); off by default.")
	vanillaShadowOption = AddServerSwitch("Shadow Mode (Log Only)", "shadow", true, "On: decisions are only logged and no quest line ever runs. Stored on the server (quest.vanilla.shadow); on by default. Turn off only after checking the logs.")
	string method = CHIM_Functions.getConfigText("Quests.VanillaDialogueRunMethod")
	string methodName = "Script fragments"
	if method == "say"
		methodName = "NPC says the topic"
	endif
	AddHelp(AddTextOption("Run Method", methodName, OPTION_FLAG_DISABLED), ConfigHelp("Quests.VanillaDialogueRunMethod", "How a chosen quest line runs: its script fragments directly (fragment), or the NPC saying the line's topic (say)."))
	AddNumber("Max NPC Distance", "Quests.VanillaDialogueMaxDistance", "{0} units", "", "The NPC must still be this close when the quest line runs.")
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

; A key setting: its key, or Unbound when it is 0 (chim.dll also clears a key that conflicts).
function AddKey(string a_label, string a_setting, string a_help)
	int keyCode = CHIM_Functions.getConfigNumber(a_setting) as int
	int option
	if keyCode > 0
		option = AddKeyMapOption(a_label, keyCode, OPTION_FLAG_DISABLED)
	else
		option = AddTextOption(a_label, "Unbound", OPTION_FLAG_DISABLED)
	endif
	AddHelp(option, ConfigHelp(a_setting, a_help))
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

; A server switch: on or off as chim.dll last read it, changeable while it is known. a_unknownIsOn is
; how an unread value is treated (shadow mode counts as on until read).
int function AddServerSwitch(string a_label, string a_setting, bool a_unknownIsOn, string a_help)
	int switchValue = CHIM_Functions.getVanillaQuestSetting(a_setting)
	int option
	if switchValue < 0
		option = AddTextOption(a_label, "Not read yet", OPTION_FLAG_DISABLED)
		AddHelp(option, a_help + " Not read from the server yet: connect to the server, then reopen this page. Treated as " + StatusText(a_unknownIsOn, "on", "off") + " until then.")
		return -1
	endif
	option = AddToggleOption(a_label, switchValue == 1)
	AddHelp(option, a_help + " Changes are sent to the server; reopen this page to see the stored value.")
	return option
endFunction

; Toggles a server switch and asks the server to store it; the server's answer decides what stays.
event OnOptionSelect(int a_option)
	string setting = ""
	if a_option == vanillaEnabledOption && vanillaEnabledOption >= 0
		setting = "enabled"
	elseif a_option == vanillaShadowOption && vanillaShadowOption >= 0
		setting = "shadow"
	endif
	if setting == ""
		return
	endif
	bool wanted = CHIM_Functions.getVanillaQuestSetting(setting) != 1
	if CHIM_Functions.setVanillaQuestSetting(setting, wanted)
		SetToggleOptionValue(a_option, wanted)
	else
		ShowMessage("The server could not be asked. Check the connection on the Status page and try again.", false)
	endif
endEvent

; An on/off setting.
function AddFlag(string a_label, string a_setting, string a_help)
	AddHelp(AddToggleOption(a_label, CHIM_Functions.getConfigFlag(a_setting), OPTION_FLAG_DISABLED), ConfigHelp(a_setting, a_help))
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
