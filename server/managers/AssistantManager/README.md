# AssistantManager: the distro assistant

One assistant brain for two front ends: the bubble and chat panel at the bottom right of every chevo page, and an
in-game target in CHIM 4 (typed in Prisma or spoken with push-to-talk, answered with TTS). It answers questions about
the user's DwemerDistro install and CHIM 4 settings, and prepares changes the user approves on a card.

## Pieces

| File | Role |
|---|---|
| `AssistantService.php` | One turn: a bounded loop (6 rounds) where the model answers one JSON object: `{"tool"}` to read, `{"propose"}` to prepare one change, or `{"answer", "spoken"?}`. Tool data is passed as untrusted text inside `<<< >>>`. An answer that claims a change was made, or announces a proposal it did not make, is sent back once. |
| `AssistantRunner.php` | Accepts a line (switches, rate limits 20 web / 10 game turns per 10 min, one open turn per conversation) and runs it under one installation-wide advisory lock with the assistant connector. |
| `AssistantTools.php` | Read tools: `ddistro status/health/inventory/service/logs --json`, Core operation targets, chevo settings (ids, never keys), connectors (id, label, driver, model, host), server log tools, the page map. |
| `AssistantProposals.php` | The only path to a change. Kinds: `distro_operation` (restart/start/stop/update through Core's typed operations; stop and update need the target typed to confirm; stopping apache, PostgreSQL or chevo is refused) and `chevo_setting` (an allowlist of 12 settings). Cards expire after 90 s; approve needs the id, the plan hash and the confirmation; compare-and-swap; every step audited; undo is a new card. |
| `CoreOperations.php` | HTTP client for Core's `ddistro_api` web kind on `127.0.0.1:18423` with the token Core provisions at `/etc/dwemerdistro/assistant-clients/chevo.token` (root:www-data 0640). Without it, distro changes are unavailable and the widget says Read-only. |
| `DistroCli.php` | Runs only the any-user `ddistro` reads, without a shell, with a timeout and an output cap, and redacts the result. |
| `AssistantSettings.php` | `assistant.*` settings (enabled, in_game, name, connector_id, tts_connector_id, voice), not published to the generic settings pages. `cache/assistant-public.json` carries `{enabled, in_game, name}` for `/api/v1/health` without opening the database. |
| `AssistantAudio.php` | In-game speech, private like narrator audio (0700 directory, random tokens, 600 s, 4 MB). |

Storage: `core_assistant_conversation`, `_turn`, `_message`, `_proposal`, `_audit` (`AssistantStore` over `AssistantDAO`,
migration `Version20261206213700`). Conversations beyond 200 per surface are archived, never deleted. The audit log never
holds prompts, answers or secrets. Game conversations belong to a playthrough and never reach NPC prompts, memory,
diaries, events or narrator checkpoints.

## Routes

Web (`api/v1/assistant/web.php`, before the plugin host): `LocalAccess` on every method, `SameOriginRequest` with
`X-Chevo-Request: assistant` and a declared body of at most 16 KiB on every POST.
`GET status`, `POST settings`, `GET|POST conversations`, `GET conversations/{id}?after=N`,
`POST conversations/{id}/messages|archive`, `POST turns/{id}/cancel`, `GET proposals/{id}`,
`POST proposals/{id}/decide|undo`, `GET audit`. A turn and an approved change answer 202 and finish after the response.

Game (`api/v1/assistant/game.php`, plugin contract): `POST assistant/game {playthrough_id, session_id, operation_id,
text, source}` answers 202 and completes a message of type `assistant`; `POST assistant/audio {token}`;
`POST assistant/cancel`; `POST assistant/transcribe` shares the narrator transcription (private, not open mic).
`/api/v1/health` adds `server.capabilities.distro_assistant` and `server.assistant {enabled, in_game, name}`.

## Model and keys

The connector is `assistant.connector_id`, else the large background model, else the default background model. Its
key comes from the connector's badge (the shared key store); the browser never sees or names a key.

## Never reachable

Shell, SQL, file writes, API key values, deleting anything (voices, memories, NPCs, playthroughs), database reset,
restore or wipe, uninstall, repair or `--force`. The assistant explains where the user can do those themselves.
