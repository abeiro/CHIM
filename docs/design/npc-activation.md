# Saved NPC activation choice per playthrough

The player can save, for one placed NPC and one playthrough, whether CHIM treats it as
**Automatic** (the `[Npcs]` settings), **Always enabled** or **Excluded**. The server keeps only
Always enabled and Excluded; Automatic removes the saved row.

Code: `src/features/npcs/NpcActivation` (saved choices of the session and the requests) and
`src/features/npcs/NpcActivationChoice` (the key and the box). The policy that uses them is in
`NpcRegistration` (`allowsDiscovery`, `allowsListener`, `readiness`).

## Requests

Both go to `POST /api/v1/npc/activation` through the ordered `ApiClient` queue, tied to the
`LoadEpoch` of the session they were made in. Every request carries the `playthrough_id` and
`session_id` of that session. Nothing is retried or replayed automatically.

| `type` | Extra request fields | 200 answer |
|---|---|---|
| `npc.activation.read` (list) | none | `type`, `playthrough_id`, `session_id`, `witness`, `prefs` `[{plugin, local_id, value}]`, `truncated` |
| `npc.activation.read` (one NPC) | `rid`, `plugin` | `type`, `playthrough_id`, `session_id`, `witness`, `rid`, `plugin`, `local_id`, `value` |
| `npc.activation.set` | `rid`, `plugin`, `witness`, `expected`, `value` | as for one NPC, plus `changed` (boolean) |

- `witness` is `{control_revision (JSON integer), playthrough_id}` as the server read it.
- Values are exactly `automatic`, `always` and `excluded`.
- `rid` is the 8-digit canonical hex the plugin sends. `local_id` is the FormID local to the
  plugin, read and rewritten by `ReferenceResolver`, so its digits compare exactly.

An answer is used only while its session is still the ready one and every echoed field matches
the request: `type`, `playthrough_id`, `session_id`, the witness's `playthrough_id`, and for one
NPC the `rid`, `plugin` and `local_id`.

## The session's list

`NpcRegistration::scanLoadedActors`, run by the ready handler after the plugin manifest, queues one
list read per session.

- The list is applied whole or not at all. A `truncated` answer, more than 512 entries, an invalid
  entry or any mismatch leaves the session without saved choices.
- A failed read, or a 404 from an older server, changes nothing. The `[Npcs]` policy, Numpad 3,
  dialogue and SaveState then work exactly as before, and the server's own gates still hold.
- When an applied list holds an Always enabled NPC, the loaded actors are scanned again on the game
  thread. This finds an Always enabled NPC that the `[Npcs]` policy would skip.

## What a saved choice changes

- **Excluded.** The NPC is never discovered or registered automatically. `readiness()` reports
  `excluded`, even after a registration result that arrives later. Direct, nearest-listener and
  group choice skip it.
- **Always enabled.** The NPC is discovered whatever its kind. It may answer the player only while
  `readiness()` is ready, meaning the server approved it on the live connection, whatever its kind.
- **A change on its way, or without a known outcome.** The NPC is not discovered, registered or
  chosen to answer until a read of that NPC settles it.
- **Automatic.** The `[Npcs]` policy decides. An NPC that is already managed stays managed; it is not
  deactivated.
- **No saved choice.** Behaviour is exactly as before.

Passive witnesses (ambient lines, actions, nearby lists), narrators and talking objects keep their
existing paths. Numpad 3 (`ActivateKey`) keeps its path without any override, and the server
answers it for an Excluded NPC. Numpad 4 (`ResetKey`) stays the package reset and never touches
saved choices.

## The choice key

`[Npcs] ChoiceKey` (default 76, Numpad 5) works on the actor under the crosshair, outside menus. If
the key is the same as another CHIM key, only the choice key is turned off.

1. The NPC must be a placed reference of a loaded plugin whose name is printable ASCII without outer
   spaces and at most 260 bytes, the names the server keys the same way. For an actor created during
   play (FF), or one without such a plugin file name, the plugin explains that no lasting choice
   can be saved, and no box opens.
2. The box is the game's own message box, as for confirmed trading. It is only used on Skyrim SE
   1.6.1170, the build where its answers were qualified.
3. One choice is open at a time. The key reads that NPC's choice first; this read also gives the
   witness for the write.
4. The box shows the NPC's name, a **Saved choice** line taken from the read, and a separate
   **This game** line taken from `readiness()`. Its buttons are Automatic, Always enabled,
   Excluded and Cancel. Any other answer counts as Cancel.
5. The read answer, the box answer and the write answer are each queued to the game thread with
   the choice's token. Each is used only while that token is still open, the load session is the
   same, and the actor handle still resolves to the same placed reference, alive, enabled and
   loaded. The box is not shown if the game is paused or another box is open when the read answers.

From the moment a write is queued until it is answered, the NPC is not ready and cannot be chosen
to answer. The answer settles it:

| Answer | Result |
|---|---|
| Saved (200 with matching echo) | The value is used at once. After a change to Always enabled, or from Excluded, the live actor is registered if it is not known yet, and gets a new `npc.add` if its last attempt was never sent, was answered managed but inactive in this session, or was refused with reason `excluded` (at most once per session). An attempt still on its way, a `failed` result (the server may have written part of it) and any other refusal are not repeated; Numpad 3 still sends a manual request. |
| 409 `stale_load`, `stale_session` or `inactive_playthrough`; other 4xx; withdrawn | Nothing was written, and the NPC is as before. |
| Saved, but the actor left before the answer | When it loads again in the same session, an earlier refusal with reason `excluded` is followed by one new `npc.add`, if the choice read or saved in this session allows it. A SENT, failed or otherwise refused attempt is not repeated. |
| 409 `stale_preference`, any other 409, no answer, 5xx, or an unreadable 200 | The NPC stays unavailable until the choice key reads it again or a new session starts. The write is not repeated. When that read settles it as anything but Excluded, the live actor goes through the normal load path again, so an Always enabled write that was saved without its answer arriving still lets it be discovered; a SENT or failed attempt is still not repeated. |

## Not verified

These have not been tested in the game:

- how the four-button box reports answers, and how its focus, controller and Escape input behave;
- the server side of the route;
- the rescan after a list read.
