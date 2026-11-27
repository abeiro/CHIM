Scriptname SamplePluginActionPlayerAlias extends ReferenceAlias
{Player alias for SamplePluginActionHandler. Not shipped in CHIM.esp.}

Event OnPlayerLoadGame()
	(GetOwningQuest() as SamplePluginActionHandler).Subscribe()
EndEvent
