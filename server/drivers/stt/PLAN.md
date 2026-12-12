# STT Drivers Plan

## 1. Purpose

The `drivers/stt` directory turns a short player recording (push-to-talk in the
CHIM 4 DLL) into text. It is used only by `api/v1/speech/transcribe.php`.
Application code never creates a concrete driver; it goes through `STTWrapper`.

| File | Responsibility |
| --- | --- |
| `SpeechWav.php` | Validates the uploaded WAV and tells silence from sound |
| `STTWrapper.php` | Loads the chosen STT connector, checks it, resolves the API badge, creates the connector's driver, builds the provider hint terms (vocabulary and listener name), trims and caps the text |
| `STTDriverInterface.php` | The one operation a provider driver offers: `transcribe()` |
| `Drivers/OpenAiTranscriptionDriver.php` | `openai`: OpenAI-compatible multipart transcription (OpenAI Whisper, Parakeet) |
| `Drivers/LocalWhisperDriver.php` | `localwhisper`: the legacy local Whisper service (`/api/v0/transcribe`) |
| `Drivers/InworldTranscriptionDriver.php` | `inworld`: Inworld's synchronous JSON transcription |
| `Drivers/DeepgramTranscriptionDriver.php` | `deepgram`: Deepgram live NPC audio or the pre-recorded listen endpoint (raw WAV) |
| `Drivers/TranscriptionHttpClient.php` | The bounded cURL POST used for completed recordings |
| `Exception/STTException.php` | Any STT failure; `STTConfigurationException` for speech input that is off or misconfigured |

### Optional live NPC push-to-talk

GET /api/v1/speech/stream advertises X-Chim-Speech: pcm16-v1 for Deepgram nova-3,
Local Whisper and unkeyed Parakeet (openai driver, model parakeet-tdt-0.6b-v3,
path /v1/audio/transcriptions). PUT on that route takes a chunked application/octet-stream
body of 16 kHz mono signed little-endian PCM, followed by ASCII END1 and the unsigned
little-endian 32-bit PCM byte count. The client retains the WAV until the answer.
A buffering proxy can remove the latency benefit. The normal WAV endpoint stays available.

STTWrapper sends Local Whisper or Parakeet an ordinary WAV after at least 500 ms of audio
and 100 ms of quiet. It attempts this once per take. Any later sound at the WAV silence
threshold invalidates that result, including sound in the final partial frame. In that case
or without a pause, recognition uses the whole recording at release. A normal take uses one
or two local calls. The client can still retry a failed upload with the completed WAV.
The probe also sends X-Chim-Speech-Mode (local or live). Local calls have the normal
30 second WAV response budget. The existing speech lock covers the take. Neither service needs a new endpoint.

Drivers/DeepgramStream.php holds one provider socket per take under the existing speech lock.
It sends masked binary frames, then CloseStream only for a complete 0.3–15 second take.
Only final segments followed by Metadata produce a speech.transcript response.
No interim text, audio, provider key or vocabulary is logged by this transport.

## 2. Flow and the exception to queued dialogue

PLAN.md §5 describes the usual flow: the DLL sends a request, the work is
queued, and the result is announced over the WebSocket. Transcription does not
follow it. The DLL waits for the text in the same request. Before it records,
on key down, it sends the existing `POST /api/v1/dialogue/cancel` (`reason`
`"push_to_talk"`), so replies the player interrupted are cancelled even when no
words follow; that needs no server change.

1. The DLL records while the key is held and sends the WAV to
   `POST /api/v1/speech/transcribe` (`Content-Type: audio/wav`).
2. The route validates the WAV, calls the provider once and answers
   `{"type": "speech.transcript", "text": "..."}`.
3. The DLL sends the text as an ordinary `POST /api/v1/dialogue/request`
   (`input_mode` `"voice"`), so the reply follows the normal queued flow.

This is allowed because the work is bounded preprocessing: at most 15 seconds of
audio, one provider call of at most 20 seconds, no dialogue created, nothing
stored. The route never touches `MessageHandler`, the prompt or memory; it only
returns text. An empty text means nothing was heard, and the DLL then sends no
dialogue request.

## 3. Configuration

Speech input uses an STT connector, stored in `core_stt_connector` like the TTS
and ITT connectors and edited with the generic edit API as the `stt-connector`
entity (`api/v1/editing/README.md`). The global setting `stt.connector_id`
(`managers/ConfigManager/README.md`) chooses the connector in use. It defaults
to `0`, which turns speech input off; it has no profile or NPC override. A
fresh database selects Parakeet after this table exists
(`Version20261128023000`): driver `openai`, URL
`http://127.0.0.1:8022/v1/audio/transcriptions`, metadata model
`parakeet-tdt-0.6b-v3`, and no API badge. That seed runs only while
`dialogue.connector.global_only` is true and `stt.connector_id` is not stored.
An existing database, and any stored choice including 0, is left unchanged.

| Column | Meaning |
| --- | --- |
| `driver` | `openai` (an OpenAI-compatible transcription endpoint: OpenAI Whisper or Parakeet), `localwhisper` (the legacy local Whisper service), `inworld` or `deepgram`; see "Provider configurations" below |
| `url` | The provider's exact transcription endpoint, used as given: nothing is added to it. Only `http://` and `https://` URLs without credentials are accepted, and redirects are not followed. The URL of each provider is listed below |
| `label` | A name for people choosing the connector |
| `api_badge_id` | API badge whose key is sent to the provider: `Authorization: Bearer` for `openai` (optional; empty when the provider needs no key), `Authorization: Basic` for `inworld` (required), `Authorization: Token` for `deepgram` (required). `localwhisper` never reads or sends it. A badge used by a connector cannot be deleted (409). A badge linked to a DwemerDistro global key is resolved for the driver and this exact URL only (see `api/v1/editing/README.md`, API keys) |
| `metadata.model` | Provider model, required for `openai` (such as `whisper-1`) and `inworld` (`inworld/inworld-stt-1`); `deepgram` uses `nova-3` when it is missing; `localwhisper` refuses it |
| `metadata.language` | Optional language code such as `en`; missing or `''` lets the provider detect it. `localwhisper` refuses it |
| `metadata.timeout_seconds` | Retired. Speech input always uses 15 seconds (connection limit 3). A stored value is ignored, and the edit API omits the key on read and drops it on write without removing other metadata keys |
| `metadata.vocabulary` | Optional list of names the provider should spell correctly, such as `["Dragonborn", "Whiterun"]`; see "Vocabulary hint" below. Missing, `null` or `[]` sends no hint. `localwhisper` refuses it |

Keys belong in API badges, never in `metadata`. The generic editor cannot stop
someone from pasting a key into the metadata, so do not.

The route boots the database and reads `stt.connector_id` once per request, so
a changed choice applies to the next recording. There is no fallback: `0`, a
chosen connector that no longer exists, an unknown driver, an invalid URL, a
missing model (`openai`, `inworld`), an unusable `metadata.vocabulary`, a badge
that does not exist or has an empty key (`openai`, `inworld`), an `inworld`
connector without a badge or whose key has a control character, an `inworld`
model or language that is not valid UTF-8, or a `localwhisper` connector with a
model, language or vocabulary answers 503 and logs the reason. These checks
run when the connector is loaded, before the route looks at the recording, so
they answer 503 for a silent recording too; a usable connector answers a silent
recording with an empty text and no provider call. An `openai` connector
without a badge that calls a provider needing a key gets the provider's
refusal, answered as 502. Missing database settings also answer 503, even for a
connector without a badge, because the choice itself is stored in the
database. The endpoint is chosen by the administrator only, never by a request.

### Provider configurations

Five providers are supported through four drivers. Each example is the body of
`POST /api/v1/edit/stt-connector` (see "Moving from the earlier `stt` block"
below for the full request); the badge number is an example, use your own.

| Provider | `driver` | `url` | `metadata` | `api_badge_id` |
| --- | --- | --- | --- | --- |
| OpenAI Whisper | `openai` | `https://api.openai.com/v1/audio/transcriptions` | `{"model": "whisper-1", "language": "en"}` | Required in practice: an OpenAI API key, sent as `Authorization: Bearer`. Without one OpenAI refuses the call (502) |
| Parakeet (DwemerDistro `parakeet-api-server`) | `openai` | `http://127.0.0.1:8022/v1/audio/transcriptions` | `{"model": "parakeet-tdt-0.6b-v3"}` | Empty; the server needs no key. Parakeet has no driver of its own: it stays on `openai` |
| Local Whisper (legacy `remote-faster-whisper`) | `localwhisper` | `http://127.0.0.1:9876/api/v0/transcribe` | `{}` | Empty; it is never read or sent |
| Inworld | `inworld` | `https://api.inworld.ai/stt/v1/transcribe` | `{"model": "inworld/inworld-stt-1", "language": "en-US"}` | Required: the Inworld Basic credential, stored exactly as Inworld shows it (already base64), sent as `Authorization: Basic` |
| Deepgram | `deepgram` | `https://api.deepgram.com/v1/listen`, exactly | `{"model": "nova-3"}`, optionally with `"language": "en"` | Required: the Deepgram API key, sent as `Authorization: Token` |

**OpenAI Whisper.** The multipart request has `file`, `model`,
`response_format=json`, the `language` when set and the `prompt` hint when
there is one. Only the transcriptions endpoint is used: speech is transcribed
in the language spoken, never translated to English. This matches the legacy
CHIM default `$STT["WHISPER"]["TRANSLATE"]=false`; Whisper's translation
endpoint (`/v1/audio/translations`) is not supported.

**Parakeet.** The same `openai` driver and request. The URL must end in
`/v1/audio/transcriptions`: nothing is added to it, unlike the legacy CHIM
setting, which took `http://127.0.0.1:8022` and added the path itself. The
server accepts the OpenAI fields but ignores `model`, `language` and
`prompt`: it always runs its loaded Parakeet model and detects the language
itself. `metadata.model` is still required, because the `openai` driver always
sends one; any name works, and `parakeet-tdt-0.6b-v3` keeps it readable. A
language or vocabulary is sent but has no effect, so leave them out.

**Local Whisper.** The legacy service's own route, not an OpenAI-compatible
one: one multipart field `audio_file` and a JSON answer whose `text` is the
transcript. Nothing else is sent: no key, model, language or hint. A
`metadata.model`, `metadata.language` or `metadata.vocabulary` that is not
missing, `null`, blank or `[]` refuses the connector (503) instead of being
ignored. Everything else is set in the service's own YAML configuration, which
this application cannot see or change:

- `faster_whisper.model` and `faster_whisper.language` choose the model and the
  language.
- `faster_whisper.translate` must be `false` (the legacy CHIM default) so
  speech is transcribed rather than translated to English. Some configurations
  shipped with the service set `translate: yes`; with those, the text this
  application receives is an English translation.
- `transformations` (lower or upper case, regular-expression replacements such
  as `["(bunny|hare)", "rabbit"]`) are applied by the service before it
  answers. The text received is already transformed, and this application
  cannot tell.
- `debug.save_audio` makes the service write every recording to
  `debug.save_path`, and the service prints every result, transcript included,
  to its own console output.

This application does not store or log the audio or the transcript; what the
service keeps depends only on its configuration above.

**Inworld.** One JSON request: `transcribeConfig` (`modelId`,
`audioEncoding` `AUTO_DETECT`, `sampleRateHertz` 16000, `numberOfChannels` 1,
the `language` when set, and `prompts` when there are hint terms) and
`audioData.content`, the whole WAV in base64. The model has no default: write
`inworld/inworld-stt-1` explicitly. The model and the language are sent as
JSON, so they must be valid UTF-8 (503 otherwise). The language is sent as
written; the legacy CHIM Inworld setting used regional codes such as `en-US`. Audio, terms and the listener name go to
Inworld's servers; how long Inworld keeps them follows Inworld's own policy.

**Deepgram.** The pre-recorded listen endpoint
([docs](https://developers.deepgram.com/docs/pre-recorded-audio)): the whole
WAV is the raw request body (`Content-Type: audio/wav`), and the settings go in
the query string: `model` (`nova-3` when `metadata.model` is missing),
`punctuate=true`, `language` when set, and for `nova-3` models one repeated
`keyterm` per hint term
([keyterm prompting](https://developers.deepgram.com/docs/keyterm)), each
percent-encoded per RFC 3986 (a space is `%20`). Other models get no `keyterm`,
because Deepgram documents it for Nova-3 only. The hint terms are the same
listener name and vocabulary as for the other drivers, within the same 32-term
and 512-byte limits. The URL must be exactly
`https://api.deepgram.com/v1/listen`; any other URL refuses the connector (503),
so the key is never sent elsewhere, and redirects are not followed. The model
and the language must be plain codes (letters, digits, `.`, `_`, `-`, at most
64 characters), or the connector is refused. The transcript is
`results.channels[0].alternatives[0].transcript`. There is no fallback to
another provider. Audio, terms and the listener name go to Deepgram's servers;
how long Deepgram keeps them follows Deepgram's own policy. The configuration UI
offers a **Deepgram** named setup for a new STT connector, which fills the
driver, this URL and `nova-3`; the badge is still chosen by hand.

**Answers.** `openai` and `localwhisper` read the JSON `text` string, `inworld`
reads `transcription.transcript`, `deepgram`
`results.channels[0].alternatives[0].transcript`. An answer without that string (missing,
`null` or not a string) is a provider failure, answered as 502. An explicit
empty string means nothing was heard and is answered as 200 with an empty
`text`: a pure test tone sent to a live provider earlier came back that way,
and it is not an error.

### Vocabulary hint

Recognizers often misspell Skyrim names ("why trun" for Whiterun). The
original Herika sent the provider a `prompt` built from character names plus
recent dialogue. Here the hint is a static list the administrator writes
in the connector's `metadata.vocabulary`, plus, for a request that names its
listener, that NPC's profile name (see "Listener name hint" below). Nothing is
taken from the dialogue history, and no name or word is taken from the request.

The suggested starter list is `Dragonborn` and `Whiterun`, in that order:
these are the fixed terms the original CHIM prompt always contained, the
part that did not depend on the scene. The list is opt-in. Nothing adds it by
default, and no installation or migration writes it into a connector; an
administrator who wants it writes it as shown below.

```json
{"model": "whisper-1", "language": "en",
 "vocabulary": ["Dragonborn", "Whiterun"]}
```

A `PATCH /api/v1/edit/stt-connector/{id}` with `metadata` replaces the whole
column, not single keys. Send the existing `model`, `language` and any other
key you want to keep together with `vocabulary`. `timeout_seconds` is dropped
and does not remove those keys. A key left out is removed (a missing model
then refuses the connector):

```sh
# Example only: replace 7 with your connector ID; copy the other keys from the stored connector.
curl -X PATCH 'http://localhost/api/v1/edit/stt-connector/7' \
     -H 'Content-Type: application/json' \
     -d '{"metadata": {"model": "whisper-1", "language": "en",
                       "vocabulary": ["Dragonborn", "Whiterun"]}}'
```

Both examples send the multipart field `prompt` = `Dragonborn, Whiterun` to an
`openai` connector; an `inworld` connector sends the same terms as the list
`"prompts": ["Dragonborn", "Whiterun"]`, and a `localwhisper` connector refuses
a vocabulary. Each term stays one term: `"Jarl Balgruuf, the Greater"` is one
`prompts` entry for Inworld, and appears unchanged inside the joined `prompt`
for `openai`. Missing, `null` or `[]` sends no `prompt` or `prompts` field at
all, exactly as before.
Otherwise the list is checked when the connector is loaded, and any problem
refuses the whole connector (503, also for a silent recording) instead of
sending part of the list:

1. Write it as a JSON array of at most 64 entries; a string or a keyed object
   is refused. Metadata is decoded into PHP associative arrays, so an empty
   object `{}` reads as an empty list (no hint), and an object whose keys are
   `"0"`, `"1"`, ... in order cannot be told from an array and is accepted.
   The shared JSON decoding is not changed for this.
2. Each entry, as stored, must be a string of at most 256 bytes, valid UTF-8,
   with no control character (Unicode `Cc`: NUL, tab, line breaks, DEL and
   the C1 range). This is checked before trimming, so a tab or NUL at either
   end is refused, not trimmed away.
3. Each entry is trimmed of surrounding spaces (Unicode separators such as
   U+0020 and U+00A0), must not then be empty, and must be at most 64 bytes.
4. Exact repeats are dropped, keeping the first; the comparison is
   case-sensitive, so `Lydia` and `lydia` are both kept. The order stays as written.
5. At most 32 different terms, joined with `, ` into at most 512 bytes
   (separators included).

Limits count UTF-8 bytes, not characters: `Ysgramor` is 8 bytes, while a
non-Latin name may take 2 to 4 bytes per character. The application caps bytes
and never truncates; a list over a limit is refused. A provider may apply a
lower or token-based limit of its own: OpenAI documents a 224-token prompt
limit for `whisper-1`
([source](https://developers.openai.com/api/docs/guides/speech-to-text)), so part of a long list may be ignored there. The logged
reason names only the entry index and the rule broken (for example
`metadata.vocabulary[3] contains a control character.`), never the term itself.

Provider support varies. The hint only helps with models that accept the
multipart `prompt` field, such as `whisper-1`, which treats it as a spelling and
style hint; other models and some OpenAI-compatible local servers ignore the
field, and some may refuse the request. A refusal is a provider failure
answered as 502, with the HTTP status in the log, and it is not retried. If a
provider refuses the field, remove the vocabulary. Parakeet accepts the field
and ignores it. Inworld accepts only terms made of letters, digits, spaces and
`. , ' ( ) : ! ? ; -`; any other term is left out of `prompts` at each call
(the log records how many, never which), and the other terms are still sent.
The 32-term and 512-byte limits are counted the same way for every driver, on
the terms joined with `, `.

To remove the hint, PATCH the full metadata as above without `vocabulary`, or
with `"vocabulary": []`; the next recording is sent without a `prompt`.

Privacy: the terms are sent to the chosen provider with every recording that
is not silent, so list only names you are content to share with it, and never
keys or personal data. This application does not log or store them anywhere
else, but what the provider keeps, logs or uses them for follows its own
policy (for the local Whisper service, its own configuration; see "Provider
configurations"). With an `http://` URL the terms, like the audio and any key, travel
unencrypted; use `https://` for any provider not on the same machine.
The generic editor's description of the `stt-connector` entity names model
and language. This document is the reference for `vocabulary`. The provider
time limit is fixed at 15 seconds.

### Listener name hint

The original CHIM prompt started with the character's name, then `Dragonborn`
and `Whiterun`. CHIM 4's DLL tells the route who the player is speaking to with
two optional request headers, taken when the push-to-talk key went down (see
the CHIM 4 repository's `docs/design/push-to-talk.md`):

| Header | Accepted form |
| --- | --- |
| `X-Chim-Listener-Rid` | Exactly 8 uppercase hexadecimal digits, such as `0001A68F` |
| `X-Chim-Playthrough-Id` | Exactly a 36-character lowercase UUID |

The lookup runs only after the route holds the speech lock: speech input that
is off, an unusable connector (including its `metadata.vocabulary`), a silent
recording and a busy (429) request answer exactly as before, without any lookup.
The route gives the provider a name only when all of these hold:

1. Both headers are present and in the exact form above; this is checked before
   any lookup. A header that is missing, longer, shorter, in another case or
   with a `0x` prefix gives no name.
2. The rid is not the player (`00000014`) and not a runtime (`FF`) form. Runtime
   links have no plugin and are not rewound by a load, so after a load an `FF`
   rid may still point at an actor that held it earlier; they never give a name.
3. The playthrough is the active one. The lookup runs inside
   `Playthrough::withActivePlaythrough`, a short read-only transaction that ends
   before the provider is called; another playthrough is never used instead.
4. The load order decodes the rid to exactly one plugin, exactly one stored
   actor link matches it, and that NPC has a profile. The name used is the
   profile's canonical name (`core_npc.canonical_name`, the name dialogue
   prompts use), not the actor link's display name. An NPC the DLL has not
   registered yet (it registers the listener when the line is sent) gives no name.
5. The name passes the same checks as a vocabulary entry (rules 2 and 3 of the
   vocabulary list above) and is trimmed the same way. A name that fails is
   left out, not refused.

The check cannot tell an older load of the same playthrough from the current
one; the DLL drops a take when its load is replaced, so that upload never
reaches the player. A placed NPC renamed after the save keeps its current name.

With a name, the hint terms are the name, `Dragonborn`, `Whiterun`, then the
configured terms in order, each skipped when it is already in the hint (exact,
case-sensitive). The name and the two fixed terms always come first; the first
configured term that would pass 32 terms or 512 bytes (joined with `, `) ends
the list, even if a later, shorter term would fit. For example, a listener
`Lydia` with `["Whiterun", "Hulda"]` sends the `openai` `prompt`
`Lydia, Dragonborn, Whiterun, Hulda`, or the `inworld` `prompts`
`["Lydia", "Dragonborn", "Whiterun", "Hulda"]`; with no vocabulary,
`Lydia, Dragonborn, Whiterun` or `["Lydia", "Dragonborn", "Whiterun"]`. A
`localwhisper` connector never sends the name.

Without a name, for any reason above, and for an older DLL that sends no
headers, the request is exactly the configured-only request: the configured
`prompt` or `prompts`, or neither field when no vocabulary is configured. A missing name
never refuses the request; an unexpected database failure during the lookup answers
503, as other database failures do, and then no provider is called. There is
still one provider call and no retry.

The log keeps the generic recording line and never records the name or the
header values; the lookup does not use the resolver's logging path. Privacy:
the name of the NPC spoken to is sent to the chosen provider in the `prompt`
(`openai`) or `prompts` (`inworld`) field with every recording that gets one. This application does not store it;
how long the provider keeps it follows that provider's own policy. Ordinary
provider errors apply to requests with or without a name.

This change adds the `Chim\Drivers\Stt\` namespace to `composer.json`; after
updating, run `composer dump-autoload` (or `composer install`) so the classes load.

### Moving from the earlier `stt` block

An earlier local build read an `stt` block from `config/config.inc.php`. That
block is no longer read; with it alone, speech input is off. Convert it once,
by hand, through the edit API (or the UI built on it), and keep the original
`config/config.inc.php` unchanged so the conversion can be undone:

1. Create the connector from the old values. `api_badge_id` is the same badge
   number; the key itself stays in the badge and is never copied:

   ```sh
   curl -X POST http://localhost/api/v1/edit/stt-connector         -H 'Content-Type: application/json'         -d '{"driver": "openai", "label": "Speech input",
             "url": "http://127.0.0.1:8000/v1/audio/transcriptions",
             "api_badge_id": null,
             "metadata": {"model": "whisper-1", "language": "en"}}'
   ```

2. Note the `id` in the answer, and check the stored connector with
   `GET /api/v1/edit/stt-connector/{id}`.
3. Choose it, replacing the placeholder `<connector-id>` with the `id` returned
   in step 1. IDs are assigned by the database, so do not assume any fixed number:

   ```sh
   # Example only: <connector-id> is a placeholder, not a value to copy.
   curl -X PATCH http://localhost/api/v1/edit/config/stt.connector_id         -H 'Content-Type: application/json' -d '{"value": <connector-id>}'
   ```

4. Send one recording to `POST /api/v1/speech/transcribe` before removing
   anything else.

When the conversion is repeated, reuse the connector created the first time
(change it with `PATCH /api/v1/edit/stt-connector/{id}`) instead of creating
another one, and record its ID. Nothing imports the old block automatically.

### Open mic

Open mic lets the game listen without a held key. The game does the listening:
it detects speech, cuts each utterance and uploads it to `speech/transcribe`
exactly like a push-to-talk recording. The server only stores the settings and
answers them in one read.

`GET /api/v1/speech/open-mic` takes no query and answers
`{"type": "speech.open_mic", "stt_ready": bool, ...}` with every
`speech.open_mic.*` setting named after that prefix. A stored value that fails
its check is answered as its default. `stt_ready` is false while
`stt.connector_id` is 0. Health reports the capability `open_mic`; the game
keeps open mic off against a server without it.

| Setting | Default | Meaning |
| --- | --- | --- |
| `speech.open_mic.enabled` | `false` | Open mic on or off |
| `speech.open_mic.end_delay_ms` | `800` | Quiet after speech before the utterance ends (300–3000) |
| `speech.open_mic.min_speech_ms` | `400` | Shorter speech is dropped in the game (200–2000) |
| `speech.open_mic.margin_db` | empty | dB above the noise floor that counts as speech (3–30); empty is automatic |
| `speech.open_mic.npc_voice_policy` | `gate` | `gate` ignores speech while an NPC line plays; `barge_in` lets sustained speech interrupt |
| `speech.open_mic.pause_in_combat` | `false` | No listening in combat |
| `speech.open_mic.loudness_speech_mode` | `false` | Calibrated quiet or loud lines are sent as whisper or shout |
| `speech.open_mic.device_id` | `''` | Windows endpoint ID chosen in the game; empty falls back to `chim.ini`, then the Windows default |
| `speech.open_mic.noise_floor_dbfs`, `speech_level_dbfs` | empty | Written by the game's calibration |
| `speech.open_mic.max_per_minute` | `12` | Open mic transcriptions allowed per minute (1–60) |
| `speech.echo_guard` | `true` | Drop a transcript that repeats a recent NPC line |
| `speech.filler_filter` | `true` | Drop known filler text from short, near-silent recordings |

All are global only and shown under Settings > Models > Speech input. Hotkeys
stay in the game's `chim.ini`.

#### Open mic uploads and transcript checks

- **Input source.** The game sends `X-Chim-Input-Source: open_mic` with each
  open mic recording. Once the speech lock is held, such a recording is counted
  against `speech.open_mic.max_per_minute` (`OpenMicRateLimit`, a lock-guarded
  list of times in `cache/stt-open-mic.json`). Over the cap the answer is `429`
  with `"code": "open_mic_limit"`, and the provider is not called. A slot is
  used even when the provider then fails. Push-to-talk, and a missing or other
  header, are never counted. The header only chooses the cap, which protects
  the player's own provider bill; it grants nothing. A limit file that cannot
  be opened or locked lets the recording through and logs a warning.
- The two checks below apply to **open mic recordings only**; a push-to-talk
  line is one the player chose to send and is never emptied.
- **Filler filter** (`speech.filler_filter`). A transcript that is only text a
  player would not say as a line ("Thanks for watching", "Please subscribe",
  "you", "um", ...) is answered empty when the recording has less than 1 s of
  voiced audio. Short real replies such as "Thank you" or "Okay" are not on
  the list (20 ms frames at about
  -40 dBFS or louder, measured by the server). Punctuation-only text is always
  answered empty.
- **Echo guard** (`speech.echo_guard`). With a valid `X-Chim-Playthrough-Id`,
  the transcript is compared with that playthrough's NPC lines recorded in the
  last 30 s (at most 12; a line whose payload carries `input_mode` is the
  player's and is skipped). A transcript of 5 or more words found inside such
  a line as whole words, or of 3 or more words that is 80% similar to the
  whole line (`similar_text`) at 0.6 to 1.6 times its length, is answered
  empty. "I don't know" is therefore never an echo of a longer NPC line. A
  failed history read keeps the transcript. A player line sent without
  `input_mode` looks like an NPC line to this check (known limit).
- A dropped transcript answers `200 {"type": "speech.transcript", "text": "",
  "dropped": "filler"|"echo"}`. The log records the reason, the length in
  seconds and the input source, never the words. The private narrator
  transcription that shares the script is never checked or counted.
- **Named addressee.** `speech/target` answers the one candidate the line
  addresses by name, without asking any connector: the full name or a first
  name of three or more letters at the start, directly followed by punctuation
  or the end ("Lydia, wait here", "Lydia!"), or right after an opener ("Hey
  Lydia wait"). "Lydia is coming with us" or "Whiterun is lovely" are not
  addresses. No match or more
  than one falls through to `speech.target_connector_id` as before.

## 4. Limits and validation

- `api/index.php` refuses the route before any plugin reads the body when
  `Content-Length` is missing (411) or larger than `SpeechWav::MAX_BYTES`
  (413), and bounds every later read of the body (`RequestBody::limit()`). The
  `api.request` hook still runs and may replace the body; the route checks the
  size again.
- `Content-Type` must be `audio/wav` (also `audio/wave`, `audio/x-wav`), or 415.
- `SpeechWav` accepts only the canonical 44-byte layout: `RIFF` size equal to the
  body length minus 8, a 16-byte PCM `fmt ` chunk with 1 channel, 16,000 Hz,
  16 bits, then one `data` chunk that ends the body exactly. Any other chunk,
  trailing byte or mismatch is a 400. Length must be 0.3 to 15 seconds.
- A recording whose loudest sample stays below `SILENCE_PEAK` (200, about
  -44 dBFS) answers an empty text without calling the provider.
- One transcription runs at a time: the route holds a non-blocking lock on
  `cache/stt.lock`, so a second request gets 429 at once instead of queueing.
  The web server account must be able to create files in `cache/`, or read an
  existing `cache/stt.lock` (it is opened read-only when another account created
  it). The file is never truncated, changed or deleted; if it cannot be opened,
  the route answers 503.
- The provider answer is read up to 64 KiB and must be JSON with a `text`
  string (`openai`, `localwhisper`), a `transcription.transcript` string
  (`inworld`) or a `results.channels[0].alternatives[0].transcript` string
  (`deepgram`); an empty string is nothing heard, a missing one is a failure.
  The text is trimmed and cut to 1,000 characters.
- Audio and keys are never logged or stored; the log records only length and
  character count, and provider failures by status or cURL error number.
  Vocabulary terms, listener names and the listener headers are never logged;
  a refused vocabulary is logged by entry index and rule only.
- `metadata.vocabulary` is bounded before it is read further (64 entries of at
  most 256 bytes each) and then to 32 terms of 64 bytes, 512 bytes joined;
  see "Vocabulary hint" in §3.
- There is one attempt per recording; nothing is retried automatically.

## 5. Answers

| Status | When |
| --- | --- |
| 200 | `{"type":"speech.transcript","text":"..."}`; text may be empty |
| 400 | The WAV is malformed or too short |
| 411 / 413 / 415 | No `Content-Length`, too large, or not `audio/wav` |
| 429 | Another transcription is running |
| 502 | The provider failed, timed out or answered without text (details in the log) |
| 503 | Speech input is off, its connector or the database settings cannot be used, or another server failure |

## 6. Limitations

- Only OpenAI-compatible endpoints (OpenAI Whisper, Parakeet), the legacy local
  Whisper service, Inworld and Deepgram are supported; other providers need a driver.
  Translation (Whisper's `translate`) is not offered.
- What a provider does on its own side (the local Whisper service's
  translation, text transformations and saved audio; any provider's retention)
  cannot be seen or changed here.
- The DLL's upload is cancelled by closing its connection; the provider call
  already started may still finish on the server, and its answer is dropped.
  Closing the connection does not reliably abort the cURL call: PHP notices a
  closed client only when it writes, and the route deliberately has no
  `connection_aborted()` progress callback, which would not make cancellation
  reliable either. This is an accepted limit of the one-at-a-time lock: when
  the player starts a new take (which replaces the old one in the DLL) or
  retries at once, the new request may get 429 until the earlier provider call
  finishes or reaches the fixed 15 second provider limit. Nothing is
  retried automatically, on the server or in the DLL. The client half is
  described in the CHIM 4 repository's `docs/design/push-to-talk.md`, which
  links back here.
- The choice is install-wide; there is no per-profile speech provider.
