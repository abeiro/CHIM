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
3. The courier is a copy of the vanilla courier, the actor of the `Courier` alias of Skyrim.esm's
   `WICourier` quest (`00039F82`, checked by editor ID), as the old plugin used that quest. chim.dll
   queues `CHIM_Helpers.LetterCourierTrip`, and the trip stays `pending` while it walks:
   - the copy is placed disabled, moved 1500 units behind the player (600 indoors), renamed with
     `courier_name`, and faded in (vanilla Papyrus has no navmesh snap; the engine grounds a moved actor);
   - it walks up with `KeepOffsetFromActor`, checking `CHIM_Functions.letterCourierCurrent` every
     half second, for at most 90 seconds;
   - within 256 units, `letterCourierArrived` takes the fee from the player's Gold001 into the
     courier, as much of it as the player carries (the old plugin's courier did the same), shows
     "<courier> took N letters for X gold." and answers `collected` on the next call;
   - otherwise `letterCourierFailed` answers `failed`, and the server sends the letters free;
   - either way the copy walks off for 8 seconds, fades out and is deleted.
4. A walking trip that has not ended after 150 seconds is `failed`, so a helper lost to a load never
   holds the letters. A load changes the session, so the server's next call starts a new trip.
5. Without that courier actor (the quest is missing, renamed, or its alias is empty), or when the
   helper cannot be queued, the fee is taken at once with the same notice and no actor.

## Letters from NPCs: the vanilla courier

The server sends a letter an NPC wrote to the player with `bgl.letter.queue`
(`playthrough_id`, `session_id`, `letter_id`, `title`, `body`) and reads it back with
`bgl.letter.status` (the same without `title` and `body`). `src/features/bgl/BglLetterNotes.cpp`
answers both on the game thread, for the load being played only (`wrong_session` otherwise).

Queue:

1. The body is stored in `Data/SKSE/Plugins/CHIM/letters/<hash of the title>.txt`, and the title in
   `id-<letter_id>.txt`, so the text survives loads and restarts (`storage_failed` when it cannot).
2. When neither the player nor the courier's container already holds a note with that title, and
   this load did not already send it, `CHIM_Helpers.LetterNoteToCourier` places one copy of
   Skyrim.esm's `DBHandPrintNote` (`000C2BE4`: "Note", no script, never placed in the game),
   names it with the title and hands it to `WICourierScript.addRefToContainer` (quest `00039F82`),
   as the old plugin did. The courier then finds the player like any vanilla delivery.
3. The answer only states what the inventories show now: `receipt` `observed` with
   `observed_delivery` and `player_holding` true when the player holds the note; otherwise
   `queued`, with `courier_holding` true while `WICourierContainerRef` (`00039FB9`, the script's
   `pCourierContainer`) holds it. The server stores its receipts from those fields, so the first
   call usually answers `courier_holding` false and a later one true.

Status answers the same fields and places nothing. After a restart the title comes from the
`id-<letter_id>.txt` file; with no title it answers `queued` with nothing held.

Reading: when the book menu shows a `DBHandPrintNote` whose name has a stored text, the menu is
closed and opened again with the letter (`BookMenu::OpenBookMenu`, as the old plugin's
DynamicDiaryBook did). Its title is the reference's name when read in the world, or the selected
inventory entry's name when read from the inventory. `BookReads` reports only the reopened read,
with the letter's title and text, so the server marks the letter read. Every other book is reported
with that same visible name instead of the base book's name.

Compiled with MSVC; the Papyrus helper is compiled by the `papyrus` target. Nothing here was run in the game.
