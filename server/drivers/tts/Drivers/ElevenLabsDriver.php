<?php

/**
 * Produces speech with the ElevenLabs API (POST /v1/text-to-speech/{voice_id}, model eleven_multilingual_v2 by default).
 *
 * ElevenLabs is a remote, authenticated provider: the connector's API badge
 * holds the key, sent only in the xi-api-key header over HTTPS. The voice ID is
 * one encoded segment of the URL path, and the query asks for output_format
 * pcm_24000, raw mono 24 kHz signed 16-bit little-endian PCM with no header.
 * The samples are streamed into the job file behind a placeholder WAV header,
 * which is replaced by the real one once the length is known; the finished file
 * is then checked before it is published. Compressed or wrapped audio, such as
 * MP3 or WAV, is refused rather than renamed or converted.
 *
 * One request may tune its own speech through the request option "elevenlabs"
 * (see readRequestOverrides()): another model, the voice settings, Eleven v3
 * audio tags and a language. Without it the request body is exactly the
 * connector's, so earlier callers send, and cache, the same bytes as before.
 *
 * The driver never creates, clones, lists or changes voices on the account.
 */
declare(strict_types=1);

namespace Chevo\Drivers\Tts\Drivers;

use Chevo\Drivers\Tts\Audio\PcmWavValidator;
use Chevo\Drivers\Tts\Exception\TTSConfigurationException;
use Chevo\Drivers\Tts\Exception\TTSRequestException;
use Chevo\Drivers\Tts\Exception\TTSUnsupportedOperationException;
use Chevo\Drivers\Tts\Http\TTSHttpRequest;
use Chevo\Drivers\Tts\Http\TTSHttpTransportInterface;
use Chevo\Drivers\Tts\Storage\AudioCacheInterface;
use Chevo\Drivers\Tts\TTSDriverSettings;
use Chevo\Drivers\Tts\TTSJob;
use Chevo\Drivers\Tts\TTSRequest;
use UnexpectedValueException;

final class ElevenLabsDriver extends AbstractHttpTtsDriver
{
    public const DEFAULT_URL = 'https://api.elevenlabs.io';

    private const SPEECH_PATH = '/v1/text-to-speech/';
    // The default model takes no language_code: it reads the language from the text, so none is sent with it.
    private const MODEL_ID = 'eleven_multilingual_v2';
    // Eleven v3 reads audio tags such as "[whispers]" and has no speed or speaker boost setting.
    private const V3_MODEL_ID = 'eleven_v3';
    // Models ElevenLabs documents as accepting language_code; it is left out for every other model.
    private const LANGUAGE_CODE_MODELS = ['eleven_v3', 'eleven_flash_v2_5', 'eleven_turbo_v2_5'];
    // A request may name another ElevenLabs model; only this shape is sent, the account decides if it exists.
    private const MODEL_ID_PATTERN = '/^eleven_[a-z0-9_]{1,56}$/';
    // The request option holding this driver's per-request settings, and the only names it may hold.
    private const REQUEST_OPTION = 'elevenlabs';
    private const REQUEST_OVERRIDE_NAMES = [
        'model_id', 'speed', 'stability', 'similarity_boost', 'style', 'use_speaker_boost', 'v3_audio_tags', 'language_code',
    ];
    // Audio tags are one or more bracketed words, such as "[whispers] [sad]", and stay short.
    private const AUDIO_TAGS_PATTERN = '/^\[[^\[\]\x00-\x1f\x7f]{1,40}\](?:\s*\[[^\[\]\x00-\x1f\x7f]{1,40}\])*$/u';
    private const MAX_AUDIO_TAGS_BYTES = 200;
    private const OUTPUT_FORMAT = 'pcm_24000';
    private const SAMPLE_RATE = 24000;
    // A canonical mono 16-bit PCM header: RIFF, "fmt " of 16 bytes, then "data".
    private const WAV_HEADER_BYTES = 44;
    // ElevenLabs voice IDs are opaque; this only bounds what is sent and logged.
    private const MAX_VOICE_ID_BYTES = 128;
    // The range ElevenLabs accepts for voice_settings.speed.
    private const MIN_SPEED = 0.7;
    private const MAX_SPEED = 1.2;
    // voice_settings numbers read from the connector metadata, each from 0 to 1.
    private const UNIT_SETTINGS = ['stability', 'similarity_boost', 'style'];
    // Signatures of encoded or wrapped audio, which raw PCM from this endpoint never starts with in practice.
    private const ENCODED_SIGNATURES = ['RIFF' => 'WAV', 'ID3' => 'MP3', 'OggS' => 'Ogg', 'fLaC' => 'FLAC'];
    // Audio media types that name an encoding or a container rather than raw PCM.
    private const ENCODED_MEDIA_TYPES = [
        'audio/mpeg', 'audio/mp3', 'audio/mpeg3', 'audio/x-mpeg', 'audio/wav', 'audio/x-wav', 'audio/wave',
        'audio/vnd.wave', 'audio/ogg', 'audio/opus', 'audio/flac', 'audio/x-flac', 'audio/aac', 'audio/mp4',
        'audio/webm', 'audio/basic', 'audio/x-mulaw', 'audio/mulaw', 'audio/alaw', 'audio/x-alaw',
    ];

    private readonly string $baseUrl;
    /** @var array<string, string> Imported CHIM voice names, in lower case, to ElevenLabs voice IDs. */
    private readonly array $voiceAliases;
    /** @var array<string, float|bool> The voice_settings from the connector metadata, without speed. */
    private readonly array $voiceSettings;

    /**
     * Creates the driver and reads the voice settings and the optional imported voice names.
     *
     * @throws TTSConfigurationException When the URL, the API key, the metadata or the imported voice map is unusable.
     */
    public function __construct(
        TTSDriverSettings $settings,
        TTSHttpTransportInterface $transport,
        AudioCacheInterface $audioCache,
    ) {
        parent::__construct($settings, $transport, $audioCache);

        $this->baseUrl = preg_replace('#/v1/text-to-speech$#', '', rtrim($settings->url, '/'));
        $this->voiceSettings = $this->readVoiceSettings();
        $this->voiceAliases = ImportedVoiceMap::read(
            $settings,
            fn (string $voiceId) => $this->checkVoiceId($voiceId, ' in imported_chim_voice_compat.voice_map', TTSConfigurationException::class)
        );
    }

    /**
     * Returns the driver name stored in core_tts_connector.driver.
     */
    public function getName(): string
    {
        return 'elevenlabs';
    }

    /**
     * Describes ElevenLabs as used here: no language list, no emotion, no sounds, no prompt, no cloning.
     *
     * The default model reads the language from the text, so no list of
     * languages is claimed; only a request option may name one for other models. Voices live on the ElevenLabs account, so no voice sample is sent.
     */
    public function getCapabilities(): array
    {
        return [
            'languages' => [],
            'supports_emotion' => false,
            'supports_non_verbal_sounds' => false,
            'prompt' => false,
            'cloning' => 'none',
            'voice_samples' => false,
        ];
    }

    /**
     * Returns no tags: this driver sends plain text only.
     */
    public function getNonVerbalTags(): array
    {
        return [];
    }

    /**
     * Rejects cloning: voices are created on the ElevenLabs account, not through this driver.
     */
    public function cloneVoice(string $voiceId, string $audio, ?string $text = null): string
    {
        throw new TTSUnsupportedOperationException('The elevenlabs driver cannot clone voices; create them on the ElevenLabs account.');
    }

    /**
     * Rejects voice listing, which this driver does not use.
     */
    public function listVoices(): array
    {
        throw new TTSUnsupportedOperationException('The elevenlabs driver cannot list voices.');
    }

    /**
     * Returns the ElevenLabs voice ID for a requested voice.
     *
     * A connector imported from CHIM may map game voice names to ElevenLabs
     * voice IDs under imported_chim_voice_compat.voice_map, looked up without
     * regard to case. Any other voice is taken as an ElevenLabs voice ID, unchanged.
     */
    public function resolveVoiceId(string $voiceId): string
    {
        $voiceId = trim($voiceId);

        return $this->voiceAliases[strtolower($voiceId)] ?? $voiceId;
    }

    /**
     * Tells whether imported_chim_voice_compat.voice_map names the game voice, an identity mapping included.
     */
    public function speaksGameVoice(string $voiceId, ?string $cachedSamplePath): bool
    {
        return isset($this->voiceAliases[strtolower(trim($voiceId))]);
    }

    /**
     * Requires an API key and a plain HTTPS URL.
     *
     * The URL may not carry a user name, password, query or fragment, so the
     * key travels only in the xi-api-key header and nothing secret can sit in
     * the address that is logged or hashed.
     */
    protected function validateSettings(): void
    {
        parent::validateSettings();

        $describe = $this->settings->describe();
        if ($this->settings->getApiKey() === '') {
            throw new TTSConfigurationException("{$describe} needs an API badge with the ElevenLabs API key.");
        }

        $parts = parse_url($this->settings->url);
        if (!is_array($parts) || strtolower((string) ($parts['scheme'] ?? '')) !== 'https') {
            throw new TTSConfigurationException("{$describe} needs an https URL, such as " . self::DEFAULT_URL . '.');
        }
        foreach (['user', 'pass', 'query', 'fragment'] as $part) {
            if (array_key_exists($part, $parts)) {
                throw new TTSConfigurationException("{$describe} needs a URL without a user name, password, query or fragment.");
            }
        }
    }

    /**
     * Returns no settings: the output format is fixed, and only a request may choose another model.
     */
    protected function getConfigurableOptions(): array
    {
        return [];
    }

    /**
     * Adds the value of output_format to the cache key, since another format is other audio.
     */
    protected function listCacheIdentityQueryNames(): array
    {
        return ['output_format'];
    }

    /**
     * Builds the request: the voice ID in the path, output_format in the query, and text, model and voice settings.
     *
     * The speed is the request option's, else the request's, else the
     * connector metadata "speed"; it is left out when none is set, and refused
     * outside 0.7 to 1.2. Request options replace the connector's voice
     * settings one by one. Eleven v3 gets no speed or speaker boost and may
     * have audio tags put before the text. language_code is sent only when the
     * request option names it and the model accepts it; the request language
     * is not used. The transport may receive the size limit less the WAV
     * header, so the finished file stays within it.
     */
    protected function buildSpeechRequest(TTSRequest $request): TTSHttpRequest
    {
        $voiceId = $this->resolveVoiceId($request->voiceId);
        if ($voiceId === '') {
            throw new TTSRequestException("{$this->settings->describe()} needs an ElevenLabs voice ID for every request.");
        }
        $this->checkVoiceId($voiceId, '');

        $maxPcmBytes = $request->maxResponseBytes - self::WAV_HEADER_BYTES;
        if ($maxPcmBytes < 2) {
            throw new TTSRequestException("{$this->settings->describe()} needs a response size limit above " . self::WAV_HEADER_BYTES . ' bytes.');
        }

        $overrides = $this->readRequestOverrides($request);
        $modelId = $overrides['model_id'] ?? self::MODEL_ID;
        $isV3 = $modelId === self::V3_MODEL_ID;

        $voiceSettings = array_replace(
            $this->voiceSettings,
            array_intersect_key($overrides, array_flip([...self::UNIT_SETTINGS, 'use_speaker_boost']))
        );
        $speed = $overrides['speed']
            ?? $request->speed
            ?? (is_numeric($this->settings->metadata['speed'] ?? null) ? (float) $this->settings->metadata['speed'] : null);
        if ($speed !== null) {
            $this->checkSpeed($speed, TTSRequestException::class);
            $voiceSettings['speed'] = $speed;
        }
        if ($isV3) {
            // ElevenLabs documents neither setting for Eleven v3, so even inherited values are not sent to it.
            unset($voiceSettings['speed'], $voiceSettings['use_speaker_boost']);
        }

        $text = $request->text;
        if ($isV3 && isset($overrides['v3_audio_tags'])) {
            $text = $overrides['v3_audio_tags'] . ' ' . $text;
        }

        $body = ['text' => $text, 'model_id' => $modelId];
        if ($voiceSettings !== []) {
            $body['voice_settings'] = $voiceSettings;
        }
        if (isset($overrides['language_code']) && in_array($modelId, self::LANGUAGE_CODE_MODELS, true)) {
            $body['language_code'] = $overrides['language_code'];
        }

        return new TTSHttpRequest(
            'POST',
            $this->baseUrl . self::SPEECH_PATH . rawurlencode($voiceId) . '?output_format=' . self::OUTPUT_FORMAT,
            [
                'xi-api-key' => $this->settings->getApiKey(),
                'Content-Type' => 'application/json',
            ],
            $this->encodeJson($body),
            $request->connectTimeout,
            $request->totalTimeout,
            $maxPcmBytes
        );
    }

    /**
     * Reserves room for the WAV header, which is written once the audio length is known.
     */
    protected function startAudio(TTSJob $job): void
    {
        $job->writeAudio(str_repeat("\0", self::WAV_HEADER_BYTES));
    }

    /**
     * Appends the received PCM bytes after the header, refusing a reply that is not raw audio or is too large.
     */
    protected function receiveAudio(TTSJob $job, string $data): void
    {
        $this->checkContentType($job);
        if ($job->getAudioBytes() + strlen($data) > $job->getRequest()->maxResponseBytes) {
            throw new TTSRequestException(
                "{$this->settings->describe()} returned more audio than the limit of {$job->getRequest()->maxResponseBytes} bytes.",
                $job->getConnection()?->getStatusCode()
            );
        }

        $job->writeAudio($data);
    }

    /**
     * Writes the WAV header for the PCM received and checks the finished file.
     *
     * An empty reply, an odd byte count (not whole 16-bit samples) and bytes
     * that start like an encoded or wrapped file are refused, and the finished
     * file must read back as one mono 16-bit PCM WAV at 24000 Hz holding exactly
     * the bytes received.
     */
    protected function finishAudio(TTSJob $job): void
    {
        $status = $job->getConnection()?->getStatusCode();
        $describe = $this->settings->describe();
        $this->checkContentType($job);

        $pcmBytes = $job->getAudioBytes() - self::WAV_HEADER_BYTES;
        if ($pcmBytes <= 0) {
            throw new TTSRequestException("{$describe} returned no audio.", $status);
        }
        if ($pcmBytes % 2 !== 0) {
            throw new TTSRequestException("{$describe} returned {$pcmBytes} bytes, which is not whole 16-bit samples.", $status);
        }

        $job->overwriteStart($this->buildWavHeader($pcmBytes));
        // Closing flushes the file so it can be read back; process() closes it again safely.
        $job->closeFile();
        $path = (string) $job->getTemporaryPath();

        $start = (string) @file_get_contents($path, false, null, self::WAV_HEADER_BYTES, 4);
        foreach (self::ENCODED_SIGNATURES as $signature => $kind) {
            if (str_starts_with($start, $signature)) {
                throw new TTSRequestException("{$describe} returned {$kind} audio instead of the raw PCM it was asked for.", $status);
            }
        }

        try {
            $format = PcmWavValidator::check($path, $job->getRequest()->maxResponseBytes);
        } catch (UnexpectedValueException $exception) {
            throw new TTSRequestException("{$describe} returned unusable PCM audio: {$exception->getMessage()}.", $status, $exception);
        }
        if (
            $format['format'] !== PcmWavValidator::FORMAT_PCM
            || $format['extensible']
            || $format['channels'] !== 1
            || $format['bits'] !== 16
            || $format['rate'] !== self::SAMPLE_RATE
            || $format['dataBytes'] !== $pcmBytes
        ) {
            throw new TTSRequestException("{$describe} produced a WAV file that does not match the PCM received.", $status);
        }
    }

    /**
     * Refuses a reply whose Content-Type names something other than raw audio.
     *
     * No type, application/octet-stream and audio types other than encoded or
     * container formats are accepted, since the exact type ElevenLabs sends for
     * PCM is not relied on; text, JSON, MP3, WAV and the like are refused.
     *
     * @throws TTSRequestException
     */
    private function checkContentType(TTSJob $job): void
    {
        $contentType = (string) $job->getConnection()?->getContentType();
        $mediaType = strtolower(trim(explode(';', $contentType, 2)[0]));
        if (
            $mediaType === ''
            || $mediaType === 'application/octet-stream'
            || (str_starts_with($mediaType, 'audio/') && !in_array($mediaType, self::ENCODED_MEDIA_TYPES, true))
        ) {
            return;
        }

        $shown = preg_replace('/[^\x20-\x7e]/', '?', substr($contentType, 0, 64));
        throw new TTSRequestException(
            "{$this->settings->describe()} returned \"{$shown}\" instead of raw PCM audio.",
            $job->getConnection()?->getStatusCode()
        );
    }

    /**
     * Builds the header of a mono 16-bit PCM WAV file at 24000 Hz holding the given number of audio bytes.
     *
     * @throws TTSRequestException When the audio is too long for a WAV file.
     */
    private function buildWavHeader(int $pcmBytes): string
    {
        if ($pcmBytes > 0xFFFFFFFF - 36) {
            throw new TTSRequestException("{$this->settings->describe()} returned more audio than a WAV file can hold.");
        }
        $blockAlign = 2;

        return 'RIFF' . pack('V', 36 + $pcmBytes) . 'WAVE'
            . 'fmt ' . pack('VvvVVvv', 16, PcmWavValidator::FORMAT_PCM, 1, self::SAMPLE_RATE, self::SAMPLE_RATE * $blockAlign, $blockAlign, 16)
            . 'data' . pack('V', $pcmBytes);
    }

    /**
     * Reads this request's own ElevenLabs settings from the request option "elevenlabs".
     *
     * Only the names in REQUEST_OVERRIDE_NAMES are read; any other name, or an
     * option that is not a list of settings, is refused, so nothing unchecked
     * reaches the request body. A null or empty value keeps the connector's
     * setting, while 0 and false are kept as given. "model_id" is an ElevenLabs
     * model ID such as "eleven_v3"; "speed" is a number from 0.7 to 1.2;
     * "stability", "similarity_boost" and "style" are numbers from 0 to 1;
     * "use_speaker_boost" is true or false; "v3_audio_tags" holds bracketed tags
     * such as "[whispers]"; "language_code" is a two-letter ISO 639-1 code.
     *
     * @return array<string, string|float|bool> Only the values that are set.
     * @throws TTSRequestException When a value is not usable.
     */
    private function readRequestOverrides(TTSRequest $request): array
    {
        $options = $request->options[self::REQUEST_OPTION] ?? null;
        if ($options === null || $options === []) {
            return [];
        }
        $describe = $this->settings->describe();
        if (!is_array($options)) {
            throw new TTSRequestException("{$describe} needs the request option \"" . self::REQUEST_OPTION . '" to be a list of settings.');
        }
        $unknown = array_diff(array_map('strval', array_keys($options)), self::REQUEST_OVERRIDE_NAMES);
        if ($unknown !== []) {
            // Only the start of the names is shown, so a long or binary name stays out of the log.
            $shown = preg_replace('/[^\x20-\x7e]/', '?', substr(implode(', ', $unknown), 0, 64));
            throw new TTSRequestException("{$describe} does not accept the request setting \"{$shown}\".");
        }

        $overrides = [];
        foreach ($options as $name => $value) {
            if (is_string($value)) {
                $value = trim($value);
            }
            if ($value === null || $value === '') {
                continue;
            }

            if ($name === 'use_speaker_boost') {
                if (is_string($value) && in_array(strtolower($value), ['true', 'false'], true)) {
                    $value = strtolower($value) === 'true';
                }
                if (!is_bool($value)) {
                    throw new TTSRequestException("{$describe} needs a request \"use_speaker_boost\" that is true or false.");
                }
            } elseif (in_array($name, ['speed', ...self::UNIT_SETTINGS], true)) {
                if (!is_int($value) && !is_float($value) && !(is_string($value) && is_numeric($value))) {
                    throw new TTSRequestException("{$describe} needs a request \"{$name}\" that is a number.");
                }
                $value = (float) $value;
                if ($name === 'speed') {
                    $this->checkSpeed($value, TTSRequestException::class);
                } elseif (!is_finite($value) || $value < 0 || $value > 1) {
                    throw new TTSRequestException("{$describe} accepts a request \"{$name}\" from 0 to 1, not {$value}.");
                }
            } elseif (!is_string($value)) {
                throw new TTSRequestException("{$describe} needs a request \"{$name}\" that is text.");
            } elseif ($name === 'model_id' && preg_match(self::MODEL_ID_PATTERN, $value) !== 1) {
                throw new TTSRequestException("{$describe} needs a request \"model_id\" that is an ElevenLabs model ID such as \"eleven_v3\".");
            } elseif (
                $name === 'v3_audio_tags'
                && (strlen($value) > self::MAX_AUDIO_TAGS_BYTES || preg_match(self::AUDIO_TAGS_PATTERN, $value) !== 1)
            ) {
                throw new TTSRequestException(
                    "{$describe} needs request \"v3_audio_tags\" such as \"[whispers] [sad]\": bracketed tags, up to "
                    . self::MAX_AUDIO_TAGS_BYTES . ' bytes.'
                );
            } elseif ($name === 'language_code') {
                if (preg_match('/^[A-Za-z]{2}$/', $value) !== 1) {
                    throw new TTSRequestException("{$describe} needs a request \"language_code\" of two letters (ISO 639-1), such as \"en\".");
                }
                $value = strtolower($value);
            }

            $overrides[$name] = $value;
        }

        return $overrides;
    }

    /**
     * Reads the optional voice_settings from the connector metadata, leaving out speed, which is per request.
     *
     * "stability", "similarity_boost" and "style" are numbers from 0 to 1;
     * "use_speaker_boost" is true or false. Unset values are not sent, so
     * ElevenLabs uses the voice's own. A metadata "speed" is checked here too.
     *
     * @return array<string, float|bool>
     * @throws TTSConfigurationException
     */
    private function readVoiceSettings(): array
    {
        $describe = $this->settings->describe();
        $settings = [];
        foreach (self::UNIT_SETTINGS as $name) {
            $value = $this->readMetadataNumber($name);
            if ($value === null) {
                continue;
            }
            if (!is_finite($value) || $value < 0 || $value > 1) {
                throw new TTSConfigurationException("{$describe} accepts a metadata \"{$name}\" from 0 to 1, not {$value}.");
            }
            $settings[$name] = $value;
        }

        $boost = $this->settings->metadata['use_speaker_boost'] ?? null;
        if (is_string($boost) && in_array(strtolower(trim($boost)), ['true', 'false'], true)) {
            $boost = strtolower(trim($boost)) === 'true';
        }
        if ($boost !== null && !is_bool($boost)) {
            throw new TTSConfigurationException("{$describe} has a metadata \"use_speaker_boost\" that is not true or false.");
        }
        if ($boost !== null) {
            $settings['use_speaker_boost'] = $boost;
        }

        $speed = $this->readMetadataNumber('speed');
        if ($speed !== null) {
            $this->checkSpeed($speed, TTSConfigurationException::class);
        }

        return $settings;
    }

    /**
     * Returns a connector metadata number, or null when it is not set.
     *
     * @throws TTSConfigurationException When it is set but not a number.
     */
    private function readMetadataNumber(string $name): ?float
    {
        $value = $this->settings->metadata[$name] ?? null;
        if ($value === null) {
            return null;
        }
        if (!is_int($value) && !is_float($value) && !(is_string($value) && is_numeric($value))) {
            throw new TTSConfigurationException("{$this->settings->describe()} has a metadata \"{$name}\" that is not a number.");
        }

        return (float) $value;
    }

    /**
     * Refuses a speed outside the range ElevenLabs accepts, rather than clamping it.
     *
     * @param class-string<TTSRequestException|TTSConfigurationException> $exceptionClass
     * @throws TTSRequestException|TTSConfigurationException
     */
    private function checkSpeed(float $speed, string $exceptionClass): void
    {
        if (!is_finite($speed) || $speed < self::MIN_SPEED || $speed > self::MAX_SPEED) {
            throw new $exceptionClass("{$this->settings->describe()} accepts a speed from 0.7 to 1.2, not {$speed}.");
        }
    }

    /**
     * Refuses a voice ID that is empty, too long, not UTF-8, holds control characters or is a dot segment.
     *
     * ElevenLabs voice IDs are otherwise opaque. The ID is sent percent-encoded
     * as one path segment, so "/", "?" and "#" cannot leave it; "." and ".."
     * stay unencoded and would move the path, so they are refused.
     *
     * @param string $where Where the ID was found, for the message.
     * @param class-string<TTSRequestException|TTSConfigurationException> $exceptionClass
     * @throws TTSRequestException|TTSConfigurationException
     */
    private function checkVoiceId(string $voiceId, string $where, string $exceptionClass = TTSRequestException::class): void
    {
        if (
            $voiceId === ''
            || $voiceId === '.'
            || $voiceId === '..'
            || strlen($voiceId) > self::MAX_VOICE_ID_BYTES
            || !mb_check_encoding($voiceId, 'UTF-8')
            || preg_match('/[\x00-\x1f\x7f]/', $voiceId) === 1
            || trim($voiceId) !== $voiceId
        ) {
            // Only the start of an invalid ID is shown, so a long or binary value stays out of the log.
            $shown = preg_replace('/[^\x20-\x7e]/', '?', substr($voiceId, 0, 64));
            throw new $exceptionClass(
                "The voice \"{$shown}\"{$where} is not an ElevenLabs voice ID: use the ID of a voice on the ElevenLabs account,"
                . ' up to 128 bytes, without control characters or surrounding spaces, and not "." or "..".'
            );
        }
    }
}
