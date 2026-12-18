# LLM Drivers Plan

## 1. Purpose

The `drivers/llm` directory contains the runtime integrations used to send
requests to configured large-language-model connectors. The database table
`core_llm_connector` stores provider-specific connection and generation
settings; the driver layer turns one connector configuration into a usable
LLM request handler.

Application code must not instantiate `openrouterjson`, `openaijson`, or any
other concrete driver directly. All access goes through `LLMWrapper`.

## 2. Scope

Implemented:

- `openrouterjson` and `openaijson` drivers;
- JSON response generation for dialogue, and for any other JSON object
  defined by a custom `ResponseParser`;
- optional JSON schema submission, generated from the parser's fields;
- non-streamed `fastRequest`;
- streamed responses;
- separation between opening a request and processing its stream;
- logging of every request sent and every reply received, also in the database for analysis and replay (§13.1).

The old drivers are reference material only. Their global state, provider
special cases, legacy helper dependencies, and response hacks were not
copied. In particular, legacy `extra_parameters`, model-specific reasoning
workarounds, and provider price/ignore lists are not carried over; extra
provider parameters can be passed per request through `LLMRequest::$options`.

## 3. Directory structure

All classes use the `Chim\Drivers\Llm` namespace (PSR-4, `drivers/llm/`).

```text
drivers/llm/
├── PLAN.md
├── LLMWrapper.php              Single entry point; driver registry; loop helper
├── LLMFailover.php             Opt-in run() with one configured backup connector
├── ProviderRace.php            Turbo: which upstream providers to race, ranked by past wins
├── LLMDriverInterface.php      open / process / close / fastRequest / getName
├── LLMRequest.php              Messages, JSON mode, schema, parser, limits, options
├── LLMResponse.php             Completed reply: content, validated data, envelope
├── StreamHandle.php            Per-request state between open/process/close
├── StreamState.php             Open, Completed, Failed, Cancelled
├── StreamResult.php            What one process() step produced
├── DriverSettings.php          Normalized connector settings + resolved API key
├── ResponseParser.php          Abstract base: field definitions, validation, schema
├── Exception/
│   ├── DriverException.php                 Base class
│   ├── DriverConfigurationException.php    Unusable connector settings
│   ├── DriverRequestException.php          Network, HTTP, provider errors (has HTTP status)
│   ├── DriverTimeoutException.php          Extends DriverRequestException
│   └── ResponseParseException.php          Malformed/truncated/invalid reply (has error list)
├── Drivers/
│   ├── OpenAiJsonDriver.php        OpenAI-compatible chat completions
│   └── OpenRouterJsonDriver.php    Extends it with OpenRouter-only options
├── Http/
│   ├── HttpTransportInterface.php  Replaceable in tests
│   ├── HttpConnectionInterface.php
│   ├── HttpRequest.php             URL, headers (secret), body, limits
│   ├── CurlTransport.php
│   ├── CurlConnection.php          Non-blocking curl_multi connection
│   └── ProviderRaceConnection.php  Turbo: one stream from the first of several providers to answer
└── Response/
    ├── DialogueResponseParser.php  The dialogue schema
    ├── FieldDefinition.php         Type, required, empty, allowed values
    ├── ParserUpdate.php            Fields and fragments from one piece of text
    ├── IncrementalJsonDecoder.php  Streaming JSON object decoder
    └── SseDecoder.php              Server-sent events framing
```

Responsibilities are layered: the transport moves bytes; the driver turns
SSE frames and provider envelopes into model text; the parser turns model
text into validated fields. The parser never sees SSE or provider envelopes.

## 4. Connector configuration

`LLMWrapper::fromConnectorId(int)` loads a connector through
`LlmConnectorDAO`; `LLMWrapper::fromConnector(AbstractLlmConnector)` accepts
an entity directly (the mapped Doctrine entity is `AbstractLlmConnector`).
`AbstractLlmConnector` has read-only getters for every column.

The wrapper:

1. checks the `driver` column (case and surrounding spaces are ignored)
   against its private registry, before anything else is looked up;
2. requires a URL and a model;
3. resolves the API key through `ApiBadge::getApiKeyById()` when
   `api_badge_id` is set;
4. converts decimal columns (returned as strings) to floats and integer flag
   columns (`enforce_json`, `prefill_json`, `json_schema`, `reasoning_model`)
   to booleans, and builds `DriverSettings`;
5. rejects unusable configuration with `DriverConfigurationException` and an
   ERROR log entry.

Configuration rules:

- unknown or missing driver names are rejected; the message lists the
  supported drivers;
- a badge that is set but missing, or whose key is blank, is rejected;
- a connector without a badge gets an empty key: `openaijson` accepts that
  (local OpenAI-compatible servers), `openrouterjson` rejects it;
- the URL must be `http` or `https`.

There is no fallback to another driver or a default connector. A caller
can opt in to one configured backup connector with `LLMFailover` (§6.1);
NPC dialogue is the only caller that does.
`LlmConnector` stays free of HTTP, cURL, stream, and parser details.

## 5. Driver contract

### `open`

Builds the provider request and starts it without consuming the reply.
`CurlConnection` keeps the transfer running until the whole request body has
been sent (bounded by the connect timeout), so the provider starts
generating while the caller does other work. Returns a `StreamHandle`.

- The request body comes from the connector settings, the request, and
  `LLMRequest::$options`. Options can add parameters but never replace
  `model`, `messages`, or `stream`.
- JSON output: when the request is in JSON mode, a `json_schema`
  response format is sent if the connector has `json_schema = 1` and the
  request has a schema; otherwise `json_object` if `enforce_json = 1`;
  otherwise nothing.
- With `prefill_json = 1`, an assistant message `{` is appended and fed to
  the parser, so the model continues the object.
- Each stream gets its own clone of the request's parser, so one
  `LLMRequest` can be opened any number of times.
- The request (connector, URL, headers without `Authorization`, and body) is
  logged at DEBUG level.

### `process`

Reads what has arrived (waiting at most `processWaitSeconds`, default
0.05s), turns provider events into text, feeds the parser, and returns a
`StreamResult`. It can be called long after `open`.

Time limits are checked after reading, so data that arrived while the caller
was busy is still used instead of causing a false timeout.

On any failure the stream is marked `Failed`, the connection is released,
the reply is logged, and a typed exception is thrown. Calling `process` on a
finished stream returns an empty result.

### `close`

Releases the connection; safe in any state and any number of times. A
stream that is still open becomes `Cancelled` (and is logged as such);
completed or failed streams keep their state.

### `fastRequest`

Opens the request with streaming switched off, processes it to the end, and
always closes it. It uses the same request building, authentication, time
limits, error handling, redaction, and logging as streamed requests. A
parser is used only when the request includes one. Returns `LLMResponse`;
a cancelled fast request throws `DriverRequestException`.

## 6. `LLMWrapper`

The only public entry point. It exposes `open`, `process`, `close`,
`fastRequest`, `getDriverName`, and the loop helper `run`.

```php
$wrapper = LLMWrapper::fromConnectorId(0);
$stream = $wrapper->open(LLMRequest::forDialogue($messages, new DialogueResponseParser()));

// Other work may happen here.

while (!$stream->isComplete()) {
    $result = $wrapper->process($stream);
    $result->fields;                  // fields that became complete in this step
    $result->getFragment('message');  // new message text, for TTS
}

$wrapper->close($stream);
$response = $stream->getResponse();   // validated LLMResponse, or null if cancelled
```

`run(LLMRequest $request, callable $onUpdate): ?LLMResponse` opens, processes
until complete, and calls the callback for every step that produced
something. Returning `false` from the callback cancels the request. The
connection is released in a `finally` block. It returns the validated reply,
or `null` when cancelled.

The driver registry is a private constant mapping driver names to classes:

```php
private const DRIVERS = [
    'openaijson' => OpenAiJsonDriver::class,
    'openrouterjson' => OpenRouterJsonDriver::class,
];
```

`fromConnector()` takes an optional `HttpTransportInterface`; it is replaced
only in tests.

### 6.1 `LLMFailover` (opt-in backup connector)

`LLMWrapper::run()` and every existing caller are unchanged. A caller that
wants one backup connector uses `LLMFailover` instead:

```php
$failover = LLMFailover::forDialogue($connectorId, $backupConnectorId, $recorder, $firstTextSeconds);
$response = $failover->run($request, function (int $attempt, Closure $commit) use (/* &$state */): callable {
    // Reset everything a previous attempt built up: received fields, held text, line splitter.
    return function (StreamResult $update) use ($commit /* , &$state */): ?bool {
        // ... build lines ...
        $commit();          // right before the first line, action or other effect leaves the server
        // ... deliver ...
        return null;
    };
});
$failover->usedBackup();    // true when the returned reply came from the backup
```

- `forDialogue()` checks the primary connector exactly as
  `LLMWrapper::forDialogue()` does. A null, `0`, or identical backup ID
  switches the backup off, and `run()` then behaves like `LLMWrapper::run()`.
  The backup wrapper is created (and its settings checked) only when it is
  needed, then kept for later runs. A backup whose settings are unusable is
  logged and the primary failure is reported.
- The backup is tried once, only after a provider failure: the provider
  could not be reached, a timeout, an HTTP error of any status, a provider
  error, or a reply that is not valid (`DriverRequestException`,
  `DriverTimeoutException`, `ResponseParseException` from a failed stream).
  Not retried: configuration errors, a request body that cannot be encoded,
  request recorder errors, and anything the update callback throws, even a
  `DriverException`.
- Nothing is retried after the caller called `$commit`; the failure is
  thrown as it is. Each attempt starts from the unchanged request with a
  fresh stream and its own parser copy, and `$startAttempt` is called again,
  so the caller's streaming state starts empty and lines keep their order.
- `totalTimeout` is one budget for both attempts, measured with
  `hrtime()`. Each attempt's connect, read and total limits are shortened
  with `LLMRequest::withTimeLimit()` to what is left, however small. Once
  the budget is spent the backup is neither created nor opened, and the
  primary failure is reported.
- `cancelWhen` is checked before each attempt opens, between the attempts,
  and during both. Cancellation and the time left are checked again right
  before each attempt opens, after `$startAttempt` and the backup creation
  ran. A cancelled run returns `null` and never opens the backup.
- `usedBackup()` is true only when `run()` returned a reply from the backup.
- `LLMFailover` log lines carry fixed details only (event, reason, exception
  type, reason category, HTTP status, driver names, seconds left), never an
  exception message, because providers may echo private prompt text there.
- Each attempt is a separate entry in the request log.
- First-text deadline: with a backup, the first attempt is abandoned when it
  has sent no reply text (`StreamHandle::getSecondsToFirstText()`, or any
  update for a driver that never notes its first text) within
  `$firstTextSeconds`. `LLMWrapper::abandon()` logs it as a failed request
  with `FirstTextTimeoutException` (a `DriverTimeoutException`) and closes the
  connection before the backup opens, so nothing the slow attempt sends later
  is read. Nothing can be committed before text arrives, so this always falls
  through to the backup. The backup attempt has no first-text deadline. 0
  switches the deadline off; it never applies without a backup.
- Ordering by health: while `ConnectorHealth::isFailing()` reports the
  primary's newest two finished requests of the last two minutes as failures,
  a usable backup is asked first and the primary second. `usedBackup()` still
  means "the reply came from the configured backup".

### 6.2 Connector health (`ConnectorHealth`)

Health is read from `core_llm_request_log`, which every request already
writes; nothing polls a provider and nothing else is stored.

- `summaries(ids)`: per connector, the newest 20 finished requests of the last
  24 hours, cancelled ones left out. States: `ok`, `degraded` (some failures),
  `down` (the newest two failed), `unknown` (none). Also counts, newest success
  and failure times, the newest failure as a fixed category
  (`slow_first_text`, `timeout`, `configuration`, `invalid_reply`, `auth`,
  `rate_limited`, `http_error`, `unreachable`), and the median first-text time.
- `isFailing(id)`: the cheap check dialogue routing uses (two rows at most,
  bounded by the `created_at` index).
- A log that cannot be read gives `unknown` and never stops a request.
- `GET /api/v1/connectors/test` adds `health` to each chat route and to one
  connector's availability; the Test Global Connectors dialog and the LLM
  connector Test tab show it.

### 6.3 Dialogue fallback order (decision D1)

For an NPC's own answer (not observations, books, book summaries or action
readings), the backup is the first of:

1. the NPC profile's own fallback connector (#425), while that profile
   supplies the primary model;
2. the Global `llm.dialogue_fallback_connector_id`.

A backup equal to the primary is ignored. There is one backup attempt, not a
chain: the request's 180-second budget is shared, and a third connector would
mostly add waiting. `llm.dialogue_first_text_seconds` (Global, default 15,
0 = off) is the first-text deadline. The two-step action resolution fallback
(`llm.action_fallback_connector_id`, #567/#607) is a separate route and is
unchanged.

### 6.4 Turbo (provider race)

The connector's `turbo` column (0/1) races a streamed request across up to
three upstream providers of the same model and keeps the first that sends
reply text. It needs a service that serves one model through several providers
and lets a request pin one: OpenRouter's chat endpoint (`openrouterjson`) and
NanoGPT (any driver on a `nano-gpt.com` host). Everywhere else, for
non-streamed requests, model variants such as `:nitro`, and requests whose
options set their own `provider`, the request is sent as usual.

- `ProviderRace` reads the providers that serve the model (OpenRouter
  `/models/{model}/endpoints`, NanoGPT `/api/models/{model}/providers`) into
  a file cache in the system temp directory for 6 hours (15 minutes after a
  failed fetch, with a 2-second limit). Down or unavailable providers, flex
  and batch tiers, and 4-bit providers (unless nothing else serves the model)
  are left out.
- Candidates are ranked by their share of this connector's races won in the
  last 7 days (newest 60 races, read from the `turbo` report in
  `core_llm_request_log.response_envelope`), with a neutral start for
  providers that have not raced. The connector's own provider always races.
  Fewer than two candidates means no race.
- Each leg is the same body with `provider` pinned and fallbacks off
  (OpenRouter `order`, NanoGPT `only`). Legs start without waiting for their
  upload (`HttpRequest::$sendBeforeReturning = false`) so they connect at the
  same time.
- `ProviderRaceConnection` moves all legs forward together in 2 ms steps. The
  first leg whose stream carries a non-empty `delta.content` wins; the others
  are closed at once and the winner's earlier bytes are delivered first, so
  the driver, `LLMFailover` and every caller see one ordinary stream. A leg
  that ends without text drops out; when all do, the last one is delivered so
  its failure is reported normally.
- The envelope's `turbo.providers` lists each leg as `won` (with
  `first_text_ms`), `lost`, `failed` or `stopped` (request cancelled first).
  Losing legs are usually not billed when closed before they answer, but some
  providers bill the prompt anyway; on NanoGPT, choosing a provider bills
  pay-as-you-go outside a subscription.
- Migration `Version20261229090000` adds the column and turns Turbo on for
  the OpenRouter chat connectors present at that point; new OpenRouter
  connectors created from the service tile start with it on.

## 7. Request and response models

### `LLMRequest`

| Property | Default | Meaning |
|---|---|---|
| `messages` | required | `role` (system, user, assistant) and `content`; validated |
| `stream` | `true` | Stream the reply |
| `jsonMode` | `false` | Ask for JSON output |
| `jsonSchema` | `null` | Provider `json_schema` object (`name`, `strict`, `schema`) |
| `responseParser` | `null` | Defines and validates the expected object |
| `connectTimeout` | 5.0 s | Connection limit |
| `readTimeout` | 30.0 s | Longest time without new data |
| `totalTimeout` | 60.0 s | Limit for the whole request |
| `maxResponseBytes` | 1 MiB | Reply size limit, enforced before buffering |
| `processWaitSeconds` | 0.05 s | Longest wait inside one `process()` call |
| `cancelWhen` | `null` | Closure checked on each step; `true` cancels |
| `options` | `[]` | Extra provider parameters, such as `seed` |

Shortcuts: `LLMRequest::forDialogue($messages, $parser)` (streamed, JSON
mode, schema taken from the parser) and `LLMRequest::forText($messages)`
(non-streamed plain text). `withStreaming(bool)` returns a copy;
`withTimeLimit(float)` returns a copy whose limits are no longer than the
given seconds.

### `StreamResult`

`state`, `httpStatus`, `rawData` (bytes received this step), `text` (model
text received this step), `fields` (validated fields completed this step),
`fragments` (new text of streamed fields), `envelope` (provider details so
far), and `response` (set once completed). Helpers: `isComplete()`,
`isCancelled()`, `hasUpdates()`, `getFragment($name)`.

### `LLMResponse`

- `content`: the full model text;
- `data`: the validated fields, or `null` without a parser. It holds only
  defined fields that the model returned, so a missing optional field is
  absent rather than empty;
- `envelope`: for streams the id, model, finish reason, and usage; for
  non-streamed replies the complete provider body without the reply text.

Helpers: `hasField()`, `getField()`, `getFinishReason()`, `getUsage()`.

Validation errors are not stored in result objects; they are thrown as
`ResponseParseException`, whose `getErrors()` lists each problem.

## 8. Response parsing

`ResponseParser` is an abstract class. A subclass defines:

- `getFieldDefinitions()`: field name → `FieldDefinition`;
- `getSchemaName()`: the schema name sent to providers;
- `getStreamedFields()` (optional): text fields reported piece by piece.

The base class decodes incrementally, validates each field as soon as it
completes, checks required fields when the reply ends, and builds the JSON
schema from the same definitions (`strict: false`, so optional fields stay
optional; `additionalProperties: false`). Fields not in the definitions are
ignored and never reported. Replacing the parser needs no transport changes.

### `FieldDefinition`

- `type`: a JSON schema type: `string`, `integer`, `number`, `boolean`,
  `array`, or `object`. Unknown types (such as `float`) are rejected when the
  definition is created, instead of being sent to the provider, which would
  fail with an unclear HTTP 400;
- `required`, `description`, `allowEmpty`;
- `allowedValues`: an allow-list for string fields, sent as a schema `enum`.
  An empty string stays allowed when `allowEmpty` is true.

Shortcuts: `FieldDefinition::requiredString($description, $allowEmpty)` and
`FieldDefinition::optionalString($description, $allowedValues)`.

### Dialogue schema

`DialogueResponseParser` (schema name `dialogue_response`, streams
`message`):

```json
{
  "character": "Xana",
  "listener": "Varek",
  "emotion": "aroused",
  "emotion_intensity": "strong",
  "message": "Dialogue text",
  "gesture": "",
  "action": "talk",
  "mode": "",
  "action_target": "",
  "action_item": "",
  "lang": "en"
}
```

| Field | Rule |
|---|---|
| `character`, `message` | required, non-empty string |
| `listener`, `emotion`, `emotion_intensity` | required string, may be empty |
| `gesture` | optional; one of `point_hand`, `applause`, `hands_up`, or empty |
| `action`, `mode`, `action_target`, `action_item`, `lang` | optional string; empty means "none" |

`DialogueResponseParser::SPEECH_FIELDS` lists the five speech fields.

### Custom objects

Any other JSON object needs only a parser; drivers do not change. For
example, a trade record:

```php
$parser = new class extends ResponseParser {
    public function getFieldDefinitions(): array
    {
        return [
            'source_character' => FieldDefinition::requiredString('Character who sells the item.'),
            'target_character' => FieldDefinition::requiredString('Character who buys the item.'),
            'item' => FieldDefinition::requiredString('Name of the item being sold.'),
            'qty' => new FieldDefinition('integer', true, 'Number of items sold.'),
            'total_price' => new FieldDefinition('number', true, 'Total price in gold'),
        ];
    }

    public function getSchemaName(): string
    {
        return 'transaction';
    }
};

$request = new LLMRequest(
    messages: $messages,
    jsonMode: true,
    jsonSchema: $parser->getJsonSchema(),
    responseParser: $parser,
);
$response = LLMWrapper::fromConnectorId(0)->fastRequest($request);
```

The parser checks types and allowed values, not meaning: if exact in-game
names matter, give them to the model in the prompt or use `allowedValues`.

## 9. Incremental JSON parsing

`IncrementalJsonDecoder` reads one top-level JSON object that can be split
anywhere, including inside escape sequences, surrogate pairs, and multibyte
UTF-8 characters.

- It tracks object structure, strings, escapes, and nested arrays/objects.
- A top-level field is reported only when its value has closed. Nested
  values and scalars are decoded whole with `json_decode()`, so they are
  validated exactly as `json_decode()` would validate them.
- Top-level string values are also reported as decoded fragments while they
  arrive. Unfinished escapes, unpaired surrogates, and partial UTF-8
  characters stay buffered. The fragments joined together equal the final
  value.
- A Markdown code block (```` ```json ```` … ```` ``` ````) around the object
  is accepted; any other text before or after it is rejected.
- Duplicate field names, trailing commas, mismatched brackets, invalid
  literals or escapes, raw control characters, empty replies, and truncated
  replies are reported as `ResponseParseException`, with the byte position.

`SseDecoder` handles SSE framing: it splits events across reads, accepts
LF and CRLF line endings, joins multi-line `data:` fields, and ignores
comment keep-alives (such as `: OPENROUTER PROCESSING`) and the
`event`/`id`/`retry` fields. The driver handles the `[DONE]` sentinel.

Sentence boundaries belong to the later speech/output layer; the parser only
exposes text.

## 10. Stream processing

- A stream finishes when the provider sends `[DONE]`. A stream that closes
  without `[DONE]` is accepted only if a `finish_reason` was received;
  otherwise it is reported as incomplete.
- When the provider finishes, the parser performs final validation before
  the stream is marked `Completed`. If the reply was cut off with
  `finish_reason = length`, the error says the `max_tokens` limit was
  reached.
- Cancellation, through `cancelWhen`, a `run()` callback returning `false`,
  or `close()`, releases the connection immediately.

## 11. Provider adapters

### OpenAI-compatible driver

`OpenAiJsonDriver` sends `model`, `messages`, `stream`, `max_tokens`,
`temperature`, `top_p`, `presence_penalty`, `frequency_penalty`, and
`response_format` (unset values are left out), with `Content-Type`,
`Accept` (`text/event-stream` or `application/json`), and `Authorization:
Bearer <key>` when there is a key. It reads `choices[0].delta.content` from
SSE events, keeps id/model/finish_reason/usage in the envelope, ignores
reasoning deltas, and reports error envelopes both in HTTP error bodies and
mid-stream.

### OpenRouter driver

`OpenRouterJsonDriver` extends the OpenAI driver and adds only
OpenRouter-specific options:

- `top_k`, `min_p`, `top_a`, `repetition_penalty` when set;
- `provider: {order: [<provider column>]}` when `provider` is set (for
  example `deepinfra/fp8`);
- `reasoning` from `metadata.reasoning`, an object with any of `enabled`
  (bool), `effort` (`none`, `minimal`, `low`, `medium`, `high`, `xhigh`),
  `max_tokens` (whole number of at least 1), `exclude` (bool) and `mode`
  (`standard` or `pro`). Only the keys set are sent. OpenRouter takes either
  `effort` or `max_tokens`, so `max_tokens` wins when both are set; with
  `enabled: false` only `enabled` and `exclude` are sent. `reasoning_model = 1`
  adds `exclude: true` when `metadata.reasoning` does not set `exclude`. Any
  other key or value is a configuration error when the driver is created. The
  connector editor's collapsed "Reasoning (OpenRouter)" section, shown only
  for the OpenRouter service, writes this object;
- `safety_settings` with `BLOCK_NONE` for Google/Gemini models when
  `metadata.block_none` is `true`;
- `usage: {include: true}`;
- the `X-Title: CHIM Evolution` header;
- a required API key.

Request options take priority over these defaults.

### OpenAI-compatible services

Groq, Google Gemini (its `v1beta/openai/chat/completions` endpoint),
KoboldCpp (`:5001/v1/chat/completions`) and llama.cpp's `llama-server`
(`:8080/v1/chat/completions`) use `openaijson`. The connector editor offers
each as a service tile that fills the endpoint; no driver code is specific
to them.

The `driver` column
selects the adapter; `provider`, `service`, and `metadata` only configure
the request and never select classes.

## 12. Error handling and security

- Typed exceptions cover configuration (`DriverConfigurationException`),
  network, HTTP and provider errors (`DriverRequestException`, with
  `getHttpStatus()`), timeouts (`DriverTimeoutException`), and malformed or
  invalid replies (`ResponseParseException`, with `getErrors()`). Nothing
  returns a success-shaped result on failure.
- Provider error text: the driver reads `error.message` (or a string
  `error`). Routers like OpenRouter often send a generic message ("Provider
  returned error") and put the upstream provider's explanation in
  `error.metadata.raw`, as JSON or plain text. That explanation is added
  in brackets with `provider_name`, for example
  `Provider returned error (Google AI Studio: Invalid value ...)`.
  Error detail is limited to 600 characters.
- Secrets:
  - `DriverSettings` and `HttpRequest` store the API key and headers inside
    `SensitiveParameterValue`, so `var_dump`, `print_r`, `var_export`,
    `json_encode`, and serialization cannot reveal them; constructor
    parameters are marked `#[SensitiveParameter]` for stack traces;
  - the API key is replaced with `[redacted]` in every error message and in
    logged raw bodies, also when a provider echoes it back;
  - request logs leave out the `Authorization` header, and an `x-api-key`
    header if a provider sends one.
- Limits: connect timeout and total timeout (also enforced by cURL), idle
  read timeout (enforced by the driver after each read), and a reply size
  limit that aborts the transfer before the data is buffered.
- Only `http` and `https` URLs are accepted; redirects are not followed.
- Provider content is untrusted: the driver layer never executes actions or
  interprets fields beyond type and allow-list validation.

## 13. Logging

Logging uses `Chim\Lib\Logger` (classifier `LLMDriver` for drivers,
`LLMWrapper` for the wrapper), which sends entries to the configured PHP error log.

- **Request sent** (DEBUG, in `open`): connector, URL, headers without
  `Authorization`, and the full JSON body.
- **Reply received** (once per request, when it ends): connector, final
  state, HTTP status, the error message (up to 600 characters), and excerpts
  (up to 1,200 characters each) of the model's text and the envelope. When
  there is no model text, as with HTTP errors, an excerpt of the redacted raw
  body is logged instead. The full reply stays in the request log (13.1).
  Completed and cancelled requests log at DEBUG, failed ones at ERROR.
- **Wrapper**: connector loading (DEBUG), API key resolution (DEBUG), and
  rejected configuration (ERROR).

The PHP entry includes the calling file and line. Existing per-caller log files remain on disk as historical evidence. Running the test suite also writes entries.

### 13.1 Request log (database)

Every request sent through `LLMWrapper` is stored in `core_llm_request_log`
(entity `AbstractLlmRequestLog`, DAO `LlmRequestLogDAO`, system class
`LlmRequestLog`, migration `Version20261030100000`), so it can be analysed and
replayed later. `LLMWrapper` calls a `LlmRequestRecorder`; the default,
`DatabaseLlmRequestRecorder`, writes the row when the request is sent
(`running`) and completes it when it ends (`completed`, `failed` or
`cancelled`). A storage error is logged and never breaks the request.
Every request is recorded, without exception: no application path uses
`NullLlmRequestRecorder` (it remains for tests), a dialogue reply that may
hold a private thought is stored whole, and `DecisionModelDriver` records each
decision request itself with purpose `decision`, its body as sent (the API
key travels in a header and is not stored) and the reply or the error.
`omit_payload_logs` affects only the drivers' file payload logs.

| Column(s) | Content |
|---|---|
| `purpose`, `correlation_id` | Labels from `LLMRequest::$meta` (`purpose`, `request_id`); `LLMRequest::withMeta()` adds them. The dialogue endpoint sends `dialogue` and the DLL request id. |
| `replay_of_id` | The entry a replay repeated (`meta.replay_of`). |
| `connector_id`, `driver`, `model`, `connector_settings` | The connector and its settings at that time, without the API key. |
| `request` | Replayable definition: messages, stream, JSON mode and schema, parser class, timeouts, size limit, options. |
| `request_body` | The exact body sent to the provider (never the API key). |
| `http_status`, `response_content`, `response_data`, `response_envelope`, `finish_reason` | The result. With no model text, `response_envelope.raw_body` keeps the start of the provider's body. |
| `usage`, `prompt_tokens`, `completion_tokens`, `total_tokens`, `cost` | Usage as reported by the provider; `cost` is `usage.cost` (OpenRouter). |
| `created_at`, `finished_at`, `duration_ms`, `error_class`, `error_message` | Timing and failure. |

`LlmRequestReplayer` rebuilds a stored request and sends it again through
`LLMWrapper::fromConnectorId()` (the original connector, or another one), so
the replay is logged as a new entry with `replay_of_id`. It uses the
connector's settings as they are now; it reports whether the new request body
equals the original one. A parser that needs constructor arguments is left
out, with a warning.

```text
php bin/llm-request.php list [--limit=20] [--purpose=dialogue] [--request-id=ID]
php bin/llm-request.php show 58 [--json]
php bin/llm-request.php replay 58 [--connector=N]
```

`replay()` also takes a function that builds the wrapper with a given
recorder; `ReplyReview` passes one using `LLMWrapper::forDialogue()` for the
AI Responses comparison, and tests pass one over a fake transport. The replay
records through `CapturingLlmRequestRecorder`, so it returns exactly the log
entry it wrote. Every replay sets `omit_payload_logs`, because whether the
original prompt was private is not stored. A replay only writes its log entry;
it is never queued for the game.

Entries are not deleted automatically; prune old rows when the table grows.
Pruning a row also removes its rating in `core_reply_rating`.

## 14. Testing

Run `vendor/bin/phpunit` (configuration in `phpunit.xml`, tests in
`tests/Llm/`). No real provider is contacted.

| Test file | Covers |
|---|---|
| `IncrementalJsonDecoderTest` | every split position of a fixture, byte-by-byte streaming, escapes, Unicode, surrogate pairs, nesting, code blocks, malformed/empty/truncated JSON |
| `SseDecoderTest` | fragmented frames, CRLF, keep-alives, multi-line events, unterminated last event |
| `DialogueResponseParserTest` | early speech fields, optional and unknown fields, required fields, wrong types, empty message, parser cloning, schema |
| `OpenAiJsonDriverTest` | lifecycle, network fragmentation, OpenAI vs OpenRouter request differences, protected options, fast request, HTTP and upstream errors, mid-stream errors, incomplete streams, invalid model output, timeouts, data after a pause, cancellation, prefill, missing key, secret redaction |
| `LLMWrapperTest` | driver selection, API badge lookup (in-memory SQLite), invalid connectors, empty badge key, `run()` updates, cancellation and cleanup, request reuse |
| `LlmRequestLogTest` | database log: streamed, fast, failed and cancelled requests, no API key stored, request rebuild (in-memory SQLite) |
| `CurlTransportTest` | real HTTP through cURL against a local PHP built-in server: streaming, fast request, 401 with echoed key, size limit, idle timeout |

Helpers live in `tests/Llm/Support/` (`FakeTransport`, `FakeConnection`,
`TestLlmConnector`); fixtures in `tests/Llm/fixtures/` (`dialogue.json`,
`openrouter-dialogue.sse`, `stream-server.php`).

Manual examples that call a real provider through connector #0:

- `php tests/llm-request-example.php`: streamed dialogue, printing the
  message as it arrives;
- `php tests/llm-transaction-example.php`: non-streamed custom JSON object
  (a trade between two characters).

## 15. Implementation status

1. Typed request/result objects and exception classes — done.
2. Driver interface and stream handle — done.
3. `ResponseParser` and incremental JSON decoding with fixtures — done.
4. OpenAI-compatible transport — done.
5. OpenRouter adapter — done.
6. `LLMWrapper` and its driver registry — done.
7. `LLMWrapper` connected to `LlmConnector` and `ApiBadge` — done.
8. Integration tests using mocked HTTP streams — done.
9. Integration with dialogue generation and TTS output — pending; neither
   component exists yet. Dialogue code should use
   `LLMRequest::forDialogue()` and pass `StreamResult::getFragment('message')`
   to speech output.

Open points:

- the dialogue `gesture` allow-list is a first set and will grow;
- the parser has no tests yet for `allowedValues`;
- the wrapper's DEBUG log of the API key shows its first and last four
  characters; logging only the badge id would be safer if logs are shared;
- tests use the configured PHP error log; a test bootstrap could lower the log level.
