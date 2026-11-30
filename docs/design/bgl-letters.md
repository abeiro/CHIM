# Background Life letters: the courier

The player can write letters to Background Life NPCs from the server's NPC editor (chevo,
`POST /api/v1/bgl/letter/write`). The server's `bgl-letters` worker then asks the game for a courier
with one game call, `bgl.letter.collect`, for every letter still waiting. When the game answers
`collected`, the letters travel and reach their NPCs some game hours later; that part is the
server's. This document describes the game's side, `src/features/bgl/BglLetterCourier.cpp`.

## The call

`bgl.letter.collect` runs on the game thread as a bound task (it keeps the connection that sent it).

Params:

| Field | Meaning |
| --- | --- |
| `playthrough_id`, `session_id` | The load the letters belong to. Another load is refused with `wrong_session`, which the server reads as "ask again later". |
| `request_id` | The trip, 1 to 64 bytes. The server repeats the same id until the trip ends. |
| `courier_name` | Shown to the player (the server sends "Letter Carrier"). |
| `player_name` | Sent for the courier's lines; not used yet. |
| `fee` | Total gold of the trip, 0 to 1,000,000. |
| `letters` | 1 to 20 of `{letter_id, recipient, fee}`; each `letter_id` a different positive integer. |

Result: the same `playthrough_id`, `session_id` and `request_id`, plus `state` (`pending`,
`collected` or `failed`), `letter_ids` (every letter of the trip when `collected`, otherwise empty)
and `charged` (the gold taken).

Errors: `bad_params` for a malformed call (the server then sends the letters without a courier, as
for a game that does not know the method) and `wrong_session`.

## What the game does

1. A repeated `request_id` of the same load answers the remembered trip, so the fee is never taken
   twice. The last 64 trips are kept.
2. A new trip waits (`pending`, nothing remembered) while the player is dead, in combat, in
   dialogue or the game is paused. The server asks again on its next pass and gives up after
   `bgl.courier.timeout_seconds`, sending the letters free.
3. Otherwise the courier takes the fee from the player's Gold001, as much of it as the player
   carries (the old plugin's courier did the same), shows "<courier> took N letters for X gold.",
   and the trip is `collected`.
4. Without the player or Gold001 the trip is `failed` and the server sends the letters free.

No actor appears yet. A courier that walks up to the player, as the old plugin's did, needs a
courier actor base to place; that is the next step and does not change this call.

## Not covered

`bgl.letter.queue` and `bgl.letter.status`, the vanilla courier for letters from an NPC to the
player, are still not answered by this plugin; the server keeps those letters stored.

Compiler and source review only; nothing here was run in the game.
