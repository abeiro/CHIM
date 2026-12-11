# Integration for other mods

Other mods talk to CHIM 4 through `CHIM_API`, the game API: context events, turns, a busy mouth,
overrides and the Interact chooser. See [plugins/game-api.md](plugins/game-api.md).

The old `CHIM_Functions` calls `sendContextEvent`, `requestExtensionComment`, `setMouthBusy` and
`isMouthBusy` were removed in game API 2. Use `CHIM_API.SendContextEvent`, `CHIM_API.RequestTurn`,
`CHIM_API.SetMouthBusy` and `CHIM_API.IsMouthBusy`.
