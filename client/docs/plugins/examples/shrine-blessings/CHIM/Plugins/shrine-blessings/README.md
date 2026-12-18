# Shrine Blessings for CHIM (server half)

NPCs notice when the player prays at a shrine, remember recent blessings and may grant one
themselves.

- Records `plugin.shrine-blessings.prayed` events in its `log` table (schema `plugin_shrine_blessings`).
- Adds a `recent_blessings` prompt section with `promptSection()`.
- Answers the turn the game asks for after a prayer (`plugin.turn.requested`) with one short line.
- Offers NPCs the `GrantBlessing` action. The player confirms it, the game casts the blessing, and
  the NPC says one line afterwards.
- Shows a Blessings page from `web/index.php`, with its settings form, and answers
  `GET /api/v1/plugin/shrine-blessings/blessings`.

Needs `ShrineBlessings.esp` and CHIM 4 with plugin API 1.0 or newer.
