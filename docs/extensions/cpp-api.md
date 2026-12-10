# C++ API: `CHIM_API.h` over SKSE messaging

Status: frozen as `ChimApiV1`. First shipped with game API level 1 (build phase 3).

For SKSE plugins that add to CHIM. It replaces private HTTP clients: an add-on calls the host DLL,
and the host talks to its server or worker.

- Header: [CHIM_API.h](CHIM_API.h). Both products ship the identical file in `include/CHIM_API.h`.
- It is a struct of function pointers, the same pattern CHIM_4 uses for other DLL interfaces.
- It needs CommonLibSSE only for the `RE::Actor` forward declaration.

## Handshake

1. At `SKSE::MessagingInterface::kPostLoad`, the add-on registers a listener for **both** senders:

   ```cpp
   auto* messaging = SKSE::GetMessagingInterface();
   messaging->RegisterListener(ChimApi::SENDER_CHIM, onChimMessage);   // "CHIM"
   messaging->RegisterListener(ChimApi::SENDER_TURBO, onChimMessage);  // "CHIMTurbo"
   ```

2. At `kPostPostLoad`, the loaded host dispatches one message to all listeners:

   | Field | Value |
   |---|---|
   | `type` | `ChimApi::MESSAGE_INTERFACE` (`0x43484941`, "CHIA") |
   | `data` | `const ChimApi::ChimApiV1*` |
   | `dataLen` | `sizeof(ChimApi::ChimApiV1)` as built by the host |

3. The add-on keeps the pointer. It stays valid until the process exits.

```cpp
// Keeps the CHIM interface the host sends once at kPostPostLoad.
static const ChimApi::ChimApiV1* g_chim = nullptr;

void onChimMessage(SKSE::MessagingInterface::Message* argMessage) {
    // Accept only the interface message with a struct at least as large as the V1 fields.
    if (argMessage->type == ChimApi::MESSAGE_INTERFACE && argMessage->data &&
        argMessage->dataLen >= sizeof(ChimApi::ChimApiV1)) {
        g_chim = static_cast<const ChimApi::ChimApiV1*>(argMessage->data);
    }
}
```

Only one host loads at a time, so at most one message arrives. No message means no CHIM host.

## Function table

| Field | Signature | Same rules as |
|---|---|---|
| `size` | `std::uint32_t` | `sizeof` the struct the host built |
| `level` | `std::uint32_t` | `CHIM_API.GetApiLevel()` (at least 1) |
| `host` | `const char*` | `CHIM_API.GetHost()`: `"chevo"` or `"turbo"` |
| `sendContextEvent` | `bool (const char* eventType, RE::Actor* const* actors, const char* const* roles, std::uint32_t count, const char* payloadJson)` | `CHIM_API.SendContextEvent`. `actors` and `roles` hold `count` entries, at most 16. |
| `requestComment` | `bool (RE::Actor* speaker, const char* commentId, const char* detailsJson)` | `CHIM_API.RequestComment`. `detailsJson` may be `nullptr`. |
| `setActorState` | `bool (RE::Actor* actor, const char* key, const char* valueJson, std::uint32_t ttlSeconds)` | `CHIM_API.SetActorState`. `key` is `<id>.<key>`. `valueJson` `nullptr` or `""` clears the key. |
| `extensionStatus` | `int (const char* id)` | `CHIM_API.GetExtensionStatus` codes 0–6 |
| `addPushListener` | `std::uint64_t (const char* extensionId, PushCallback callback, void* context)` | Receives `CHIM_Ext_<snake>_<name>` pushes for `extensionId`. Returns a handle, or 0 when refused (bad id, null callback, more than 64 listeners). |
| `removePushListener` | `void (std::uint64_t handle)` | Unknown handles are ignored. |

`PushCallback` is `void (*)(const char* name, const char* json, void* context)`:

- `name`: the push name without the prefix, for example `scene_note`.
- `json`: the same JSON object text Papyrus gets in `strArg`.
- The strings are valid only during the call. Copy them to keep them.

## Thread rules

- Every function may be called from any thread. The host copies the arguments and queues the work
  on its own bounded queues. A full queue returns `false`.
- Calls made before a game is loaded return `false` (or status 0).
- `RE::Actor*` arguments are read on the game thread later. An actor that is gone by then is
  skipped, as in Papyrus.
- Push callbacks run on the game thread (`SKSE::GetTaskInterface()->AddTask`). Keep them short.
- A callback must not call `removePushListener` for its own handle during the call. Remove it later.

## Versioning

- `ChimApiV1` only gains fields at the end. Check `size` before reading a field added after V1:
  `offsetof(ChimApi::ChimApiV1, field) + sizeof(field) <= g_chim->size`.
- A breaking change means `ChimApiV2`, a new message type, and both versions sent for at least two
  product release cycles.
