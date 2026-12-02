# Post-combat companion comments

After the player and participating nearby teammates finish fighting or searching, CHIM waits three quiet seconds. It selects the nearest living, registered participant who is still following, breaking ties by reference ID. If nobody qualifies or dialogue is busy, the encounter is consumed without a comment.

Comments are disabled by default. In chevo, set `dialogue.companion_comments.enabled` and `dialogue.companion_comments.chance` (default 50) at the global, profile or NPC scope. An admitted generation attempt starts the shared 30-second cooldown. A reply that cannot start within 15 seconds is dropped.

The Steam Skyrim 1.6.1170 player update hook observes combat and searching on the game thread. Other runtimes or an occupied hook leave comments unavailable. The request pins the follower's handle, RID, character ID, session and encounter UUID. New input, renewed combat, a load, loss of the socket or departure of that follower stops only the owned line. The server queues one voice result separately from ordinary dialogue and stores no player utterance for it.

Client and server changes must be used together. The feature is independent of the informational combat event log.

## Game event comments

The player's level-ups, learned shouts and Words of Power come from the game's tracked statistics (`TESTrackedStatsEvent`: `Level Increases`, `Shouts Learned`, `Words of Power Learned`); the player's bleedout comes from `TESEnterBleedoutEvent`. Each is sent at once as a `player.action` context event (actions `level_up` with `level`, `shout_learned`, `word_learned` and `bleedout`), whatever the server's comment settings.

Only the newest event is then held, for up to 90 seconds, until the player is out of combat, any fight is settled and no speech, capture, narrator reply or other comment has priority. One nearby NPC is chosen once: a follower before anyone else, then the nearest idle speaker, with ties going to the lower form ID. The plugin posts one `dialogue.event_comment` with that speaker's identity and `event`, in the same single place as a post-combat comment, so the same playback checks, 15-second start limit and cancellation apply. An event that expires, crosses a load or finds nobody is dropped. Nothing is asked unless the server reports `event_comments`.

In chevo, `dialogue.event_comments.types` (default `[]`) and `dialogue.event_comments.chance` (default 50) decide at the global, profile or NPC scope whether the chosen NPC speaks. Event comments share the post-combat comment's 30-second cooldown. They are sampled on the same player update hook, so they are unavailable where that hook is.
