# Native chat progressive narration capability

The existing progressive startup opt-in now sends the existing narration capability with `segments_v1`. No saved setting or installed runtime is changed by this source work.

## Negotiation and recovery

Placed-NPC chat requests advertise `narration_voice_v1`; the server's frozen policy selects the effective plain/text/voice behavior. Progressive acknowledgements must echo that exact requested capability. Missing metadata cannot silently downgrade a new request to untagged speech. Direct narrator and single-response serialization stay separate.

An older server's explicit `NARRATION_PROGRESSIVE_UNSUPPORTED` response settles without acceptance or an automatic single-WAV retry. The panel explains that the server must be updated. The existing page keeps an unaccepted typed draft and permits a later manual edit/send; voice-transcript recovery is not claimed.

## Confirmed failed speech

Previously, a locally failed final ticket could post a valid `not_spoken` receipt and then have RequestHandler cancel the server turn before ChatWorker polled it. The resulting chat outcome was `ended/cancelled`, obscuring `playback_failed`.

After the complete list, roles, target and fences are validated, RequestHandler may omit only that additional server cancellation. It requires a ready/final list, the current failed local ticket at the exact expected index/UUID, matching job fences, valid earlier spoken receipts and an observed valid `not_spoken` receipt with the same reason. Local cancellation, voice stopping and the failed ending callback still run with `spoken=false`. ChatWorker's normal cancellation/stale precedence is not changed.

A correlated final ticket whose receipt is still in flight waits only within the existing receipt/turn deadline and never replays. That existing maximum is 180 seconds; no new timer or shorter guarantee is introduced. Incomplete generation, deadline/context/load/replacement/user cancellation and malformed/foreign/conflicting observations retain conservative cancellation. The permanent-missing test shortens the HTTP expiry observation to 1.5 seconds; it does not establish a real 180-second elapsed test.

## Evidence boundary

Controller-local normal admission/capture/worker/registered notification/receipt checks exercise policy modes, retries, old-server refusal, action proposals and final delivery gates. Focused checks cover receipt-before-poll and receipt lag, an unchanged spoken prefix before a second-index failure, incomplete generation, explicit cancellation, load, replacement, missing/conflicting observations and same-owner fresh recovery. The final corrected core also completes a fully delivered valid proposal. Earlier policy/action cases retain their original source variant; unchanged suites are reused rather than counted again.

The full x64 DLL/CLI build is separate from portable execution and from in-game acceptance. Actual extracted panel methods and unchanged shipped assets verify the typed refusal state and draft at desktop and narrow viewports. The existing 390x700 Open Mic clipping limit remains recorded. No new CSS/assets, SDK changes, framework, provider, schema, product test file or automatic retry was introduced. World/model/silent TTS/display/playback remain explicit synthetic adapters; no provider HTTP/TLS, native pixels/input, device stop, heard voice or game action execution is claimed.
