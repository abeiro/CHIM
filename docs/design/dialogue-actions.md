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
   `CHIM_Helpers.InspectTarget(npc, target, actionId, helperToken)`. `helperToken` is a random id
   for that call. The helper echoes it only if it stops before looking.
2. `InspectTarget` (Papyrus) looks at the target. Within 384 units (about 5 m) it does not walk;
   farther, it walks there with `KeepOffsetFromActor`, checking the distance every 0.5 s for at
   most 15 s (`PathToReference` could block forever on an NPC held by a follow package or a
   conversation), and gives up when it is still beyond 512. Giving up, or finding the NPC dead or
   in combat, calls `CHIM_Functions.notifyInspectFailed` with that call's token. By a dead target it plays `IdleSearchingChest` for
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
`notifyInspectFailed` is not generic. Only `InspectTarget` calls it, and only with the token
chim.dll passed into that call (`actors_unavailable`, `out_of_reach` or `interrupted`). A call
that does not match the pending inspect, or that arrives after an observation was stored, is ignored.

Inspect does not release a Background Life drive and does not take the NPC's package. The helper
walks with `KeepOffsetFromActor` while that drive package can still be running, then calls
`EvaluatePackage`. The drive can pull the NPC back. That ends as `out_of_reach` when the helper's
distance is still above 512. The receipt does not say the NPC arrived, and it does not say the
drive was released. Companion orders still release the drive before they bind, as before.

Verified in game so far: the action reaches the DLL and Papyrus starts. The walk, the idle name
and the follow-up still need an in-game check. Action receipts have not been tested in game.

## Action receipts

A direct typed or spoken line (`input_mode` `standard` or `voice`) carries `"action_receipts": 1`
next to `"dialogue_actions": 1`. No other request carries it. An older server that does not know
the field is unchanged: it never sends `action_receipt`, so nothing is reported.

A `dialogue.action` payload is reported only when its own top-level `action_receipt` is the JSON
integer `1`. `true`, `"1"` and any other number are ignored. The plugin posts once to
`POST /api/v1/dialogue/action-receipt`:

```json
{"action_message_id": 100, "origin_request_id": "…", "chain_id": "…", "session_id": "…",
 "playthrough_id": "…", "owner_rid": "0001A694", "character_id": 42, "action": "inspect",
 "outcome": "applied", "reason": "observation_captured"}
```

`reason` is omitted when there is nothing to add. It is one of the codes below, never a sentence.
The post is not retried. If the HTTP queue is full, or the answer is not a 2xx, the plugin logs
that and stops. `action_receipt_sent` means the post was queued. `action_receipt_answered` means
the HTTP answer was 2xx. Neither line means the NPC arrived, started walking, or spoke.

`outcome` is only `applied`, `refused`, `cancelled`, `expired` or `failed`. The plugin never
posts `unknown`. A load, a new game, or a dropped server link throws away a report that has not
yet been written and does not send it later. The server is left to settle that message as
unknown. A report already written to the socket is not recalled. A report still waiting in the
HTTP queue is withdrawn.

The message's `action` decides which result is reported. Inspect and a companion order in the
same message both still run; only `action` is reported. A sale, `director_no_action`, or an
action this plugin does not settle is not reported, even with the flag. The server settles those
itself. Reply-line orders (the order on the spoken line, not on `dialogue.action`) are not
reported. Those lines still queue an order only after the line is accepted for playback. A
`dialogue.action` order is still queued when the message is taken, as it was before receipts.

### applied

Reported only for something the plugin actually observed:

| Reason | What was observed | What it does not mean |
| --- | --- | --- |
| `observation_captured` | `sendActionObservation` read the target and stored the text | The NPC arrived, the walk finished, or the follow-up comment was sent or spoken. The comment is still the existing `dialogue/observe` request, and that request can still fail after this report. |
| `order_bound` | The order slot bound the NPC and set the mode (Follow, Wait, or Sit, including a Sit order that kept a seat, placed a ground seat, or fell back to Wait) | The actor's current package has switched, or the NPC has started walking or reached a seat. The same limit as `companion_order_applied` in the log. |
| `already_following`, `already_sitting` | The slot was already in that mode, so nothing was changed | A new package was installed. |
| `own_follower_package` | An active follower's own follow package was resumed, after any CHIM order on that NPC was released | CHIM installed a package, or the NPC is walking. |
| `recruit_follower` | `SetFollower` returned success, and any CHIM order on that NPC was released | The NPC is walking. |
| `released` | An explicit Release finished with `OrderQuest::release()` returning DONE, either on that update or when the cleanup it left pending later finished cleanly | The NPC's ordinary AI has resumed, or a later reset, combat, scene, or disconnect released it. Those later ends are not a second report. |

A release that is still pending is not `applied` yet. A Sit order's later seat retry or stand-up is not another report.

### refused

The action did not change the game. Codes: `actors_unavailable` (the inspect actors were not usable before the helper started, or a follow-up named another NPC), `binding_mismatch` (the order did not match the open offer, or an inspect message had no inspect object), `sit_unsupported`, `no_matching_offer`, `no_order` (Release while that NPC held no order), `cleanup_pending`, `actor_unavailable`, `actor_not_eligible`, `no_free_order_slot`, `in_other_order_slot`.

### cancelled

The action was dropped before it was applied. Codes: `cancelled`, `stale` (the cancellation fence moved), `new_line`, `player_cancel`, `push_to_talk`, `player_reset`, `replaced` (a newer inspect for the same NPC took the pending one). A disconnect or a load uses the drop above instead of `cancelled`.

### expired

`lifetime`: the inspect was still pending when its 90 seconds ran out. `transition_timeout`: a change of order was still waiting for the old release after 5 seconds, so the new order was not bound.

### failed

The action was attempted and did not reach the observed state above. Codes: `helper_unavailable` (the inspect helper could not be queued), `actors_unavailable` (the helper itself saw the NPC dead, missing, or in combat before the walk), `out_of_reach` (after the helper's bounded walk the distance was still above 512; this is that distance check, not a pathing result), `interrupted` (the NPC died or entered combat during the helper), `not_observed` (the helper ended the inspect without a stored observation), `apply_failed`, `recruit_failed`, `release_refused`.

`out_of_reach` is the usual result when a Background Life package keeps the NPC from finishing the helper's walk. The drive is not released to make the walk succeed.

See [Director Mode](director-mode.md) for direct companion instructions.
