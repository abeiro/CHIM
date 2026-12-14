# Bounded Rechat

[Multichat](multi-conversation.md) scopes the exchange to the conversation UUID.
A new player line replaces that exchange. A load retires the old session. The
roster and budget stay frozen through each exchange. The ordinary next reply can
begin generation early. The scene decision can allow a short overlap or an
emergency interruption. The sequential timing below describes the default mode.

Set RechatMode in the [Dialogue] section of chim.ini to Tight, Conversational, Group or Random. The default is Off. The plugin captures the same audience for every mode and sends the mode as `rechat_mode`; the server orders the follow-ups. Group tries the other hearers before the invited and addressed NPCs, and Random has the server pick Tight, Conversational or Group once for each exchange. A server that knows only Tight and Conversational answers Group and Random with a 400, so the line is not sent; a server's own `dialogue.rechat.mode` still replaces the game's choice.

The Rechat Mode control in CHIM Chat is a dropdown with Off, Tight, Conversational, Group and Random. The choice applies from the player's next line until the game is closed, and the next start uses chim.ini again; the plugin never writes chim.ini. Changing the mode ends the follow-up exchange in progress, as a new line does (`rechat_mode_changed mode= previous= source=chat`). The page shows a mode only after the plugin answers with the one in use.

`RechatOffWhileSneaking` in the same section (default 1) holds Rechat back while the player sneaks. A player line spoken while sneaking starts no exchange: the root request carries no Rechat fields. If the player starts sneaking during an exchange, the plugin sends no further `dialogue.rechat`, closes the server's open Rechat, and lets the line that is playing finish. Hearing is checked by `[Context] ListenDistance` only; there is no same-cell test, because nearby actors can be in adjacent exterior cells. NPCs going to bed, asleep, waking up or unconscious take no part in Rechat: they are left out of the audience and, if one falls asleep or unconscious mid-exchange, the exchange ends.

After a typed or push-to-talk line, additional NPC turns can follow the first response. `RechatMaxTurns` in the [Dialogue] section sets how many (default 2; 0 means no limit), and the plugin sends it with the root request as `rechat_max_turns`. An example is player → Lydia → Faendal → Lydia. Tight uses the playback listener. Conversational tries the explicitly invited NPC, then the playback listener, then another eligible member of the original audience. A follow-up sees the other NPCs nearby and may speak to any of them, or to the player, instead of the NPC it answers; its lines are split and addressed like any other reply. The next speaker is chosen the same way as after the first reply, never the NPC who just spoke, and a follow-up spoken to the player ends the exchange. Each follow-up line carries `rechat.answers`, the NPC whose line it answers, which the plugin checks instead of the line's listener. The last allowed turn is asked to bring the exchange to a natural end. The next turn waits for every line, and the exchange ends after the last line of the last turn. Each NPC uses its selected model and saved voice.

The plugin checks registered actor handles on the guarded engine input poll. It records who can hear each NPC segment just before the segment starts and keeps sampling the actors while it plays. It checks the candidate again before submission and the child before playback. If input polling is unavailable, late or off the engine main thread, continuation stops.

A continuation sent on the engine main thread can also carry integer `sleep_orders` and `action_receipts` for the pinned responder, when that actor can be sent to bed, would pass the direct offer's distance, slot and quest checks, and both capabilities are the same live generation. The continuation does not advertise Follow, Wait, Sit or Release. The offer keeps the cancellation fence from when it was stored. A result is taken only when its action is `go_to_sleep`, its verb is `sleep`, and `result.rechat_parent_request_id` matches that parent and the owner is that responder. A wrong action or a malformed verb leaves the offer in place. The next continuation can be chosen while an earlier turn's sleep action is still unread, so each parent keeps its own offer until that action is taken, it times out, or the offer is invalidated. A normal end does not invalidate it: the last turn, no next speaker, and a rejected later continuation leave earlier admitted offers in place. A rejected or unsent continuation withdraws only that latest parent. Reset, a new root, new input, push-to-talk, a fence change, player cancellation, disconnect, a changed load, and an unsafe break drop the chain's remaining offers. A new line does that by resetting the exchange. An order already taken under an older fence is refused when that fence has moved. An unsafe break is unproven or interrupted speech, a changed turn, a missing speaker, no hearers, a departed group member, sneaking, or a spoken receipt that was withdrawn or rejected. At most 1000 offers wait. That is the upper bound accepted for `RechatMaxTurns` and for the server's `rechat_max_turns`; a setting of 0 still allows unlimited turns, and further sleep offers stop at the bound. A rejected continuation still ends the exchange and withdraws only the parent it did not admit. Turn limits, speaker selection and speech proof stay as they are. An older server ignores the two fields. A continuation that is not built on the engine main thread stays speech-only. Group text, group voice, instruction, welcome, cheatmode and multi-actor Director scenes are not part of this offer.

A continuation can independently offer Toast for its pinned responder. The game requires the same live generation for `toast` and `action_receipts`, checks that the actor is eligible to raise a toast, and stores one offer for this parent. The server also checks the responder's profile permission and the in-game cooldown. It returns `result.toast: true` with the admitted `rechat_parent_request_id` and a receipt marker. The result consumes that actor's offer. The same exchange cancellation and load checks fence the toast until it ends. A normal end leaves the offer available until its expiry. The receipt records when the two idle requests were issued and leaves animation completion unconfirmed.

Each segment's spoken receipt is sent as the segment starts playing, so the server can choose and generate the next turn while the final segment is playing. This works with or without TTS: a line without audio plays as timed subtitles with mouth movement, like any other line. The follow-up line waits in the speech queue until the current line ends. New input, cancellation, load, disconnect, an interrupted segment and departure invalidate the exchange. Leaving the place of the root line also ends it and closes the server's Rechat (`rechat_ended reason=place_changed`): an interior is its own place, and every exterior cell of one worldspace is one place, the narrator's rule, so walking across a cell border in the wild keeps the exchange going while going through a door does not.

A segment with an inline stage direction can carry ordered playback parts when both the game and server support part receipts. The NPC still owns the reply and its listener. The direction does not get a separate turn, change the addressed actor, or trigger a gesture. This segment sends one playback receipt after its parts end. The receipt distinguishes finished audio, timed text, and parts whose delivery could not be proven. An interrupted multipart segment never advances the exchange. A completed multipart segment still participates in the existing rules for picking the next speaker.

In a [group conversation](group-conversations.md) the root request also carries `rechat_roster`, the members chosen in the chat. Only they can take a follow-up; the audience, hearers and presence are unchanged.

A follow-up belongs to the same conversation as its root line: the server copies the root request's stored `conversation_id` to every follow-up and its context events, and ignores any value the client sends with `dialogue.rechat` (see "Conversation continuity" in the README). The Rechat choice, `RechatMaxTurns` and the turn rules above are unchanged.

## Streamed reply lines

A root request that carries `rechat_mode` also carries `rechat_streaming: true`, a JSON boolean. It tells the server this plugin can play a reply's lines before the server knows how many there will be. The flag is sent only on the root request. The server applies it to every follow-up of the exchange, and `dialogue.rechat` does not repeat it. A root request without Rechat fields (Rechat off, the player sneaking, too small an audience) carries no flag. An older server ignores it.

Two line shapes are accepted:

- Negotiated streaming: when the root request carried the flag and the server streams the reply, lines published during generation have `segment.count: null`. The final line carries the real count and has `segment.index == count - 1`.
- Counted fallback: an older server, a root request without the flag, or a reply the server does not stream sends every line with its index and the real count, as before.

Each Rechat line's `segment` decides whether it is the last line of its reply. Only when `segment.count` is a positive whole number and `segment.index` equals `count - 1` is the line the last. A missing `segment`, a missing, null or non-integer `count`, or a missing, null, negative or out-of-range `index` means the line is not the last. Values above the signed 64-bit range are also read as not last.

Next turn: the reply's set of lines is sealed once its counted final is known. Only the spoken receipt that completes the full sealed set (the server has a receipt for every index from 0 to `count - 1`) can return `rechat_next`. Receipts are separate requests and can arrive out of order, so the completing receipt may be an earlier index than the final, for example index 1 arriving after index 3 of a four-line reply. The plugin accepts `rechat_next` from the receipt of any line of the current turn. Every line of a reply shares its request and speaker, so whichever line carries it becomes the parent of the follow-up.

Playback start and output completion are separate events:

- Playback start sends the line's spoken receipt (`status: "spoken"`), with or without audio. It records that the line began.
- Output completion is the line's end. The exchange closes after the last turn only when the known last line of that turn has ended as played. A line that ends interrupted or skipped after its receipt closes the server's Rechat and ends the exchange. The relationship output report is sent only when audio output completes.

Effects:

- If the last turn's counted final never arrives, the exchange is not closed by playback. The next player line, cancellation, load or disconnect clears the idle exchange.
- With the counted fallback, the last line is still recognised and nothing changes.
- Root (ordinal 0) and follow-up lines are read the same way.
- The load epoch, session, chain and ordinal checks, and the cancel and interruption paths, are unchanged: a line from a replaced game or a stopped exchange is still dropped or skipped.

Rollout: either side can be deployed first. With a new server and an older plugin, the flag is absent and the server must use the counted fallback, since an older plugin treats a line without a count as the last. Any deployed pair of versions is compatible for exchanges started after deployment.

After a plugin rollback, the old plugin stops sending the flag and receives counted lines. An older server cannot seal an in-flight reply with buffered `count: null` lines. Let in-flight streamed replies drain before the rollback, or start a fresh exchange (a new player line) after it. An old server ignores the flag and sends counted lines, which this plugin reads correctly.

## Next speaker chosen after the reply

The server can let a JEV connector choose who speaks next in a Conversational exchange, or end it, once a reply has been played to its end. It is off by default and is set on the server only: `dialogue.rechat.jev_decision` switches it on and `dialogue.rechat.jev_connector_id` names the JEV connector, apart from the Decisions model of action resolution (see the server's ConfigManager README). There is no INI setting.

A root request that carries `rechat_mode` also carries `rechat_completion: true`, a JSON boolean: this plugin can report when a whole reply was played. The server answers only on the reply lines: when it uses the choice for the exchange, every Rechat line carries `result.rechat.completion: true`. A line without it, from an older server, with the setting off, or in a mode other than Conversational (after the server's own `dialogue.rechat.mode`), plays exactly as described above, and Tight and the start timing never change.

In an exchange that uses the choice:

- Each line still sends its spoken receipt when it starts. The server records it but returns no `rechat_next` for it.
- When a line ends as played, it counts only with proven output: its audio reported played to its end by the audio device, or, without usable audio, its subtitle dispatched and shown for the whole reading time. A line that only ran its time proves nothing. Its actor samples must still be fresh, it must belong to the turn's request, and its index must be the next of the turn (0, 1, 2, ...), so a lost, skipped or reordered line breaks the turn. The turn keeps only the hearers who heard every line in range. While the game is paused such a line keeps its samples, as the speaker holds its time.
- After the known last line of the turn counts, the next Rechat poll on the game thread checks the whole reply again: the same exchange, load, turn and request, no line playing and no follow-up pending, the game not paused (it waits for a later poll), the player not sneaking and the speaker present. The turn's hearers are narrowed to the group members still in the group and those who can hear the speaker now; with none left the exchange ends. Only then does the plugin send one more `dialogue.spoken` for that line, with `status: "spoken"`, those hearers as `rechat_hearers`, and `rechat_completion: {"count": N}`, the reply's line count. The server never applies this report as a start receipt. The answer's `rechat_next` names the next speaker; it is checked and sent as `dialogue.rechat` the same way as above (live hearing, the group roster, sneaking, cancellation). An answer without it ends the exchange.
- An unproven line, an interrupted or skipped line, a stale answer or a failed report ends the exchange and closes the server's Rechat. Nothing is retried or caught up.
- The last allowed turn is not reported; it ends as above.

The server waits for its model before answering the report, within its own Decisions time limit, so the follow-up starts after that wait instead of during the last line. Each opted-in exchange waits for one decision at a time, so its latency adds to every turn. A root line in such an exchange also asks for actor samples on its speaker ticks, as follow-ups do, because event polling can be sparse; the answer never cuts the root reply.

Turning the setting off, or rolling back either side, does not change an exchange already in flight: its lines keep the completion they were sent with, so let it finish or start a fresh exchange after the change.

The off-game probe checks the last-line rule against these JSON shapes. Audible playback, start timing and output completion require native acceptance.

Requires the paired chim Rechat server change. The Skyrim input-poll cadence, live NPC hearing, lip sync and configured provider behavior require native acceptance.
