# NPC faction awareness

The answering NPC can use its own current ranks in the College of Winterhold, Thieves Guild, Dark Brotherhood sanctuary faction, and Companions. The game supplies the effective rank as a number. It does not supply an official title. These readings do not identify other actors' memberships or grant access to information or actions.

The client captures one short-lived snapshot on the engine main thread as it prepares a direct typed or push-to-talk turn. Chevo requests it only after admitting the same listener and checking the inherited context.include.listener_factions setting. A disabled setting keeps any request-time capture local to the client. The RPC can take the snapshot once, while its original turn, load, registration and connection are current. Unavailable snapshots add no faction context and dialogue can continue.

The reader is qualified on Skyrim AE 1.6.1170. Server and client must both support the request. Install the compatible server first. The server keeps the faction values out of stored input, extension prompt filters and full prompt logs.
