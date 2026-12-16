# Automatic NPC diaries after waiting

A completed and uninterrupted wait can request a diary from each eligible party NPC. The game ([CHIM_4 #99](https://github.com/RANGROO/CHIM_4/pull/99)) sends the wait to `POST /api/v1/context/event` as a `time.skip` with `cause: "wait"`, `interrupted: false`, the elapsed game `hours`, the party's runtime IDs, its own UUID for the wait (`request_id`) and the load's `session_id`.

## Ingress

`WaitIngress` handles a `time.skip` sleep or wait that carries `session_id`. The router keeps that body from every request filter, because it carries the load's session, and refuses a plugin's replacement body that is one. `context/event.php` checks it before the `game.event.received` filter, the same way it checks quest objectives (`QuestObjectiveIngress`). Only a direct loopback request or a user authenticated by the web server can queue a diary job. The session ID identifies the active load. Inside one short transaction holding the active playthrough row:

- the session must be the current load (`409 stale_session` otherwise, nothing stored);
- a `request_id` already stored returns that event's receipt again when it is the same delivery, and is refused as `409 request_id_conflict` otherwise;
- the wait is stored as an ordinary event with `context_metadata.session_id`;
- only when `interrupted` is `false` and `hours` is positive, one row is queued in `core_wait_diary_job`.

A sleep queued by this path can write only the [Player diary](PLAYER.md). A skip without `session_id` from an older client takes the ordinary path and queues no job. Plugin filters cannot create a load-identified skip. The request never calls a provider.

## Writing

The `wait-diary` worker (`workers/WaitDiary`, run by the supervisor) takes open jobs of the active playthrough, oldest first. Each job is one unit locked with `WorkerUnit::tryLock()`. `WaitDiaries::runJob()` checks again that the wait is a finished, natively identified wait of the current load. The authors are the party members the game named by runtime ID and the server resolved to a `core_npc` row, at most four. An unresolved actor, a bystander, the player or the narrator never writes. Each author makes at most one call per wait and only while its standing consent holds. A job is closed with each author's outcome and never with entry text. A run that throws leaves the job open, and it is retried after 1, 2, 4… minutes. No transaction or row lock is held during a provider call. The consent and the load are checked before the call, every 0.25 s during it and when it is published. Revoking or loading during the call cancels it and keeps nothing.

Settings (ConfigManager), as the old server's `DIARY_COOLDOWN` and `DIARY_PROMPT`:

- `diary.cooldown_seconds` (default 120, 10 to 1200): real seconds between two attempts of one author. The attempt starts the cooldown even when it fails.
- `diary.history_events` (default 30, 5 to 60): how many of the author's newest history events since its last diary page it reads.
- `diary.prompt` (global or profile): the system text, with `#HERIKA_NAME#` and `#PLAYER_NAME#` filled in; a blank one is the default.

Each author reads its own dialogue history, as the dialogue prompt would show it at the end of the skip (`ContextManager::recentHistory()`, lasting events only, idle actions left out): its own lines, what the player and other NPCs said where it was speaker, listener or present, and what happened around it. Only events after the author's last written diary page (any kind: requested, after a wait or sleep, Background Life) count, at most `diary.history_events` of them (default 30, NPC, profile, NPC Defaults or Global) and 9000 characters. A history of only places and time skips writes nothing (`no_sources`). Each line carries its game time, and speech is written `Speaker (to Listener): text`. The provider gets the configured instruction as the system text, then the author's current prompt profile (the requested diary's `profileContext()`, Recent developments included), then its previous page (at most 1500 characters), then the history, ending with the current game date and time.

The requested (manual) diary keeps its fixed instructions and limits and its own per-request preview and consent.

## Consent

Standing consent starts disabled for each character and playthrough. Its routes are same-origin like the other diary routes (`X-Chim-Request: requested-diary`):

- `POST /api/v1/diary/wait-consent` `{playthrough_id, session_id, character_id}` returns the connector label and host, the `consent_fingerprint` and whether consent is `granted`.
- `POST /api/v1/diary/wait-consent/grant` `{…, consent_fingerprint, consent: true}`
- `POST /api/v1/diary/wait-consent/revoke` `{playthrough_id, character_id}`
- `POST /api/v1/diary/wait-entries` `{playthrough_id, session_id, character_id, limit?}` lists the written entries of the loaded game.

A grant names the author (ID and name) and the exact destination (connector, label, driver, URL, model, provider, API badge). Triggers in the migration delete the consent as soon as any of these changes on `core_llm_connector`, `core_npc` (name, profile) or `core_profiles` (Diary Connector). Changing a value back does not revive it; only a fresh grant does. Rewriting the same values keeps it. The grant must predate the queued wait.

## Auto Diary setting

`diary.auto.enabled` (ConfigManager, bool, Off by default) is a standing choice for every playthrough. It resolves for the author as other scoped settings do: the NPC's own value, then its profile, then NPC Defaults, then Global. The profile editor (Settings → Profiles → Memory → NPC diaries), Global Settings and Edit NPC → General → Auto Diary (all playthroughs) edit it.

Without a grant of the scope it needs, an author whose setting resolves to `true` writes as if granted, for every scope (party wait, nearby wait, nearby sleep). `WaitDiaries::settingConsent()` builds that consent from the author's current subject: its digest is the one a fresh grant would name, and its `consent_id` is derived from that digest, so the stored entry says which destination allowed it. Nothing is stored for it, and it never goes stale: the writer rechecks the setting (fresh read) and the destination before the call, during it and at publication, so turning it Off or changing the NPC's name, profile or Diary Connector stops a call in flight. An explicit grant is read first and still counts on its own, so an NPC set to Off writes only where it was allowed on its page. The consent preview reports `auto_diary: true` while the setting covers the NPC. The Diary Connector, cooldown, author limit and source rules are unchanged.

Loading a save from before a wait deletes the wait, its job and its entries, even when the source lines survive. Physical diaries, the Player diary and dialogue context projection have separate owners.

## Smart Wait

The CHIM 4 chat's Smart Wait mode lets the player describe what happens while they wait; the game then opens its Wait menu, and afterwards the selected private narrator tells only the player what happened. It is private: no NPC history, prompt or memory gets the scene.

When that wait finishes uninterrupted with an identity, the game adds a root `smart_wait` object `{"text"}` to the `time.skip`, but only for a server whose health reports `server.capabilities.smart_wait` as `true`. The text is one line of at most 500 bytes (`SmartWaitScene`). On a sleep, an interrupted or zero-length wait, or any other shape, `WaitIngress` drops the field and logs that it did, and records the skip itself as usual: refusing it would lose the skip and its `diary_nearby`. A kept text is part of the delivery digest (a keyed value, so a skip without it still hashes as before). Unlike `diary_nearby`, it is kept in `context_metadata.smart_wait_text` for every caller, never in the payload, so the skip's history line stays the plain time skip; the narrator request that tells of it has its own access rules.

Once the skip is recorded, the game sends `narrator/checkpoint` `generate` with `smart_wait` `{"request_id"}` (the skip's request ID) as its operation ID, for the selected ordinary narrator (`NarratorCheckpoints`). It carries nothing else. `SmartWaitScene::admit()` reads the stored skip of this playthrough: it must be a finished wait recorded in this exact load and must keep a description. The narrator's prompt (`NarratorReply`) gets its own context plus `wait` `{duration, player_description, people_nearby}`; `people_nearby` is the wait's party and the NPCs the server resolved from `diary_nearby`, leaving out only the narrator's own legacy NPC record (a narrator's configurable name is not an identity). Knowledge articles and other narrators' histories are left out. The line enters only that narrator's history, and the operation ID means one wait is told at most once.
