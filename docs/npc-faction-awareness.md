# NPC faction awareness

The answering NPC can use its own current ranks in the College of Winterhold, Thieves Guild, Dark Brotherhood sanctuary faction, and Companions. The game supplies the effective rank as a number. It does not supply an official title. These readings do not identify other actors' memberships or grant access to information or actions.

Chevo asks the game once for an admitted direct typed or push-to-talk turn, when the NPC's inherited `context.include.listener_factions` setting is on. The client must still hold the original ready load, exact actor handle, registration and turn. One optional read can wait for the guarded engine input poll. Disabled, absent, late or unavailable data adds no faction context, and dialogue can continue.

The reader is qualified on Skyrim AE 1.6.1170. Server and client must both support the request. Install the compatible server first. The server keeps the faction values out of stored input, extension prompt filters and full prompt logs.
