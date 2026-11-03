# S43 — current-load NPC activation

The native capture worker now obtains server approval before submitting a captured dialogue snapshot or registering action bindings. It uses the existing bounded queue and HTTP retries, and checks the echoed request, client, load, context and exact actor provenance. No model, new worker thread or game launch is involved.

Excluded or unconfirmed actors cannot proceed. Capability registration leaves excluded actors out; server admission and action claims recheck approval independently. Existing game-thread capture, action execution and playback checks remain in place.

See the paired ChimServer `docs/s43-npc-activation.md` for the API, schema migration, grants, full checklist and limitations. Both repositories use branch `codex/npc-activation`. The paired changes are built, not deployed. An old client cannot submit approved snapshots to the new server.

- [x] Native approval integration and strict response checks.
- [x] Release DLL and command-line probe build.
- [x] 96 native action/activation checks and 86 progressive playback checks.
- [x] 17 compiled native-to-PHP checks, including excluded dialogue with no new audio.
- [x] Codex review against the coding standards; original 98-file source baseline preserved.
- [ ] Paired deployment and human Skyrim verification.

Evidence: `D:/build/chim4-activation/`. Capture, model/TTS and audio observations in these tests are simulated. No in-game or heard-voice result is claimed. Preferences are current-load only; no proximity scanner, activation UI, save restoration or dynamic FF actor support was added.
