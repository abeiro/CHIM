# S56 native read-only global narration status

PrismaSettings now retains an optional checked global narration mode and separate
optional local progressive-voice state. SettingsWorker receives the immutable
local configuration from plugin initialization and copies it into results; it
never trusts a server value for local speech mode. Existing callers that omit
the new constructor argument retain unknown local availability rather than an
invented single-mode default. Missing server data similarly never becomes Off.

Existing menu Conversation rows show saved global meaning plus native availability:
all four modes accurate, planned voiced modes unavailable, text_only unavailable
with progressive voice, single mode unvoiced text with provider requirement.
Malformed present data refuses the view. No editable control, action callback,
write route, capability, narrator routing, voice execution or configuration change.

Actual disposable HTTP18/18; compiled reader/worker/snapshot43/43; frozen old
reader4/4; DB preservation6/6. Exact embedded assets with compiled snapshots were
browser-previewed for all modes, progressive, missing and malformed states; narrow
390x844 no overflow/edit controls. Synthetic bootstrap/navigation synchronization
was corrected outside source. JavaScript mode type guard refuses object coercion.
Evidence D:/build/chim4-campaign/s56 and paired server S56 document.

Release x64 build passed, diagnostic OFF/no marker. New DLL SHA256
61BC85F00BD9A2CE59DA677469ECF6271B38198F89C3E83DB81E90DF32C8155E.
Frozen S52/S54 older candidates were preserved and exclude S55/S56; no deployment,
real provider call, game/Prisma/input/heard proof or laptop interaction.

Coding standards check: reviewed explicit optional parsing, immutable local state,
worker ownership/copying, comments, existing game-thread result handoff and shared
DOM text renderer. Codex implementation/review after prior Claude usage fallback;
no retry. No new helper, repository test, native editor or runtime behavior change.
