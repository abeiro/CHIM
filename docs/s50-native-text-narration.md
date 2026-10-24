# S50 native text-only narration

[S51 source and relay qualification](s51-native-narration-source-qualification.md)
adds composed real-relay offline evidence; game/heard acceptance remains open.

Staged source only. Single-mode ChatWorker submissions advertise
presentation_format=narration_text_v1. Ordinary progressive submissions retain
speech_mode=segments_v1 and omit narration capability. The paired server freezes
effective format from accepted settings; old omitted-capability clients remain
plain. Explicit progressive+narration, actual action-offer+narration and
unqualified structured endpoints fail clearly without automatic retry or fallback.

RequestHandler checks the bounded tagged segments and exact dialogue projection,
then uses the existing fenced presentation task and duplicate ledger. ChatPanel
retains tags in the same NPC line. Dialogue alone enters the existing optional
combined WAV; speech_id receipts and no-audio presentation receipts retain their
meaning. Displaying narration grants no spoken/heard/witness fact. Current-load
history explicitly opts into tagged display through the existing endpoint; old
history response shapes remain unchanged. Recent conversation counts tag bytes
against its existing bound and clears on the existing load fence.

Offline evidence: x64 Release plugin/shared-library build; compiled real native
workers against disposable PHP/PostgreSQL passed 9/9 each for text, voiced,
interrupted, cancellation, load and reconnect cases. Existing progressive probe
passed 86/86. Actual compiled history reader and duplicate delivery were covered.
Game capture, presentation and playback observations were simulated; notification
hints were forwarded by the fixture because its relay was deliberately absent.
Embedded asset browser previews replayed compiled native snapshots; ordered tags
appeared in chat, Recent Conversation and history, with no console warnings or
errors. This does not qualify PrismaUI/Skyrim display or human-heard audio.

CHIM_INPUT_DIAGNOSTICS remains default OFF and was OFF in the qualified build.
No laptop interaction, DLL replacement, installed deployment, real model/TTS call,
commit, push, PR or release occurred. Character/default narrator voice modes and
timed asides remain outside this slice. Evidence and paired server contract are
under D:/build/chim4-campaign/s50 and the ChimServer S50 document respectively.

Coding standards check: shared display parsing is a reused bounded unit; new
functions have purpose comments; no engine pointers cross workers; existing
game-thread tasks, locks, ownership and error handling are preserved. PHP/server
checks are recorded separately. Scratch probes and generated artifacts are outside
source; historical unrelated review findings remain in the baseline review.
