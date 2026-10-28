# Native global inline narration edit

The native Settings page can explicitly save one global key: `conversation.inline_narration`. It changes future reply policy at the existing `acceptTurnSnapshot` boundary. Queued, generating and playing replies retain their frozen settings. A request waiting in `capture_pending` can use a setting saved before its context snapshot is accepted.

`POST /api/v1/game/settings/read` keeps schema `chim.prisma_settings/1` and adds `narration_edit: null | {global_revision, mode}` from the same database snapshot. This capability describes the canonical global row even if optional character settings cannot resolve. Missing capability means read only, never a default mode. The edit revision must leave room for a greater JavaScript-safe acknowledgement; an exhausted revision offers no edit capability. All four stored registry modes can be read; `default_narrator_voice` remains unavailable and is preserved until an explicit supported replacement is saved.

`PATCH /api/v1/game/settings/inline-narration` accepts exactly:

```json
{
  "game_instance_id": "32 lowercase hex characters",
  "client_id": "32 lowercase hex characters",
  "context_revision": 1,
  "load_generation": 1,
  "expected_global_revision": 1,
  "mode": "text_only"
}
```

Mode is only `off`, `text_only` or `character_voice`. No target, profile, generic keys, reset, credential or web CSRF fields are accepted. The route uses the existing local native boundary: loopback peer and no Origin. This is local-process trust, not authentication against hostile local software. Existing request size limits apply; no new server rate limiter is introduced. Native permits one pending save per view and uses the bounded command queue.

MessageManager validates the closed body and context, then calls the existing Core single-key global CAS. The optional native fences are checked first inside the existing storage transaction: runtime context `FOR UPDATE`, then global row `FOR UPDATE` and revision comparison. Web callers omit the optional fences and retain their existing behavior. No nested transaction, actor resolution, schema or grant expansion is required. The global baseline and all other keys remain untouched.

Success is exactly `{schema:"chim.inline_narration_setting/1", context:{game_instance_id,client_id,context_revision,load_generation}, scope:"global", mode, global_revision}`. A committed save is acknowledged without a post-commit read. A later context publication cannot undo it. A context mismatch before the locked check or a global revision mismatch returns 409 without writing. Client acknowledgement parsing caps the response at 4096 bytes, requires every echoed fence and the requested mode, and requires a greater global revision.

Native holds the global revision, session, view, runtime fences and write generation. JavaScript supplies only `{action:"narration_save", session, settingsRequest, mode}`. Public snapshots carry a separate local save token, never the database revision, so an earlier acknowledgement cannot settle a second save. Save is explicit; Refresh discards the draft and reads again. Failure, 409 or unknown commit keeps the same-view draft and blocks another save until explicit Refresh. There is one PATCH and no automatic retry or replay. Back carries its originating Settings view token, so a delayed Back cannot clear a newer view. A transmitted request can commit after Back/Close; queued cancellation and native result fences suppress stale publication, not an already dispatched database operation.

The three supported saved choices remain separate from current native speech availability. Selecting one does not make progressive narration or default narrator playback available and makes no provider calls.

Validation evidence is outside source at `D:/build/chim4-campaign/s76`. This implementation is offline only. Native game input, Skyrim presentation, audible playback, laptop deployment and provider behavior require separate qualification.
