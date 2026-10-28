; Registers the CHIM page in SkyUI's Mod Configuration Menu through MCM Helper.
; The page layout is Data/MCM/Config/CHIM/config.json. MCM Helper stores changed values in
; Data/MCM/Settings/CHIM.ini, which chim.dll reads only when Skyrim starts.
; This script adds no hotkeys, events or calls into chim.dll.
Scriptname CHIM_MCMConfig extends MCM_ConfigBase
