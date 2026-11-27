# Dialogue actions (two-step resolution)

The server can choose an NPC's action in two LLM calls (chevo setting `dialogue.action_resolution:
two_step`). The reply's lines stream as usual and carry no action; the resolved action follows in
its own queue message, `dialogue.action`. The server only does this for a line that says the plugin
reads those messages.

## Request

Every typed or spoken player line (`input_mode` `standard` or `voice`) carries
`"dialogue_actions": 1`. Without it the server keeps the single-call path, where an order or a sale
rides on the reply's first line. A line that also carries `confirmed_trading` carries
`confirmed_trading_two_step` beside it, so the sale may arrive on `dialogue.action` instead.

## dialogue.action

Its `message_available` frame has `message_type: "dialogue.action"`. The plugin fetches it like a
`dialogue.result` (`GET /api/v1/messages/<id>`); `DialogueResults`
hands any payload of type `dialogue.action` to `DialogueActions::onMessage()`:

```json
{
  "type": "dialogue.action", "origin_request_id": "…", "chain_id": "…", "session_id": "…",
  "result": {
    "kind": "npc_action", "action": "follow_player", "owner_rid": "0001A694", "character_id": 42,
    "companion_order": {"verb": "follow", "chain_id": "…", "owner_rid": "0001A694", "character_id": 42}
  }
}
```

- The message must belong to the session it was fetched for.
- `companion_order`: `CompanionOrders::takeActionOrder()` checks it against the open offer exactly
  as `takeReplyOrder()` does for a reply line (chain, NPC, character, session, lifetime), without
  the first-segment rule, and queues it. The offer is closed either way.
- `trade_offer`: `ConfirmedTrading::takeActionOffer()` checks it against the open sale exactly as
  `takeReplyOffer()` does (chain, NPC, character, session, lifetime, count, name and price), using
  the message's owner and character in place of a speech line. The purchase is queued only once the
  original reply's first NPC segment was accepted for playback. The action may arrive while that
  reply is still in the ordered fetch queue; a missed, cancelled or stale reply is rejected. See
  [Confirmed trading](confirmed-trading.md).
- `inspect`: see below.

## Inspect

```json
"result": {"kind": "npc_action", "action": "inspect", "owner_rid": "0001A694", "character_id": 42,
           "inspect": {"target_rid": "FF000123", "target_name": "Wolf"}}
```

1. On the game thread `DialogueActions::startInspect()` checks that the NPC is still the managed
   agent with that `character_id` in this session, that NPC and target are loaded and different,
   and that the NPC is alive and not fighting. It records the action under its message ID (one per
   NPC; a newer one replaces it; 90 s at most; cleared on load or new game) and queues
   `CHIM_Helpers.InspectTarget(npc, target, actionId)`.
2. `InspectTarget` (Papyrus) looks at the target. Within 384 units (about 5 m) it does not walk;
   farther, it walks there with `KeepOffsetFromActor`, checking the distance every 0.5 s for at
   most 15 s (`PathToReference` could block forever on an NPC held by a follow package or a
   conversation), and gives up when it is still beyond 512. By a dead target it plays `IdleSearchingChest` for
   2.5 s; by a living one it waits 1 s. Every step is traced to Papyrus.0.log
   (`[CHIM] InspectTarget <id>: ...`), and the natives log `dialogue_action_observed` and
   `dialogue_action_follow_up` to chim.log.
3. It calls `CHIM_Functions.sendActionObservation(npc, target, actionId)`. The plugin reads the
   target in C++ (`ActorInventory::read`): a living target shows what it has equipped, a dead one
   every item and its gold. The text is at most 4000 bytes.
4. It calls `CHIM_Functions.requestActionDialogue(npc, actionId)`. The plugin ends the action and
   sends a `dialogue/observe` request like a Soulgaze scene, with `input_mode: "action_result"`,
   the text as `dialogue.observation` and `"action_message_id": <the dialogue.action message ID>`.
   The server checks that this ID names its own recent inspect action for the same NPC and session,
   and the NPC makes one short comment.

The two natives are generic: another action that finishes in the game can call the same pair
from its own Papyrus helper with its own observation, once `DialogueActions` records it.

Verified in game so far: the action reaches the DLL and Papyrus starts. The walk, the idle name
and the follow-up still need an in-game check.

See [Director Mode](director-mode.md) for direct companion instructions.
