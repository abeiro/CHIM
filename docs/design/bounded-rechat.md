# Bounded Rechat

Set RechatMode in the [Dialogue] section of chim.ini to Tight or Conversational. The default is Off.

After a typed or push-to-talk line, up to two additional NPC turns can follow the first response. An example is player → Lydia → Faendal → Lydia. Tight uses the playback listener. Conversational tries the explicitly invited NPC, then the playback listener, then another eligible member of the original audience. After Faendal, only Lydia can answer. Each NPC uses its selected model and saved voice.

The plugin checks registered actor handles on the guarded engine input poll. It requires the same load, cell, nearby distance and line of sight at the start and end of every parent segment and at intervening samples. It checks the candidate again before submission and the child before playback. If input polling is unavailable, late or off the engine main thread, continuation stops.

The audio worker qualifies an exact decoded PCM line with a completed XAudio stream, signal observed during positive gain, and no known stop or voice or device failure. Muted output, missing audio, interrupted or truncated lines and ordinary fallback speech cannot start a follow-up. New input, cancellation, load, disconnect and departure invalidate the exchange.

Requires the paired chevo Rechat server change. The Skyrim input-poll cadence, live NPC hearing, lip sync and configured provider behavior require native acceptance.
