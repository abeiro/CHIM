# Sample plugin action

Source only. The CHIM Papyrus build compiles `papyrus/Source` and does not compile this folder,
and CHIM.esp has no quest for these scripts.

`SamplePluginActionHandler.psc` registers `sample:acknowledge` for the current load and, if a
player window later starts that action, reports `skipped` without changing the target.
`SamplePluginActionPlayerAlias.psc` registers again from `OnPlayerLoadGame`.

Copy both into the mod that owns the action, attach them to that mod's start-game-enabled quest
and player alias, and compile with `papyrus/Source/CHIMInteractExtensions.psc` and the SKSE
sources on the import path.

The player window and the narrator are specified in
[docs/design/plugin-actions.md](../../docs/design/plugin-actions.md). `beginPlayerAction` is not
called by this sample, and nothing in `chim.dll` calls it either.
