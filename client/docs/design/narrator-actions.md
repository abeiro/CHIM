# Typed narrator actions

The private narrator can grant the player one bounded effect after its reply to the player's own
line. These are typed actions that the player confirms:

| Action | Effect | Checked again in the game |
|---|---|---|
| `narrator_spawn_item` | Adds `count` of one item to the player. | The form loads from its plugin (matched without regard to case) and local FormID. Its type is weapon, armor, potion, ingredient, misc item, ammo, book, scroll, soul gem or light. It is a playable inventory object and not gold. `count` is 1 to 100. The player's count must rise by exactly `count`. |
| `narrator_give_gold` | Adds `amount` gold (Gold001). | `amount` is 1 to 10000. The player's gold must rise by exactly that much. |
| `narrator_teleport` | Moves the player to a place's map marker. | The location and marker load. The marker has map data and is `kCanTravelTo`: the player discovered it, the same rule the world map uses for fast travel. The player is not in combat. |

The server owns the choice and ships all three disabled (see the chim ActionsManager README,
"Narrator actions"). The model never writes a form, count, amount, place or console text.

Source: `src/features/narrator/NarratorActions.{h,cpp}`.

## Offer

Only while health reports `server.capabilities.narrator_actions` as JSON `true`
(`ServerHandshake::narratorActionsGeneration()`). Only on the narrator checkpoint `generate` that
answers the player's own line: no trigger, book reading, book summary, Smart Wait, scene commentary or
bound object. That generate carries:

```json
"narrator_actions": ["narrator_spawn_item", "narrator_give_gold", "narrator_teleport"]
```

The plugin records that operation id, the load session and the connection generation. A newer offer
replaces it. A question of another operation that is still waiting is cancelled (`new_line`).

## narrator.action

A `message_available` frame with `message_type` `narrator.action` is fetched from
`/api/v1/messages/<id>`, like a dialogue result:

```json
{"type": "narrator.action", "action_receipt": 1, "origin_request_id": "…", "chain_id": "<operation id>",
 "session_id": "…", "narrator_id": "…", "narrator_name": "<configured name>",
 "result": {"kind": "narrator_action", "action": "narrator_give_gold", "owner_rid": "00000014",
            "narrator_give_gold": {"amount": 250}}}
```

The plugin accepts it only when all of these hold:
- the session is the one being played;
- `chain_id` is the recorded operation;
- the connection generation is unchanged;
- no other narrator question is waiting;
- the result has exactly the documented shape.

It is accepted at most once. A replayed message id does nothing. A malformed result is refused
(`binding_mismatch`, `form_invalid`, `count_invalid`, `amount_invalid` or `marker_unavailable`). A
message for another operation is cancelled (`superseded`).

## Confirmation

The question waits until the narrator's reply of that operation has finished playing and its child
was applied (`noteReplyPlayed`), the chat is closed and no menu, pause or other CHIM window owns the
screen. While the chat is open, the player sees one notice. The question names the narrator by its
configured name, never by a fixed word ("Your narrator" only when no name is known), and states the
exact effect:

> Sheogorath wants to give you 3 x Potion of Healing.
>
> Allow it?

It is shown in the CHIM confirmation (kind `narrator`, buttons Cancel / Allow, Cancel focused,
page version 8). The game's message box (Cancel / Allow) asks instead when the dialog cannot own
the screen. Only Allow runs it.

These all run nothing and ask for no reply:
- Cancel, Escape or the close control: `player_cancel`.
- An NPC direct line: `new_line`.
- Push-to-talk: `push_to_talk`.
- Cancel Reply, a target switch, a disconnect, or a reply that could not be played: `reply_cancelled`.
- Waiting more than 90 s to be shown, or 60 s for an answer: `expired`.
- A game menu over the dialog: `interrupted`.
- A load discards the question and its report.

## Receipts

Every narrator.action is marked `action_receipt: 1`. The report uses the shared route
(see [Dialogue actions, "Action receipts"](dialogue-actions.md#action-receipts)) with `owner_rid`
`00000014` and `character_id` `null`, because a narrator has no NPC. `ActionReceipts::prepare()`
accepts a `narrator_action` result only with that owner and no `character_id`.

| Outcome | Reasons |
|---|---|
| applied | `item_spawned`, `gold_given`, `teleported` (the move was started) |
| refused | `binding_mismatch`, `form_invalid`, `count_invalid`, `amount_invalid`, `marker_unavailable`, `marker_undiscovered`, `combat`, `confirm_unavailable` |
| cancelled | `player_cancel`, `new_line`, `push_to_talk`, `reply_cancelled`, `superseded`, `expired`, `interrupted` |
| failed | `apply_failed` (the count did not change as expected) |

## Not done

- Not tested in game.
- There is no INI switch on the game side. The server metadata switch (off by default) decides, and a narrator whose own `narrator_actions_enabled` is false gets none of them (Narrators page, Behaviour tab).
