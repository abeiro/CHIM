# Bounded Rechat

Set RechatMode in the [Dialogue] section of chim.ini to Tight or Conversational. The default is Off.

After a typed or push-to-talk line, additional NPC turns can follow the first response. `RechatMaxTurns` in the [Dialogue] section sets how many (default 2; 0 means no limit), and the plugin sends it with the root request as `rechat_max_turns`. An example is player → Lydia → Faendal → Lydia. Tight uses the playback listener. Conversational tries the explicitly invited NPC, then the playback listener, then another eligible member of the original audience. After Faendal, only Lydia can answer, and later turns keep alternating between the same two NPCs. The last allowed turn is asked to bring the exchange to a natural end. A follow-up reply is split into lines like any other reply, all spoken to the NPC it answers; the next turn waits for every line, and the exchange ends after the last line of the last turn. Each NPC uses its selected model and saved voice.

The plugin checks registered actor handles on the guarded engine input poll. It records who can hear each NPC segment just before the segment starts and keeps sampling the actors while it plays. It checks the candidate again before submission and the child before playback. If input polling is unavailable, late or off the engine main thread, continuation stops.

Each segment's spoken receipt is sent as the segment starts, so the server chooses and generates the next turn while the last segment still plays. This works with or without TTS: a line without audio plays as timed subtitles with mouth movement, like any other line. The follow-up line waits in the speech queue until the current line ends. New input, cancellation, load, disconnect, an interrupted segment and departure invalidate the exchange.

Requires the paired chevo Rechat server change. The Skyrim input-poll cadence, live NPC hearing, lip sync and configured provider behavior require native acceptance.
