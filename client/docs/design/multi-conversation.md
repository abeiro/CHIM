# Multichat (Experimental)

Enable Multichat under Voice & Audio and restart the game. A server advertising
`conversation_scopes_v2` is required. Off is the default. Off and older servers
keep a three-NPC picker, one Rechat exchange and one voice at a time.

## Settings

These controls appear only when enabled. The keys below belong to `[Audio]`.

| Key | Default | Range | Meaning |
|---|---|---|---|
| Multichat | 0 | 0–1 | Opt in |
| MultiConversations | 2 | 1–3 | Your conversation plus one nearby conversation by default |
| MultiVoices | 4 | 1–4 | Simultaneous voices across casts, replies and moments |
| MultiGenerations | 2 | 1–2 | Concurrent conversation generations |
| MultiBackgroundVolume | 40 | 1–60 | Percent gain during player conversation speech or microphone capture |
| MultiMinLines, MultiMaxLines | 4, 8 | 4–8 | Automatic scene length in lines |
| MultiPairCooldown | 120 | 1–900 | Seconds before a pair can repeat |
| MultiNextDelay | 180 | 0–900 | Seconds after any automatic pair ends before another can start |
| MultiStartGap | 1.0 | 0–3 | Seconds between spoken line starts across all channels |
| MultiTimingVariation | 20 | 0–50 | Percent variation in line gaps and authorized overlap lengths |
| MultiMembers | 6 | 1–6 | NPCs in the player group |
| MultiOrders | 5 | 1–5 | Recipients within the native order slots |
| MultiOverlap | 10 | 0–100 | Percent eligibility for dynamic overlap |
| MultiOverlapMs | 400 | 0–400 | Maximum overlap at the end of a dynamic line |

The first automatic pair waits at least six seconds after load. Once an
automatic pair finishes or is retired, all pairs wait for MultiNextDelay.
The same two actors must also satisfy their separate pair cooldown.
Existing explicit settings take precedence over defaults.

At 20% variation, a one-second gap ranges from 0.8 to 1.2 seconds and
a 400 ms overlap ranges from 320 to 400 ms. Set variation to zero for
fixed timing. The delay between conversations stays fixed. When both
are ready, player replies take priority over background speech. An
emergency may bypass a remaining gap longer than one second. Adjacent
parts of one speaker's reply continue without a new gap.

## Delivery sequence and ownership

1. The plugin keeps a session-local conversation registry. It assigns the UUID,
   tracks members and their joining numbers and discards stale work on load.
   The picker remains available. No membership or delivery tables are needed.
2. Each player line starts a chain. The request row stores a nullable conversation
   UUID. One open root per negotiated conversation and one legacy slot retain the
   existing seal, one-time claim, budget and heard receipts. New input replaces
   the addressed exchange. Loading invalidates every exchange from the prior session.
3. The 150 ms game-thread poll checks a bounded set of nearby actors. Idle,
   mutually audible pairs within earshot of the player can start [Director
   scenes](director-mode.md) automatically. A reserved actor cannot speak for a
   second cast. Different casts can play together. Background speech continues
   at reduced gain when the player channel speaks or the microphone opens.
   Native subtitles follow the player channel. Stacked subtitles are deferred.

   All casts use the same Director. One call plans the instructions, then
   one model call per line lets the speaker respond to the preceding lines.
   A four to eight line idle conversation therefore uses five to nine model
   calls before any retries or speech synthesis. Idle pairs get no actions.
   At the default limit of two, one slot is reserved for the player's exchange,
   including its Rechat turns. Casts, barks, comments and narrator turns share
   the other slot. A limit of one serializes generation. Casts use their own
   queue scope, so their plans alone never signal a busy player.
   While a player reply is being prepared or played, idle
   casts keep their reservations but start no new model calls. A call already
   in progress may finish. The next beat waits until one second after playback.
   A missing receipt releases the pause after 90 seconds in that phase.
   Each idle scene checks the load once using the existing game clock read.
   Before each model call, speech synthesis and publication, the notification
   server checks that the same socket is still connected. A disconnect retires pending work at the next check.
   Restart the notification server with the updated server code. An older
   broker cannot confirm the socket, so idle scenes will not start.
   Leaving earshot or joining another conversation cancels
   the remaining turns. Only confirmed lines enter the witnessed history.

   Holding push-to-talk lowers background volume. Only open mic applies the
   filler and echo filters. Private speech never uses NPC context.
4. [Rechat](bounded-rechat.md) owns dynamic follow-ups. Its normal next reply
   can start generation while the parent plays. The existing scene decision
   asks for genre and timing together. Missing or uncertain choices wait.
   A brief reaction can overlap the final segment. An emergency can interrupt.
   A request to finish takes precedence except in danger. Scripted turns always
   wait. Combat barks and group acknowledgements may overlap outside turn order
   within the voice and actor limits. Combat and sneaking adjust delivery gain.
   A generated line that never starts produces no spoken memory.
5. A clear direct address or an approaching actor who stays can add a member.
   The actor must cross into the smaller of 350 units and 55% of group range
   while moving and stay for three seconds. Exit uses the full group range.
   Standing nearby, a passing mention, open-mic speech and nearest-target
   fallback do not establish an invitation. Objects cannot walk up. Interiors
   require the same cell. Exteriors allow adjacent cells in the same worldspace.
   The plugin rechecks membership after transcription and before presentation.
   New members affect the next chain. After an idle 90-second reservation the
   plugin retires abandoned exchanges and releases automatic members.
   Addressing a scripted member retires the remaining plan and starts a dynamic
   chain under the same UUID. [Orders](group-conversations.md) still require
   authority and an available native slot. Excess recipients need clarification.
   [Private guests](narrators.md) need a heard invitation on the exact checkpoint.
6. Context selection and the memory worker use witnessed lines by UUID. Legacy
   events keep the earlier grouping rules. Background Life uses its separate
   integer identifier. The worker keeps linked actions with their witnessed
   speech, splits at complete conversation boundaries and processes inseparable
   histories in batches of six before publishing together. Over 18 inseparable
   histories the worker logs the limit and processes a shorter prefix. That
   capacity limit and the normal token ceiling can split a long conversation.
