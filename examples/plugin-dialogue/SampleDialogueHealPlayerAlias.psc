Scriptname SampleDialogueHealPlayerAlias extends ReferenceAlias
{Player alias for SampleDialogueHeal. Not shipped in CHIM.esp.}

Event OnPlayerLoadGame()
	(GetOwningQuest() as SampleDialogueHeal).Subscribe()
EndEvent
