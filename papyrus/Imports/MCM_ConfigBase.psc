; Compile-time stand-in for MCM Helper's MCM_ConfigBase, so the CHIM scripts compile on a machine
; without the MCM Helper sources. It is searched after the configured import folders, so a real
; MCM Helper source wins when present. It is never compiled into the mod or deployed: in game,
; MCM Helper's own MCM_ConfigBase.pex is used. Declare here only what CHIM scripts call or override.
Scriptname MCM_ConfigBase extends Quest
