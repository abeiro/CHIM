# NPC spell awareness

Direct typed and push-to-talk lines can carry the chosen NPC's current ordinary
spells. The reader samples the same loaded actor, load session and game times as
the request. Only the resulting values go to the transport.

On Skyrim AE 1.6.1170 the engine's spell visitor includes runtime additions,
resolved base spells (including inherited template spells), and race spells.
The reader keeps unique castable ordinary spell IDs and their names. Powers,
abilities and constant effects are excluded. Witnessed casts continue through
the existing event path.

The reader checks the game thread and the loaded actor. It examines up to 1,024
callbacks and 128 named spells. The request allows 24 KiB for the complete
observation, with a 160-byte name limit. An unresolved name, an unqualified leveled list, or an exceeded
limit marks the list incomplete. Unsupported runtimes and unavailable actors
omit the observation. An observed empty list has an explicit completeness flag.

The server must understand and strip `listener_spells` before this client is
deployed. Deploy the server first and roll back the client first. An older
server can store an unknown field in its normal request history.
