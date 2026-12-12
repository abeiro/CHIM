# TTS Drivers Plan

## 1. Purpose

The `drivers/tts` directory contains runtime integrations for configured
text-to-speech connectors. The `core_tts_connector` table identifies the
provider driver and stores its URL, API badge, voice field, and provider
metadata.

Application code must not instantiate PocketTTS, Inworld, or any other
concrete driver directly. All TTS access goes through `TTSWrapper`.

The legacy PocketTTS/audio.cpp and Inworld implementations are reference
material only. Their global state, procedural functions, implicit fallback
selection, and provider-specific database access must not be copied into the
new driver layer.

## 2. Goals

- Load a connector through `TtsConnectorDAO`, in the same way that
  `LLMWrapper` loads an LLM connector.
- Resolve API badges without exposing credentials to concrete drivers or logs.
- Provide one stable interface for synthesis, provider configuration,
  capabilities, non-verbal tags, voice listing, and voice cloning.
- Separate starting an audio request from collecting its result.
- Allow the caller to start synthesis, perform other work, and later block
  only while waiting for the audio file to become ready.
- Write the completed audio to the exact cache key requested by the caller.
- Keep provider-specific payloads and response handling inside each driver.
- Make transport and filesystem behavior replaceable in tests.
- Support local HTTP services as well as authenticated remote providers.

## 3. Proposed directory structure

All classes use the `Chim\Drivers\Tts` namespace and are loaded from
`drivers/tts/`.

```text
drivers/tts/
├── PLAN.md
├── TTSWrapper.php                 Single public entry point and registry
├── TTSDriverInterface.php         Provider contract
├── TTSRequest.php                 Normalized synthesis input
├── TTSResponse.php                Completed file and provider metadata
├── TTSJob.php                     Per-request state between open/process/close
├── TTSJobState.php                Open, Completed, Failed, Cancelled
├── TTSProcessResult.php           Progress, completion, and errors
├── TTSDriverSettings.php          Normalized connector settings and API key
├── Exception/
│   ├── TTSException.php
│   ├── TTSConfigurationException.php
│   ├── TTSRequestException.php
│   ├── TTSTimeoutException.php
│   └── TTSFileException.php
├── Drivers/
│   ├── PocketTtsDriver.php        PocketTTS HTTP API and audio.cpp mode
│   └── InworldDriver.php           Inworld synthesis and voice operations
├── Http/
│   ├── TTSHttpTransportInterface.php
│   ├── TTSHttpConnectionInterface.php
│   ├── TTSHttpRequest.php
│   ├── CurlTtsTransport.php
│   └── CurlTtsConnection.php
└── Storage/
    ├── AudioCacheInterface.php
    └── AudioCache.php
```

The exact filenames may be adjusted to match the implementation of the
existing LLM HTTP layer, but the responsibilities must remain separated.

## 4. Connector loading and normalization

`TTSWrapper::fromConnectorId(int)` loads an
`AbstractTtsConnector` through `TtsConnectorDAO`.
`TTSWrapper::fromConnector(AbstractTtsConnector)` accepts an already loaded
entity for callers that already have connector data.

The wrapper performs these steps before creating a driver:

1. Normalize the driver name by trimming whitespace and comparing
   case-insensitively.
2. Reject an unknown or empty driver with `TTSConfigurationException`.
3. Require a connector URL unless the selected driver explicitly supports a
   non-HTTP backend.
4. Resolve `api_badge_id` through the existing API badge DAO. Missing badges
   and blank keys are configuration errors for providers that require keys.
5. Decode connector metadata as an associative array and reject malformed
   metadata rather than silently using an empty configuration.
6. Normalize `voice_field`, URL, and provider settings into an immutable
   `TTSDriverSettings` object.
7. Pass only normalized settings to the concrete driver.

There is no fallback to another driver or connector. Provider fallback
behavior, such as selecting a compatible PocketTTS endpoint, must be explicit
inside that provider and must be bounded and logged.

## 5. Common driver contract

The provider interface will expose the requested operations:

```php
interface TTSDriverInterface
{
    public function open(TTSRequest $request): TTSJob;

    public function process(TTSJob $job): TTSProcessResult;

    public function close(TTSJob $job): void;

    public function synthesize(
        string $text,
        string $cacheKey,
        string $mood,
        array $emotion,
        string $voiceid,
        ?float $speed = null,
        ?float $pitch = null,
        ?string $language = null
    ): string|false;

    public function configure(array $params): void;

    /** @return array<string, mixed> */
    public function getCapabilities(): array;

    /** @return array<int, string> */
    public function getNonVerbalTags(): array;

    public function cloneVoice(string $voiceId, string $audio, ?string $text = null): bool;

    /** @return array<int, array<string, mixed>> */
    public function listVoices(): array;
}
```

The wrapper should expose the same operations and delegate to the selected
driver. Concrete drivers must not require callers to know provider endpoint
paths or payload formats.

`TTSRequest` should contain normalized text, cache key, mood, emotion
parameters, voice identity, optional speed and pitch, language, timeout
limits, and provider options. It must not contain raw database entities.

`synthesize()` is the blocking convenience method: it opens a job, processes
it to completion, closes it in all paths, and returns the completed audio path
or `false` for a handled provider failure. The non-blocking start API is `open()`. `process()` is deliberately blocking:
it waits for the opened job to finish, then returns its result. This keeps the
request start separate from result collection without requiring callers to
implement a polling loop.

## 6. Asynchronous request lifecycle

### `open`

`open(TTSRequest)` validates the request, creates a temporary output target,
builds the provider request, and starts the transfer without waiting for the
complete audio body. It returns a `TTSJob` containing only per-request state.

The job records:

- cache key and temporary output path;
- provider and HTTP response state;
- bytes received;
- creation and deadline timestamps;
- current `TTSJobState`;
- any typed failure.

The caller may perform unrelated work after `open()`.

### `process`

`process(TTSJob)` blocks until the opened request finishes, fails, or reaches
its configured deadline. It reads response bytes as they arrive, appends them
to the temporary file, and returns a `TTSProcessResult`. The caller does not
poll the job or implement a loop.

When the provider completes successfully:

1. Validate the HTTP status and content type where the provider defines one.
2. Validate that audio bytes were received.
3. Flush and close the temporary file.
4. Atomically rename it to the cache path represented by `cacheKey`.
5. Mark the job `Completed` and return the final path.

Partial or failed files must never be published under the final cache key.

### `close`

`close()` is safe to call more than once. An open job becomes `Cancelled`,
its HTTP connection is released, and its temporary file is removed. Completed
files remain available. Failed jobs retain their typed failure for diagnostics.

### Wrapper loop helper

`TTSWrapper::run(TTSRequest, ?callable $onComplete = null): string|false` is a
blocking convenience method. It opens the job, calls the blocking
`process()`, optionally calls the completion callback, and returns the
completed cache path. The callback may cancel only before processing starts;
there is no polling callback because `process()` owns the wait loop.

Typical player-TTS usage:

```php
$job = $tts->open($request);

// Prepare context, update the UI, or perform other work.

$result = $tts->process($job);

$audioPath = $job->getAudioPath();
$tts->close($job);
```

## 7. Cache key and filesystem rules

The cache key is a filename/key, not an arbitrary filesystem path. The cache
implementation must:

- reject empty keys, absolute paths, path separators, `..`, and NUL bytes;
- resolve output only below the configured audio cache directory;
- write to a unique temporary file in the same directory;
- atomically rename the temporary file to the effective cache key (below);
- avoid overwriting an existing file unless the request explicitly permits
  replacement;
- remove temporary files on timeout, cancellation, and all failures.

The wrapper should return the absolute generated path, while logs should use
the cache key and never disclose unrelated filesystem paths.

### Effective cache key

The caller's key is checked with the rules above but is no longer the file
name. `AbstractHttpTtsDriver::open()` first builds the provider request, then
publishes the audio under `<sha256>.wav` (68 characters), the SHA-256 of a
JSON identity holding:

- a version tag (`tts-cache-1`), so the rules can be changed later;
- the caller's key;
- the driver name and the connector ID;
- the endpoint: method, scheme, host, port, path, the names of query
  parameters, and the `Accept` and `Content-Type` headers plus any fixed,
  non-secret header a driver lists in `listCacheIdentityHeaderNames()` (only
  Cartesia's `Cartesia-Version`; `Authorization` is never taken). Query values are
  kept only for the audio selectors a driver lists in
  `listCacheIdentityQueryNames()` (only ElevenLabs' `output_format`). User
  name, password, other query values and
  every other header, including credentials, are left out;
- the request body as sent, with object keys sorted. Voice sample data is
  replaced by a digest of its bytes (`prepareBodyForCacheIdentity()`), never
  by its file name or base64 text;
- the digests of voice sample files the provider reads by path
  (`listSampleFiles()`): SHA-256 of the whole file. Files over 16 MiB are
  refused rather than partly hashed;
- the API badge ID (not the key), so audio made under another account is not
  reused;
- the optional connector metadata `cache_revision`, to bump when the backend
  model or a voice changes behind the same settings.

A request whose identity would contain the API key is refused. Logs show the
effective key as `cache_key` and the caller's key as `requested_cache_key`;
logged URLs lose user, password and query values. `TTSRequest::withCacheKey()`
makes the effective request; `TTSJob`, `TTSProcessResult::$cacheKey` and the
audio path carry the effective key. A sample file the provider reads by path
is hashed again before publishing: when it was replaced meanwhile, the job
fails and nothing is published, because the audio may come from either
version. Because the request is built before the cache lookup, a cache hit
still needs a request that can be built (Inworld needs a voice; PocketTTS
reads the sample to hash it).

## 8. PocketTTS/audio.cpp driver

`PocketTtsDriver` will support the connector configurations already seeded:

- `pockettts` at `/v1/audio/speech` for the audio.cpp API;
- `pockettts` at `/tts_to_audio` for the legacy-compatible API.

The driver determines the API format from connector metadata (`api_format`)
and the configured URL, not from global variables or hard-coded machine paths.

For audio.cpp requests, the initial payload is expected to contain:

- `model` from metadata, defaulting to `pocket-tts`;
- `input` text;
- `language`, defaulting to `en`;
- either `voice` or a validated `voice_ref`, according to the provider
  voice-resolution rules.

For the legacy endpoint, the driver uses the provider’s compatible
`text`, `speaker_wav`, and `language` fields.

The driver must keep voice-reference resolution separate from HTTP transport.
Inline base64 audio references must be size-limited, redacted in logs, and
never written into diagnostic output. Endpoint fallback, if retained, must
try only explicitly configured compatible endpoints and must report the
original and fallback failure.

The first implementation should support synthesis and capabilities. Voice
listing and cloning should return a typed unsupported-operation result until
the backend contract is verified, rather than silently emulating them.

## 9. Inworld driver

`InworldDriver` will isolate the provider-specific behavior demonstrated by
the legacy implementation:

- authenticated HTTP requests;
- model and workspace settings from connector metadata;
- provider voice identity resolution;
- documented emotion and delivery-style mapping;
- supported non-verbal tag reporting;
- voice cloning with audio and optional transcript;
- voice listing;
- streamed audio response written directly to the temporary cache file.

Emotion and mood input must be normalized in the driver using explicit
provider mappings. Unsupported emotions must not be sent as arbitrary
unvalidated tags. Non-verbal tags must come from `getNonVerbalTags()` so
callers can constrain LLM output to the selected provider.

Voice cloning must validate the audio source, enforce size and format limits,
and keep the audio content out of logs. Cached provider voice IDs must be
owned by an explicit persistence service; the driver must not read or mutate
global variables or access application tables directly.

If a cached Inworld voice ID fails, retrying a clone is a policy decision for
the wrapper/service layer, not an unconditional hidden retry inside the HTTP
request.

## 10. Capabilities

`getCapabilities()` returns a stable shape:

```php
[
    'languages' => ['en'],
    'supports_emotion' => true,
    'supports_non_verbal_sounds' => true,
    'prompt' => false,
    'cloning' => 'none', // audio, audio+text, or none
]
```

Additional provider capabilities may be included under a namespaced key, but
the common keys must retain their types. `getNonVerbalTags()` returns the
provider-supported tags without brackets; formatting for prompts is the
responsibility of the caller.

## 11. Error handling, logging, and security

- Use typed exceptions for configuration, transport, timeout, response, and
  filesystem failures.
- Keep the requested `string|false` convenience contract at the outer
  `synthesize()` boundary, while logging the typed cause and preserving it on
  the job for asynchronous callers.
- Never suppress cURL, file, JSON, or rename failures.
- Log connector ID, driver, cache key, status, duration, and byte count.
- Never log API keys, authorization headers, voice-reference base64 data,
  cloned audio, or full provider error bodies when they may contain secrets.
- Validate all URLs as `http` or `https`; do not permit arbitrary file or shell
  execution through connector metadata.
- Do not invoke ffmpeg or other shell commands from a driver. Any audio
  post-processing must later use a constrained, separately tested service.
- Enforce connect, transfer, total-duration, response-size, and clone-upload
  limits.

The shared `Chim\Lib\Logger` should be used with a stable classifier such as
`TTSWrapper`, `TTSDriver`, or the concrete provider name.

## 12. Testing strategy

Before adding live-provider tests, add deterministic tests for:

1. connector loading, unknown drivers, missing URLs, and API badge handling;
2. request normalization, nullable speed/pitch/language, and metadata rules;
3. cache-key traversal rejection and atomic finalization;
4. `open`/`process`/`close` lifecycle and cancellation;
5. timeouts, partial audio, empty responses, invalid statuses, and cleanup;
6. wrapper delegation and the blocking `synthesize()` convenience method;
7. PocketTTS audio.cpp and legacy payload construction;
8. capability and non-verbal-tag contracts;
9. Inworld emotion mapping, cloning validation, and response streaming;
10. redaction of credentials, voice references, and audio payloads.

Use an injected fake HTTP transport and fake audio cache. Live provider
requests must be opt-in integration tests and must never be required for the
unit suite.

## 13. Implementation order

1. Define typed request, job, result, settings, state, and exception objects.
2. Implement the safe audio cache and injectable non-blocking HTTP transport.
3. Implement `TTSDriverInterface` and `TTSWrapper` connector loading.
4. Implement PocketTTS/audio.cpp synthesis and its capability contract.
5. Add asynchronous lifecycle and blocking convenience tests.
6. Implement Inworld synthesis and capability mapping.
7. Add voice listing and cloning behind validated provider methods.
8. Integrate connector selection with the application/profile layer.
9. Add health checks and optional provider integration tests only after the
   local deterministic suite is complete.

## 14. Implementation status

Steps 1–7 are implemented and covered by `tests/Tts` (84 tests, no live
providers). Steps 8 (profile integration) and 9 (health checks and opt-in live
tests) are pending. `tests/tts-request-example.php` produces one line of speech
through connector #4.

Differences from the plan above:

- `Drivers/AbstractHttpTtsDriver.php` holds the shared lifecycle (open, wait,
  write, publish, clean up, log). Each driver only builds its request and turns
  received bytes into audio.
- `process()` throws the typed exception after marking the job `Failed`; the
  failure stays on the job (`getFailure()`). `synthesize()` and `run()` return
  `false` instead.
- `cloneVoice()` returns the new provider voice ID instead of `bool`, because
  callers need it to synthesize with the voice. Unsupported operations throw
  `TTSUnsupportedOperationException`.
- `open()` reuses existing audio for the effective cache key (section 7)
  unless the request sets `replaceExisting`; the returned job is already
  completed. When two jobs publish the same key without replacement, the first
  file is kept. The file name is the effective key, not the caller's key, so
  callers must take the name from `TTSProcessResult::$cacheKey` or the job.
- `run()` takes an optional completion callback; there is no cancel step, because
  `process()` does the waiting.
- Connector metadata entries that are form descriptions (`{"type": …,
  "description": …}`), as in the seeded PocketTTS connectors, are ignored and the
  driver default is used.
- PocketTTS: the API format comes from `api_format`, then the URL path, then
  port 8086. Voice samples are looked up in the metadata `voice_directories`
  list. A local service gets the sample path; a remote service gets it inline
  (base64, within the 1 MiB request limit, never converted with ffmpeg). Without
  a sample, a local service gets `default_voice` (`alba`). There is no endpoint
  fallback. Speed and pitch are not sent.
- Inworld: the URL defaults to `https://api.inworld.ai`. The streamed pieces
  are joined into one WAV file whose header is written at the end. Emotion tags
  are limited to the documented emotions plus an explicit mapping. Tag
  carry-over between sentences and cached voice IDs belong to the caller.
- Audio is stored in `cache/audio/` by default.

### Voice sample cache

Added after steps 1–7, so that providers which clone a voice from a WAV sample
can use the game's voices (the error that started it: audio.cpp answered
HTTP 500 for `femalenord`, because it had no voice file of that name).

- `Storage/VoiceSampleCache.php` keeps `cache/voices/<voice>.wav` plus a
  `<voice>.json` with its origin. Voice names are normalized (lowercase,
  spaces as `_`) and must be plain file names. Files are written through a
  temporary file and renamed into place.
- `Audio/VoiceSampleConverter.php` is a constrained post-processing service
  as section 11 asks for: it runs ffmpeg through `Audio/FfmpegProcess.php`
  (shared with the voice filters below), without a shell, on its own temporary
  files, with a 20 s limit. It reads `.fuz` (skipping the
  lip data), `.xwm` and `.wav`, and writes 24 kHz 16-bit mono WAV of at most
  15 s.
- `TTSWrapper::storeVoiceSample()` converts and stores a sample; it needs no
  connector. `POST /api/v1/tts/voice-sample` calls it (see
  `api/v1/tts/README.md`).
- Drivers report a new common capability, `voice_samples` (bool): the provider
  speaks from a sample sent with each request. PocketTTS reports it for the
  audio.cpp API only; Inworld does not.
- For such drivers `TTSWrapper::open()` (and so `synthesize()` and `run()`)
  sets `TTSRequest::$voiceSamplePath` from the cache. PocketTTS uses it after
  its `voice_directories`, by path for a local service and inline for a remote
  one. `TTSWrapper::synthesize()` now builds the request itself and calls
  `run()`, so the `tts.text` hook and the sample apply the same way everywhere.
- Not done yet: Inworld (cloning through `cloneVoice()` needs the provider
  voice ID stored per connector, which the cache could hold in its `.json`),
  and uploading samples to the older PocketTTS API (`/tts_to_audio`).

### Chatterbox

`Drivers/ChatterboxDriver.php` speaks through a Chatterbox Turbo server
(Dwemer-Dynamics/chatterbox `restapi.py`, DwemerDistro port 8020 by default).

Setting up a connector:

- `driver` is `chatterbox`; `url` is the server, such as
  `http://127.0.0.1:8020`. A URL already ending in `/tts_to_audio` is accepted.
  It must have no query or fragment. No API badge is used and there are no
  `configure()` settings.
- Every voice must be prepared on the server first (its `/upload_sample`), and
  the NPC's voice field must name it. The driver never uploads samples, never
  changes server settings and has no default voice: an empty voice is refused,
  and a voice the server does not know comes back as HTTP 404 and fails the
  line. Voice IDs are sent as they are, case kept, and must match the server's
  own rule: up to 128 letters, digits, `.`, `-` or `_`, starting with a letter
  or digit, without `.wav`.
- A connector imported from CHIM may add game voice names under
  `imported_chim_voice_compat.voice_map` (object, or JSON text), such as
  `{"femalenord": "nord_f_01"}`. Names are matched without regard to case. The
  connector is refused when two names differ only in case, a name or voice is
  empty or not a valid voice ID, or a mapped voice is itself a name mapped to
  something else. Resolving a voice twice gives the same result.
- Turbo speaks English and ignores `language`: requests in `en` or `en-*` are
  sent as `en`; any other language is refused rather than read in English.
  A request without a language uses the connector metadata `language`, and
  `en` when that is not set, so a connector marked `de` refuses such lines.
- When a voice is replaced on the server under the same ID, set or change the
  connector metadata `cache_revision`, or old audio for it is still reused.

Requests are `POST /tts_to_audio/` with only `text`, `speaker_wav` and
`language`; request options, speed, pitch and emotion are not sent. The
request limits (`TTSRequest` timeouts and `maxResponseBytes`) apply as for
other drivers; the server sends its WAV only once it is fully generated, so
long lines on a slow server need a larger `readTimeout`. Before publishing,
the reply is checked by `Audio/PcmWavValidator.php`: one complete PCM or
float WAV file whose RIFF and chunk sizes, pad bytes, format and data chunk
all agree with the bytes received (extra chunks such as `LIST` are allowed;
an extensible format chunk must be exactly the 40-byte layout). A cut, padded
or compressed reply fails the job and nothing is published.

CHIM computes lip sync only for 16-bit PCM WAV with format tag 1, and
`restapi.py` saves with `torchaudio.save` without an encoding, which writes
32-bit float. So a 32-bit float reply (plain or extensible) is rewritten in
its temporary file by `Audio/Float32WavNormalizer.php` as a 44-byte-header
16-bit PCM WAV with the same rate and channels, before it is published; other
chunks are dropped, samples are clamped to -1..1, and a NaN or infinite sample
fails the job. Tag 1 16-bit PCM is published unchanged. Every other format
(8, 24 or 32-bit PCM, 64-bit float, extensible PCM) is refused with a message
asking for the server to save 16-bit PCM
(`encoding="PCM_S", bits_per_sample=16`).

The imported voice map is read by `Drivers/ImportedVoiceMap.php`, shared with
the XTTS driver; each driver passes its own voice ID check.

### XTTS (FastAPI)

`Drivers/XttsFastApiDriver.php` speaks through the maintained XTTS server
(abeiro/xtts-api-server, `xtts_api_server/server.py`, checked at
`92efac8`; DwemerDistro port 8020 by default).

Setting up a connector:

- `driver` is `xtts-fastapi`, the name the seeded "ddistro xtts" connector
  already uses; `url` is the server, such as `http://127.0.0.1:8020`. A URL
  already ending in `/tts_to_audio` is accepted. It must have no query or
  fragment. No API badge is used and there are no `configure()` settings.
- The server must run **without streaming mode** (no `--streaming-mode` or
  `--streaming-mode-improve`). In streaming mode it plays the speech on its
  own speakers and answers every request with a placeholder `silence.wav`.
  A reply whose `Content-Disposition` names `silence.wav` (as `filename` or
  RFC 5987 `filename*`, any case or folder) fails the line, and nothing is
  published. The audio itself is not examined for silence.
- Every voice must be prepared on the XTTS host first: `<voice>.wav`, or a
  `<voice>` folder of `.wav` samples, in its speakers folder. The NPC's voice
  field names it. The driver never uploads samples, never changes server
  settings or folders and has no default or fallback voice (the seeded
  `fallback_male`/`fallback_female` metadata is not read): an empty voice is
  refused, and a voice the server cannot find comes back as HTTP 500
  ("Speaker ... not found") and fails the line.
- The server reads any `speaker_wav` ending in `.wav` as a sample path, an
  absolute one included, and joins other values onto its speakers folder. So
  voice names are opaque (case and spaces kept, up to 128 bytes of UTF-8) but
  may not contain `/`, `\`, `:` or control characters, start with a dot, or
  end in `.wav`.
- `imported_chim_voice_compat.voice_map` works as for Chatterbox, with the
  XTTS voice name rule.
- The language is the request's, else the connector metadata `language`,
  else `en`. It must be one of the server's codes (`ar`, `pt`, `zh-cn`, `cs`,
  `nl`, `en`, `fr`, `de`, `it`, `pl`, `ru`, `es`, `tr`, `ja`, `ko`, `hu`, `hi`),
  matched without regard to case and with `_` read as `-`, and is sent in
  lower case. Regional codes such as `en-US` are refused, not guessed.
- When a voice is replaced on the server under the same name, set or change
  the connector metadata `cache_revision`.

Requests are `POST /tts_to_audio/` with only `text`, `speaker_wav` and
`language`. Redirects are not followed. The server sends its WAV once it is
fully generated, so long lines need a larger `readTimeout`. It saves with
`torchaudio.save` without an encoding, so its reply is checked and converted
exactly as for Chatterbox (`PcmWavValidator`, then `Float32WavNormalizer`
for 32-bit float); other sample formats are refused.

Reply headers: `TTSHttpConnectionInterface::getHeader()` returns a header of
the final response by case-insensitive name (repeats joined by `, `). The
cURL connection keeps only the headers after the last status line, joins
folded lines, and aborts a reply whose headers pass 64 KB.

### OmniVoice

`Drivers/OmniVoiceDriver.php` speaks through the maintained CHIM OmniVoice
service (`server.py`, API 0.4.0, checked at `e261f32`; DwemerDistro port
8021 by default). It offers an XTTS-compatible `/tts_to_audio`, but serves
one active language library at a time and answers a missing or loosely named
voice with a fallback voice and a successful reply, so the driver checks
what the service says it spoke.

Setting up a connector:

- `driver` is `omnivoice`, the name the seeded "OmniVoice Default" connector
  already uses; `url` is the service, such as `http://127.0.0.1:8021`. A URL
  already ending in `/tts_to_audio` is accepted. It must have no query or
  fragment. No API badge is used and there are no `configure()` settings.
- The metadata `service_language` is required: the service's active
  language library, as the service reports it in `GET /active_language`
  (`active.id`, such as `sk`) or by a name the service resolves to a
  built-in library. Those names are the ones its `resolve_profile()` builds
  from the built-in `languages/*.json` at `e261f32`: each ID, the profile's
  `aliases` and any display or model language name only one profile uses,
  such as `slk`, `Slovak` or `slovenčina` for `sk`. They are compared
  without case or surrounding spaces and replaced by the library ID.
  `portuguese` names both `pt` and `pt-br` and is refused. Any other value
  is taken as a custom library ID, in lower case, and must follow the
  service's ID rule (letters, digits, `_` or `-`, up to 32 characters); a
  custom profile's own aliases are not known, so use its ID. The service
  ignores the request language (`honor_request_language: false`), so the
  request's and the metadata `language` are not used; the library ID is
  sent as `language` only so that it is part of the cache key, so `slk` and
  `sk` share cached audio. The driver never
  calls `POST /active_language` or `/ensure_language`; switch the library on
  the service and change `service_language` with it. The seeded connector
  has no `service_language` and is refused until one is set.
- Every voice must be prepared in the active library first
  (`voices/<language>/<voice>/reference.wav` and `reference.txt`), and the
  NPC's voice field names its folder exactly, case included. The service
  also matches names loosely (case, punctuation and any plugin ignored);
  such a match, or a fallback, returns another folder name and fails the line.
  Folder names must be printable ASCII up to 128 bytes, with a letter or
  digit, no surrounding spaces, and no `/`, `\`, `.` or `,`. The driver never
  uploads, prepares, deletes or reloads voices and has no default voice (the
  seeded `fallback_male`/`fallback_female` metadata is not read): an empty
  voice is refused. A library without voices answers HTTP 503 `no_voices`,
  which fails the line.
- `imported_chim_voice_compat.voice_map` works as for Chatterbox, mapping
  game voice names to folder names, with the OmniVoice folder name rule.
- `speed` is the request's, else the connector metadata `speed`, sent only
  when set; outside 0.5 to 1.5 (the service's range) it is refused, not
  clamped.
- When a voice is replaced in the library under the same name, set or change
  the connector metadata `cache_revision`.

Requests are `POST /tts_to_audio` with only `text`, `speaker_wav`,
`language` and, when set, `speed`. Before anything is published, the final
reply's `X-OmniVoice-Voice` must equal the folder name sent and
`X-OmniVoice-Language` must equal the library ID of `service_language`,
exactly; header names
are matched without regard to case. A missing, empty, repeated (joined with
`, `) or different value fails the line. The reply must then be one complete
16-bit PCM WAV file (format tag 1, checked by `PcmWavValidator`), which the
service writes; any other format is refused and nothing is converted.

### Cartesia

`Drivers/CartesiaDriver.php` speaks through the Cartesia API with
`POST /tts/bytes`, API version `2026-08-14` and the model `sonic-3.6`.

Setting up a connector:

- `driver` is `cartesia`; `url` defaults to `https://api.cartesia.ai`. A URL
  already ending in `/tts/bytes` is accepted. It must be `https`, with no user
  name, password, query or fragment. There are no `configure()` settings.
- An API badge holding the Cartesia API key is required. The key is sent only
  as `Authorization: Bearer …`; it never enters the URL, the body, the logs or
  the cache key (only the badge ID does).
- The NPC's voice field holds a Cartesia voice ID, sent as the string `voice`.
  IDs are opaque: up to 128 bytes of UTF-8, without control characters or
  surrounding spaces; their form is not otherwise checked. There is no default
  voice: an empty voice is refused. The driver never creates, clones or lists
  voices.
- `imported_chim_voice_compat.voice_map` works as for Chatterbox (opt-in,
  names without regard to case, refused when ambiguous or chained), mapping
  game voice names to Cartesia voice IDs with the rule above.
- The language is the request's, else the connector metadata `language`, else
  `en`, always sent. It must be one of Cartesia's base codes for `sonic-3.6`:
  `en`, `de`, `es`, `fr`, `ja`, `pt`, `zh`, `hi`, `ko`, `it`, `nl`, `pl`, `ru`,
  `sv`, `tr`, `tl`, `bg`, `ro`, `ar`, `cs`, `el`, `fi`, `hr`, `ms`, `sk`, `da`,
  `ta`, `uk`, `hu`, `no`, `vi`, `bn`, `th`, `he`, `ka`, `id`, `te`, `gu`, `kn`,
  `ml`, `mr`, `pa`, `or`, `ur` (`_` read as `-`, any case). This first version
  takes base codes only: regional codes such as `en-US` are refused, not
  guessed. Change the list only after checking it against Cartesia's languages
  for `sonic-3.6`.
- `speed` is the request's, else the connector metadata `speed`, sent as
  `generation_config.speed` only when set; outside 0.6 to 1.5 it is refused,
  not clamped.
- When a voice is changed on the account under the same ID, set or change the
  connector metadata `cache_revision`.

Requests carry `model_id`, `transcript`, `voice`, `language`, `output_format`
(`{"container": "wav", "encoding": "pcm_s16le", "sample_rate": 24000}`) and,
when set, `generation_config`. `Cartesia-Version` is part of the cache key, so
another API version never reuses audio. Redirects are not followed. The reply
must be one complete 16-bit PCM WAV file (format tag 1) at 24000 Hz, checked by
`PcmWavValidator`: a cut reply, or a header whose RIFF or data size is a
placeholder (zero, or larger than the bytes received, as a streamed WAV may
carry), fails the line and nothing is published or converted.

### ElevenLabs

`Drivers/ElevenLabsDriver.php` speaks through the ElevenLabs API with
`POST /v1/text-to-speech/{voice_id}?output_format=pcm_24000` and, unless a
request option names another, the model `eleven_multilingual_v2`.

Setting up a connector:

- `driver` is `elevenlabs`; `url` defaults to `https://api.elevenlabs.io`. A
  URL already ending in `/v1/text-to-speech` is accepted. It must be `https`,
  with no user name, password, query or fragment. There are no `configure()`
  settings.
- An API badge holding the ElevenLabs API key is required. The key is sent
  only as the `xi-api-key` header; it never enters the URL, the body, the logs
  or the cache key (only the badge ID does).
- The NPC's voice field holds an ElevenLabs voice ID, sent percent-encoded
  (`rawurlencode`) as one URL path segment, so `/`, `?` and `#` stay inside it.
  IDs are opaque: up to 128 bytes of UTF-8, without control characters or
  surrounding spaces, and not `.` or `..` (dot segments would move the path);
  their form is not otherwise checked. There is no default voice: an empty
  voice is refused. The driver never creates, clones, lists or activates
  voices.
- `imported_chim_voice_compat.voice_map` works as for Chatterbox (opt-in,
  names without regard to case, refused when ambiguous or chained), mapping
  game voice names to ElevenLabs voice IDs with the rule above.
- The request language and the connector metadata `language` are never
  sent, and the capabilities claim no language list: `eleven_multilingual_v2`
  reads the language from the text. Only the request option below sends
  `language_code`.
- The request option `elevenlabs` may tune one request. It is a flat map of
  only `model_id` (`eleven_` plus lowercase letters, digits or `_`), `speed`,
  `stability`, `similarity_boost`, `style`, `use_speaker_boost`,
  `v3_audio_tags` (bracketed tags such as `[whispers] [sad]`, up to 200 bytes)
  and `language_code` (two letters); any other name or an unusable value fails
  the request. Null or blank keeps the connector's setting; 0 and `false` are
  sent. Its voice settings replace the connector's one by one, and its speed
  comes before the request's. `language_code` is sent only to `eleven_v3`,
  `eleven_flash_v2_5` and `eleven_turbo_v2_5`. On `eleven_v3`, `speed` and
  `use_speaker_boost` are never sent, not even from the connector, and the tags
  are put before the text with one space; other models never get the tags.
  Without the option the body is exactly the connector's. Only the player's
  lines set it today (`player.elevenlabs.*`, see the
  [ConfigManager](../../managers/ConfigManager/README.md#player)); the option
  changes the body, so it changes the cache key.
- `voice_settings` come from the connector metadata, each only when set, so
  otherwise the voice's own settings apply: `stability`, `similarity_boost` and
  `style` (numbers from 0 to 1), `use_speaker_boost` (`true` or `false`) and
  `speed`. The speed is the request's, else the metadata's, and is refused,
  not clamped, outside 0.7 to 1.2. Bad metadata fails the connector.
- When a voice is changed on the account under the same ID, set or change the
  connector metadata `cache_revision`.

Requests carry `text`, `model_id` and, when set, `voice_settings` and `language_code`. The
voice ID is in the cache key through the path and `output_format` through the
query value, so another voice or format never reuses audio. Redirects are not
followed.

The reply is raw mono 24 kHz signed 16-bit little-endian PCM with no header.
The driver writes a 44-byte placeholder header, streams the PCM after it into
the job's temporary file, and at the end writes the real mono 16-bit RIFF
header. The transport is given the size limit less those 44 bytes, so the
finished file stays within `maxResponseBytes`. The line fails and nothing is
published when the reply is empty or an odd number of bytes; when its
`Content-Type` is not empty, `application/octet-stream` or an audio type
(audio types naming an encoding or container, such as `audio/mpeg` or
`audio/wav`, are refused); when the PCM starts with a `RIFF`, `ID3`, `OggS` or
`fLaC` signature; or when the finished file does not read back through
`PcmWavValidator` as mono 16-bit PCM at 24000 Hz holding exactly the bytes
received. Nothing is converted: MP3 is never renamed to WAV and no transcoder
is run.

### Piper TTS

`Drivers/PiperTtsDriver.php` speaks through a local Piper TTS HTTP server
(`POST /synthesize`).

- `driver` is `piper-tts`; `url` defaults to `http://127.0.0.1:5000`. A URL
  already ending in `/synthesize` is accepted. It must have no query or
  fragment. No API key is sent and there are no `configure()` settings.
- The NPC's voice field names a Piper voice model installed on the server,
  such as `en_US-amy-low`, sent as `voice` (up to 128 bytes of UTF-8, without
  control characters or surrounding spaces). There is no default voice.
  `imported_chim_voice_compat.voice_map` works as for Chatterbox.
- The body is `text`, `voice` and `length_scale` (metadata `length_scale`,
  default 1.0, clamped to 0.2–4.0). `noise_scale` and `noise_w_scale` are
  sent only when the metadata sets them, clamped to at most 1 (below 0.1
  counts as unset, as in the old connector); `speaker` only when it is
  non-blank text and `speaker_id` only when it is a whole number above zero.
- The reply is checked and converted as for XTTS (`PcmWavValidator`, then
  `Float32WavNormalizer` for 32-bit float); other sample formats are refused.

### Kokoro

`Drivers/KokoroDriver.php` speaks through Kokoro's OpenAI-compatible speech
API (`POST /v1/audio/speech`).

- `driver` is `kokoro`; `url` is required, such as `http://127.0.0.1:8880`.
  A URL already ending in `/v1/audio/speech` is accepted. It must have no user
  name, password, query or fragment. There are no `configure()` settings.
- An API badge is optional. When the connector has a key it is sent only as
  `Authorization: Bearer …`, for remote OpenAI-compatible hosts; it never
  enters the body, the logs or the cache key.
- The body is `model` (metadata `model`, default `kokoro`), `input`, `voice`,
  `response_format: "wav"`, `speed` (metadata `speed`, default 1.0) and
  `stream: false`, so the whole WAV comes back at once.
- The voice is chosen in this order, names compared in lower case: the
  connector's `imported_chim_voice_compat.voice_map` (values must be Kokoro
  voices); a Kokoro voice or blend such as `af_sky`, `af_sky(2)` or
  `am_fenrir+am_onyx`, sent as it is; the built-in Skyrim voice type map
  ported from the old CHIM connector (for example `malenord` → `am_michael`).
  Any other voice fails the line with a clear error; there is no silent
  default.
- The reply is checked and converted as for XTTS.

### Not ported: xVASynth

The old xVASynth connector is not ported. xVASynth writes the audio to a file
path on the Windows host instead of returning it over HTTP, which does not fit
the HTTP driver lifecycle and would need the server to read the host's
filesystem.

### Voice filters

An NPC can have a voice filter: a fixed ffmpeg treatment of its finished
speech, as in the original CHIM.

- `Audio/VoiceFilterCatalog.php` holds `none` and the 19 selectable filters,
  originally copied from
  HerikaServer `5fe38b7`, `lib/core/tts_filter_presets.php`, catalogue
  version 3. CHIM tunes the existing sneaking and combat presets for lighter,
  clearer quiet speech and faster, more forceful combat speech. Dedicated combat
  barks use combat when the saved filter is none or sneaking. Other saved
  effects stay in place because barks carry no live form. No saved choice
  changes. Filter graphs exist only in this
  class; no request, metadata or import field is ever read as filter text.
- The saved choice is the NPC column `core_npc.voicefilter` (the original's
  metadata `tts_filter_preset` was copied into it once by migration
  `Version20261106170000` and is no longer read). `normalize()` reads it without regard to case
  or surrounding spaces, and give `none` for a missing value, a value that is
  not text, or one that is not a filter ID.
- `Audio/VoiceFilter.php` makes the filtered copy of any provider's completed
  `TTSProcessResult`, in the same audio cache, so the game fetches it like any
  other line. `none` returns the dry result itself. Otherwise:
  - the filter ID must be an exact catalogue ID (normalize stored values
    first), and the result must be completed audio at its own key of this
    cache;
  - the dry file is copied once, through one handle, into a temporary file of
    the cache, at most 16 MiB (the default reply limit of a request), and the
    copy must pass `PcmWavValidator`. The key and ffmpeg both use that copy;
  - the filtered key is the SHA-256 of a JSON identity holding a version tag
    (`tts-filter-1`), the dry cache key, the SHA-256 and size of the dry bytes,
    the filter ID, its graph and `VoiceFilterCatalog::REVISION`, plus `.wav`.
    New dry audio under the same dry key (a request with `replaceExisting`)
    therefore gets a new filtered file and never reuses a stale one. An
    existing filtered file is reused (`fromCache`) without running ffmpeg;
  - ffmpeg runs through `FfmpegProcess` on the two temporary files (`file:`
    paths), with a 10 s limit and `-fs` at the 32 MiB output limit; output that
    reaches the limit is refused rather than published cut. The output must be
    one complete mono 16-bit PCM WAV (format tag 1) at 24000 Hz, which the
    game's lip sync reads. It is published without replacement: when two runs
    finish the same key, the first file is kept;
  - the dry file is never written, renamed, replaced or marked, and no file is
    written next to it. Temporary files are removed in every case.
  - Every failure throws (`InvalidArgumentException` for a caller error,
    `TTSFileException` for ffmpeg or file problems) and publishes nothing.
- On one 16 MiB line (about 170 s of speech) the slowest filter took 2.5 s.
  The longest output, `drawling`, is about 9 MB.

Integration:

- Dialogue: resolve the filter once per reply from the responding NPC's
  saved filter and current voice state, apply it after synthesis and before the line is completed, and
  on any filter failure log it and deliver the dry audio unchanged.
- Editor: the generic edit API accepts for `voicefilter` (or its PATCH alias
  `voice_filter_preset`) only an exact catalogue ID, `none` stored as `none`, and
  offer `VoiceFilterCatalog::options()` as the choices.
- Raise `VoiceFilterCatalog::REVISION` whenever a graph or the fixed ffmpeg
  options change, so filtered audio is made again.

### NPC voice fallback

An NPC with no voice of its own can speak with the legacy CHIM voice for its
race and gender, as in HerikaServer `origin/aiagent` `6b45d9f`,
`lib/core/tts_fallback.class.php` (its default table only; the editable
`core_tts_fallback` overrides are not ported, and nothing is stored).

- `NpcVoiceFallback::choose($stored, $requested, $actorDetails)` applies the
  dialogue order (saved, then requested, then a candidate only when the saved
  voice was read and is absent, nothing was requested and the exact actor link
  is known) and returns the voice with the fallback to try for `''`.
- `NpcVoiceFallback::candidate($race, $gender)` gives the table's voice, such
  as `femalenord` for `NordRace` and `female`, or null. Races match the
  EditorID or the legacy aliases (`Altmer`, `High Elf`, `NordChildRace`, ...)
  ignoring case, spaces and punctuation; genders match as in CHIM (`f` or
  text containing `female`, then `m` or text containing `male`).
- `NpcVoiceFallback::select($tts, $candidate)` keeps the candidate only when
  `TTSWrapper::speaksGameVoice()` says the connector really speaks it, else
  null, so the caller keeps its own default. Nothing is sent to the provider.
- The voice preview (`api/v1/tts/README.md`) has no request and no actor
  link, so `NpcVoice::fallbackCandidate($characterId)` proposes a candidate
  only when the NPC has linked actors and all of them give the same non-null
  one; it then goes through `select()` like dialogue's.
- `speaksGameVoice()` is a driver operation. Chatterbox, XTTS, OmniVoice,
  Cartesia and ElevenLabs: the name is a key of
  `imported_chim_voice_compat.voice_map` (case ignored; an identity mapping
  such as `{"malenord": "malenord"}` counts, a name that is only another
  name's target does not). Inworld: the same with its own map. PocketTTS: the
  audio.cpp API on a loopback host, with a sample that `PcmWavValidator`
  accepts as a complete WAV file of at most 16 MiB in plain 16-bit integer
  PCM (what audio.cpp's WAV reader takes and `VoiceSampleConverter` writes;
  a compressed or cut file does not qualify), the one a request would take (a `voice_directories` file first, then
  the voice sample cache). A remote audio.cpp service gets samples inline and
  whether one fits depends on each line's text, so it does not qualify; nor
  does the older API.
- Dialogue uses it for NPC replies (see the dialogue plan, section 9). The
  player's line does not.

Proposed preview integration (#43/#47/#57, after this stack; no UI change):
the preview has a character ID, not one actor link, and several links may
share it. Read the saved voice with `Npc::findVoiceId()`; when it is read and
absent (a failed read skips the fallback), take `candidate()` of every
`NpcActor::findByCharacterId()` link and use the voice only when every link
gives the same non-null one (otherwise none), then `select()` against the
preview's connector. `options.voice_id` does not exist there.

### Speech text and pronunciation

`TTSWrapper::open()` is the one place where a line's text becomes the text a
provider speaks. Every caller passes through it exactly once per request
(dialogue, the player's lines, `run()` and `synthesize()`, and any later caller
such as a voice preview), so all of them get the same result. It runs, in this
order:

1. the pronunciation dictionary (`lib/PronunciationDictionary.php`);
2. the `tts.text` plugin hook, on the result, as before.

The changed text is sent with `TTSRequest::withText()`; the caller's request
keeps the written text, so the dialogue payload's `text` and `subtitle`, the
history and the logs never see the spoken spelling. Because the effective cache
key includes the request body as sent (section 7), audio made before a rule
changed is never reused for the new spelling. The voice filter key follows from
the dry key.

The rules are the global settings `tts.pronunciation.rules` and
`tts.pronunciation.defaults` (on by default). TTS Studio's Pronunciations tab
and dialogue share 155 English spellings for characters, places and lore.
Whole-word forms such as `Jarl` and `Jarls` have separate entries.
Use the text preview to check replacements and audition the spoken spelling
with the intended voice.

An active custom pronunciation for part of a built-in phrase takes priority.
For example, a custom `Dagon` applies inside `Mehrunes Dagon`. A custom entry
for the full phrase still wins. Matching ignores case and uses whole words
in any script. The longest remaining match at each word wins. The dictionary
inserts spoken text literally in one pass without matching it again.
`’` and `'` are the same in a rule and any run
of spaces matches one space. It is a lookup over the text's words, not a regular
expression built from the rules, so its cost is bounded by the text (at most 64
KiB, before and after) and the rules (at most 256, 120 and 240 characters). A
text that is too long, or not valid UTF-8, is spoken as written. Rules that
cannot be read are logged and the text is spoken as written. Unicode
normalization (NFC/NFD) is not applied.

The editor supports custom rules scoped by speaking NPC, race and Oghma tags.
Edit a built-in entry to override its spelling or disable it for all speakers.
