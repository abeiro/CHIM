# S103 — refuse presentation to an unavailable Prisma chat view

An owned NPC or narrator reply now requires an existing, DOM-ready, valid and visible Prisma view before consuming its presentation claim or appending reply lines. Unavailable views close the owning session through existing cancellation; later readiness cannot replay that reply. This is a local availability guard, not proof that JavaScript ran, pixels appeared or audio was heard: the supplied SDK's InteropCall returns void. External availability can change after the check; the SDK supplies no atomic check-and-render acknowledgement.

## Reproduction and reachability

The external probe extracts actual current ChatPanel methods, the actual ChatState/type definitions and the supplied IVPrismaUI1 interface. It links real GameContext/portable code and uses an ABI-matched fake Prisma implementation plus fake engine, worker, audio and status sinks. Baseline evidence is retained under `D:/build/chim4-campaign/s103`.

At base05d261f, an active owned turn presented to an invalid or hidden fake SDK view returned presented=true and appended two transcript lines, although the injected view displayed nothing. These are supported external API states; no such invalidation was observed in a running game. The CHIM controller itself hides its view only after clearing session ownership. DOM-not-ready, zero view and null API also reproduced skipped-render success when forced, but current controller code does not produce these states after a successful open; they are explicitly fixture-only defensive cases, not demonstrated normal lifecycle transitions.

Page reload is narrower than view invalidation: current code receives DOM-ready, not a reload-start callback, and does not reset its DOM flag between loads. The existing reload-ready callback still disarms Open Mic. This change does not claim to detect an invisible reload interval that remains valid/visible according to the SDK.

## Change and ownership

- Check exact target alternative, session, active turn and context before consulting the SDK, then check them again before claiming. SDK queries run on the existing game-thread presentation path with no panel mutex held. A stale/foreign-target callback cannot close a newer session merely because its view is unavailable.
- Before the claim, refuse missing API/view/DOM readiness, IsValid=false or IsHidden=true. Cancel the exact fenced turn revision and close via the existing worker cancellation, voice stop, capture-generation invalidation, Open Mic disarm and focus-release path. The explicit revision cancellation covers presentation arriving before the acceptance callback records activeRevision. Worker settlement retains its existing bounded slot lifecycle; there is no request retry, new server reason/schema or reapplication when the view returns.
- Rendering skips an invalid view, while the optional status snapshot still follows its existing path. Closed-but-valid hidden views may still receive cleared snapshots. Focus release clears local ownership without invoking Unfocus/Hide on an invalid view.
- A valid visible view need not retain keyboard focus to show its reply; no new HasFocus requirement blocks output. Normal NPC/narrator text, NPC voice/continuations, cancellation and existing receipts retain their paths. No UI asset, narrator voice, input binding, polling, DOM acknowledgement protocol or provider behavior is added.

## Validation and limits

The final external actual-method probe covers32 scenario groups: pre/post-acceptance unavailable views for NPC/narrator, no claim/transcript on refusal, worker settlement and late acceptance, duplicate/foreign-target/cancel/load/disconnect/menu checks, visible-unfocused output, reload-ready behavior, voice continuation/settlement, hidden-view voice stop and actual PTT/AUTO close invalidation. Seventeen extracted methods use real context claims with counting wrappers; Prisma/engine/worker/audio remain injected. The probe checks that SDK validity queries do not hold the panel mutex. No real device, provider or engine was used.

Existing exact-source browser regressions passed53 PTT/Open Mic and34 narrator selector checks. Browser screenshots were inspected; these prove browser behavior only. Final Windows x64 Release DLL/CLI build and exact-source artifact checks are recorded in the external S103 receipt. No new product test files or broad backend/integration suite were added. No server, installed assets, game/laptop, microphone, schema, deployment, release or version changes.

Own-diff standards review covers supported SDK names, game-thread queries, lock boundaries, exact target/session ownership, revision cancellation, bounded cleanup and purposeful comments. Existing historical formatting gaps remain unchanged. Early external fixture compile/link corrections and the pre-acceptance cancellation assertion are retained with the evidence; they are not claimed as additional game failures. Native view lifecycle, focus restoration, actual UI visibility, player input and heard playback still need game acceptance. Legacy Text, Wait and other separate gates are unchanged.
