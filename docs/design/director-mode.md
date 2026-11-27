# Director Mode

In chevo Global Settings, open Task connectors, choose a Director model, and
enable Director Mode. In CHIM chat, choose Direct to give the current eligible
companion an order. Send and Enter continue to submit normal dialogue.

Director supports Follow, Wait, Release and Sit when CHIM can offer a seat
order. It also sends `sleep_orders: 1` and `action_receipts: 1` together when
that same listener can be sent to bed and both capabilities are the same live
handshake generation. Those two flags are checked again on the queued request
and removed before it is written if that generation changed. Sleep then uses
the existing `dialogue.action` receipt and companion sleep execution. A
Director instruction that cannot offer sleep is unchanged. Multi-actor scenes
do not offer sleep. The instruction is sent only to the Director model and
does not appear as a spoken line. If the instruction does not match an offered
action, CHIM shows that no supported order was found.

The game submits one companion offer on the current load and chain. It
receives a regular companion action and applies the existing order checks
before starting it. Cancelling, replacing the offer or changing loads drops
a late result. A server without the Director route cannot receive it as dialogue.
