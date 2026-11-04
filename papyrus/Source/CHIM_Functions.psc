; Native functions provided by chim.dll (src/skyrim/Papyrus.cpp). CHIM's own scripts and other
; mods call them as global functions, for example: String v = CHIM_Functions.getChimServerVersion()
; Every function declared here must be registered in Papyrus::registerFunctions, and the other way round.
Scriptname CHIM_Functions

; Version of the CHIM server the plugin talks to. Stub: returns "unknown" until the server
; reports its version to the plugin.
String function getChimServerVersion() Global Native
