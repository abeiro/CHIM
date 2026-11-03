# S53 existing client composition with combined narration/actions

No client runtime code changed in this batch. The existing single-mode tagged
reply reader and existing action registration/claim/result worker compose with
the server's strict combined response. The server strips its internal action
marker before the native reply; display segments and dialogue projection retain
their existing shapes. Narration never becomes an action command.

Scratch controller fixture: D:/build/chim4-campaign/s53/native-probe.cpp and
native-results.json. Compiled against the qualified chim_transport.lib; actual
NotifyServer/PHP/PostgreSQL, no manually forwarded notification. Ten cases,
113/113 assertions: text, voice, interrupted, none, rejected, malformed, cancel,
load, reconnect, unknown execution. Exact command actor/target/params/load checked;
duplicate real-relay action hints never run the simulated adapter twice. Known
result publication and unknown in-flight outcome are distinct. Fixture owner
publishes changed load/reconnect context and cancels the chat using existing APIs.

Server details, six PHP implementation files, marker/source limits and full
validation are in the paired ChimServer docs/s53-narration-actions.md. No new
migration, protocol shape, catalog, provider fallback or client build was needed.
The x64 DLL remains SHA256
6EC04C69D0E3B8AE005B8441746B4DAB1F81855F3F3C630B198D51E2BFBCA14E;
focus diagnostic stays OFF. Existing scratch cpp-httplib C4127 warning only.

Coding standards check: no new client implementation. Reviewed actual adapter
lifetime, one worker ownership, exact claim bindings, ledger duplicate suppression
and unknown-result behavior. Generated fixture/build/logs remain outside source.
These are simulated presentation/voice/action observations, not native PrismaUI,
keyboard, heard voice or in-game movement proof. No laptop or runtime deployment.
Frozen S52 candidate is unchanged and does not contain this server overlay.

## Evidence correction discovered 2026-10-23

Current S53 `native-*.log` (including `native-runtime.log`), `native-results.json`
and `model-control.json` are invalid as original S53 receipts. A mispointed S57
runner wrote into S53; appended logs may mix runs and overwritten summaries cannot
authenticate the original run. See `s53/EVIDENCE-INTEGRITY.json` for the 23 affected
paths/current hashes. No restoration is claimed. Historical 113/113 narrative is
not a substitute for original raw receipts.

Final S57 `native-results.json` independently passes the same ten runtime case
classes on newer paired source and the new capability. It replaces functional
coverage, not original S53 client/server composition, timing or receipt provenance.
Original compiled old-capability per-case raw receipts remain unauthenticated.
Unaffected S53 parser35/35, server126/126, browser14/14, serialization21/21 and source
patches retain their own existing scopes. Frozen S52/S54 source/packages are intact.
No broad historical rerun was used to recreate the missing evidence.
