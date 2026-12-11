# Shrine Blessings for CHIM (server half)

NPCs notice when the player prays at a shrine, remember recent blessings and may grant one
themselves.

- Records `ext.shrine-blessings.prayed` events in `ext_shrine_blessings_log`.
- Adds a `recent_blessings` prompt section.
- Writes the prompt of the comment a nearby NPC makes after a prayer.
- Offers NPCs the `GrantBlessing` action. The player confirms it, the game casts the blessing, and
  the NPC says one line afterwards.
- Shows a Blessings page, with its settings form, and a `GET /api/v1/ext/shrine-blessings/blessings` route.

Needs `ShrineBlessings.esp` and CHIM 4 with chevo extension API 1.10.0 or newer.
