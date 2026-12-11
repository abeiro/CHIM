# Object NPCs

Aim at one item, such as a skull on a table, and open CHIM chat. Under **Make this an NPC**, type a name and a short bio, then press **Make this an NPC**. The item becomes a real NPC: the server registers it like any NPC, it hears the player and the events around it, other NPCs know it is there, and it builds memories across saves.

An object NPC is not a talking object. A talking object (`narrators.md`) is a private narrator definition bound to an item; its text never reaches NPC prompts. An object NPC is public, like any NPC. The two refuse each other: an object that is one can never become the other.

## Talking to it

- **Typed chat:** while the object is under the crosshair, held, or was the object the chat opened on, a typed line goes to it before any actor. The chat header names it.
- **Push-to-talk:** a press while the object is under the crosshair or held chooses it. Looking away afterwards does not matter; the line is sent while the same object is still within hearing or held.
- **Voice:** the reply plays from the object's position. While the player holds it, it plays from the player. The subtitle reads `Name: text`, and Recent Context shows the line under its name.
- The object has no face: no lip sync, expression, head tracking or vanilla voice mute.
- It is offered no action, and its line never opens a Rechat exchange.

## Voice

There is no voice picker. When the server first registers the object it chooses one random game voice that the NPC's TTS connector speaks (its voice map or local samples) and stores it as the NPC's `voiceid`, so the object always sounds the same. It is never voiced by race or gender.

## Name and identity

The name is locked: the plugin always sends the stored name, never the item's display name. The binding is the talking-object binding (`NarratorObject`): `{ref_plugin, ref_id, base_plugin, base_id}`, one exact reference by plugin and local ID, or a persistent runtime (`FF`) reference by its full ID. Actors, stacks, non-persistent `FF` references and objects already bound are refused. A held object counts only as the one count-1 inventory entry that names it. Two identical copies stay two objects; only the bound one answers.

On the server the object is an ordinary `core_npc`, linked through `core_npc_actor` by its plugin and refid (or `FF` rid). This deliberately uses the actor link for a non-actor reference: about 40 server files resolve NPCs through `ActorReferenceResolver`, and a separate object type would have to be taught to all of them. The server ReferenceResolver plan records the exception.

## Wire

`npc.add` (`server/managers/NpcRegistration/README.md` section 6) adds two fields to `npc`:

| Field | Value |
|---|---|
| `kind` | `"object"` |
| `bio` | The player's short bio, up to 2000 bytes, line breaks allowed. Sent on every registration; the server writes it on creation and later only fills an empty biography. |

`rid` is the object reference, `base_rid` its base, `plugin` the reference's plugin (none for `FF`), `name` the chosen name and `activation` `"manual"`. Race, gender, class, voice and factions are not sent.

A line to the object is an ordinary `dialogue.request` with `routing.listener_rid` set to the object's rid. It carries `location`, `actors` and the player's text only: no listener inventory, condition snapshot, gear, factions, Rechat fields or action offers. Object NPCs within `[Context] ListenDistance`, or held, are added to `actors.present` (`is_creature` false) and to the witnesses of context events.

## Saves

The co-save record `ONPC` (version 1) holds a JSON list of `{binding, name, bio, character_id}`, at most 32 entries. A save made before an object became an NPC has no entry for it, so loading it leaves the item an ordinary item. When a load is ready, every entry whose exact reference resolves is registered again with `npc.add`; one that does not resolve yet is kept, never deleted, and registers the first time it is loaded near the player or held. An entry the server refuses before ever accepting it is dropped from the save; one it accepted before is kept through a failed request.

## Cancelling

A reply addressed to an object is watched until its first line ends or 120 seconds pass. The object unloading or leaving its cell, or any container change of its base (picking it up, dropping it, storing it), stops its playback and asks the server to drop pending replies. Cancel reply, a new player turn and loading a game cancel it as they do any reply.

## Limits (v1)

- No actions, lip sync, expressions or head tracking for the object.
- No Rechat or group conversation with the object; an NPC's Rechat never picks it.
- It is not offered as a server speech-target candidate for an untargeted spoken line; aim at it or hold it.
- Existing talking objects are not converted, binding by base type or stack is not supported, and an item given to an NPC is not followed.
- The name cannot be changed.
