# Post-combat companion comments

After the player and participating nearby teammates finish fighting or searching, CHIM waits three quiet seconds. It selects the nearest living, registered participant who is still following, breaking ties by reference ID. If nobody qualifies or dialogue is busy, the encounter is consumed without a comment.

Comments are disabled by default. In chevo, set `dialogue.companion_comments.enabled` and `dialogue.companion_comments.chance` (default 50) at the global, profile or NPC scope. An admitted generation attempt starts the shared 30-second cooldown. A reply that cannot start within 15 seconds is dropped.

The Steam Skyrim 1.6.1170 player update hook observes combat and searching on the game thread. Other runtimes or an occupied hook leave comments unavailable. The request pins the follower's handle, RID, character ID, session and encounter UUID. New input, renewed combat, a load, loss of the socket or departure of that follower stops only the owned line. The server queues one voice result separately from ordinary dialogue and stores no player utterance for it.

Client and server changes must be used together. The feature is independent of the informational combat event log.
