# NPC faction awareness

## Registration

Every `npc.add` carries `npc.factions`, the actor's current memberships read on the game thread:

```json
{"rid": "00072834", "plugin": "Skyrim.esm", "name": "Blades", "rank": 0, "vendor": true, "crime": true}
```

`name` is the faction's display name and is empty when the record has none. `vendor` marks a faction that sells goods or services and `crime` the faction the NPC reports crimes to; both are only written when true. Base record factions and the changes of the save are merged, a negative rank is not a membership, and run-time (FF) factions are left out. At most 128 memberships are sent; above that, nameless factions that neither trade nor take crime reports are dropped first. The list is always sent, also when empty, and the server replaces what it stored for the NPC. It decides which factions any prompt may show.

Memberships are read when the NPC is registered, so a change during a session reaches the server with the next load or manual activation.

## Relationship records

Every `npc.add` of an actor also carries `npc.relationships`, the relationship records (RELA) of its base record, read on the game thread by `ActorRelationships`:

```json
{"rid": "00013BBA", "plugin": "Skyrim.esm", "name": "Proventus Avenicci", "role": "parent", "label": "Father", "family": true, "rank": 3}
```

`rid` and `plugin` are the other NPC's base record. `role` is that NPC's member in the record: `parent` for the record's first NPC, `child` for its second (in Skyrim.esm, `ProventusAvenicciAdrianneAvenicci` names Proventus first). `label` is the association type's title for that member and sex, `family` its family flag, and `rank` the game's relationship rank, 4 (Lover) to -4 (Archnemesis). A run-time base takes the records of the plugin record its face comes from; records whose other NPC is a run-time form, or has no owning plugin, are left out; at most 64 are sent. The list is always sent for an actor, also when empty, and the server replaces what it stored. It uses family records to start NPC -> NPC sentiments when the bio has no seed for the other NPC (`server/managers/SentimentManager/README.md`). As the registry is cleared on each load, NPCs registered by an older DLL send their records with the next load where they are met.

The server can also ask for them at any time with the game method `npc.relationships.get` (`features/rpc/RelationshipRpc`): params `{"plugin", "base_formid"}` (or `{"plugin", "refid"}` for a placed reference), answer `{"base_rid", "relationships": [...]}` in the shape above, or `npc_not_found`. It reads only plugin records, on the socket thread: the game thread stops while the game window is in the background, which is when the user is on the server pages. The form map lookup takes its own lock, and base records and their relationship records do not change after the data loads (SetRelationshipRank, the one exception, runs on the script thread). The NPC need not be loaded or near the player.

## The answering NPC's guild ranks

The answering NPC can use its own current ranks in the College of Winterhold, Thieves Guild, Dark Brotherhood sanctuary faction, and Companions. The game supplies the effective rank as a number. It does not supply an official title. This listener snapshot does not identify other actors' memberships or grant access to information or actions. Nearby actors are a separate field, described below.

The client captures one short-lived snapshot on the engine main thread as it prepares a direct typed or push-to-talk turn. Chim requests it only after admitting the same listener and checking the inherited context.include.listener_factions setting. A disabled setting keeps any request-time capture local to the client. The RPC can take the snapshot once, while its original turn, load, registration and connection are current. Unavailable snapshots add no faction context and dialogue can continue.

The reader is qualified on Skyrim AE 1.6.1170. Server and client must both support the request. Install the compatible server first. The server keeps the faction values out of stored input, extension prompt filters and full prompt logs.

## Nearby actors

A separate field, `nearby_actor_factions`, can ride on the player's ordinary direct typed or spoken line. It does not change the listener snapshot above, and it does not send ranks.

The client reads it only while the live health answer has `server.capabilities.nearby_actor_factions` as JSON `true`. The read happens on the engine main thread in the same pass that lists actors already present, for at most eight live named NPCs other than the player and the listener. A repeated reference is not read twice, and a reference listed twice is left out. Membership is confirmed only for these original Skyrim.esm factions: College of Winterhold, Whiterun Guard, Imperial Legion, Stormcloaks, Greybeards and Companions. Each target names the actor and the local form IDs that were confirmed.

The line keeps the connection number from that health answer. Before the request is written, a changed capability or a changed load removes only `nearby_actor_factions`. The rest of the line is still sent. Faction IDs are not written to the log. An older server that does not advertise the capability is not sent the field.
