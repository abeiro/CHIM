# Automatic NPC profiles

Open **NPC profile rules** in the configuration UI. Create a rule, choose an existing profile and enter at least one match condition. The rule only applies when an NPC first registers. You can still change that NPC's profile later.

- Every filled condition must match. Race, gender and class use exact text, ignoring case and surrounding spaces. Race uses the identifier sent by the game, such as `NordRace`. Class uses the localized display name sent by the game.
- For placed NPCs, **Base or template plugin** means the plugin that owns the base NPC record. For an actor spawned at run time, it means the plugin that owns the decoded template record. Use the filename including its plugin. An unknown base or template cannot match a plugin condition.
- **Local FormID** is optional and requires the plugin. Enter the hexadecimal ID within that plugin, without the load-order prefix. Short IDs are padded to eight digits. The reference ID of the placed actor is separate.
- **Faction** is optional and matches any membership the game reported for the NPC, whether or not a prompt may name it. Give the faction's name (the game's or the one shown on the Factions page, ignoring case) or `Plugin.esp|0001BCC0` with the local FormID.
- The highest priority wins. When priorities tie, the rule with the lower ID wins. Disabled rules and rules with a deleted target profile are skipped. With no valid match, the NPC inherits the existing default.
- Changing a rule does not reassign existing NPCs. Registration keeps its usual activation policy and preserves explicit voice settings, biography and Custom text.

## Rules and the follower profile

Profile rules apply once, when an NPC first registers. They never run again, so a rule cannot react to an NPC joining or leaving your party.

For followers, use the **Follower profile** setting (Settings → Conversations → How NPCs reply). While an NPC is in your party, that profile applies in place of its own; when it leaves, its own profile applies again. Nothing is reassigned. See the ConfigManager README, "Follower profile".

To give likely companions a profile the first time they are seen, add a rule with the faction `Skyrim.esm|0005C84D` (PotentialFollowerFaction). That assigns the profile at registration and stays after they leave your party.

The Doctrine migration creates an empty rule table. Apply normal migrations before serving the updated application. Rolling back the migration removes rules and keeps profile IDs already assigned to NPCs.
