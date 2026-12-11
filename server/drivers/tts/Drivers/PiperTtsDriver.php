<?php

/**
 * Produces speech with a local Piper TTS HTTP server (POST /synthesize, DwemerDistro port 5000 by default).
 *
 * The server speaks with Piper voice models it has installed, named in "voice",
 * such as "en_US-amy-low". Only the text, the voice and the length scale are
 * always sent; the noise scales, a speaker name and a speaker number are sent
 * only when the connector metadata sets them. No API key is sent. The reply is
 * one WAV file, checked before it is published and left as 16-bit PCM, which
 * CHIM needs for lip sync.
 */
declare(strict_types=1);

namespace Chevo\Drivers\Tts\Drivers;

use Chevo\Drivers\Tts\Audio\Float32WavNormalizer;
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

final class PiperTtsDriver extends AbstractHttpTtsDriver
{
    public const DEFAULT_URL = 'http://127.0.0.1:5000';

    private const SPEECH_PATH = '/synthesize';
    private const MAX_VOICE_ID_BYTES = 128;
    // The length scale range the old CHIM connector allowed; values outside it are clamped.
    private const MIN_LENGTH_SCALE = 0.2;
    private const MAX_LENGTH_SCALE = 4.0;

    private readonly string $speechUrl;
    /** @var array<string, string> Imported CHIM voice names, in lower case, to Piper voice names. */
    private readonly array $voiceAliases;

    /**
     * Creates the driver and reads the optional imported voice names.
     *
     * @throws TTSConfigurationException When the URL or the imported voice map is unusable.
     */
    public function __construct(
        TTSDriverSettings $settings,
        TTSHttpTransportInterface $transport,
        AudioCacheInterface $audioCache,
    ) {
        parent::__construct($settings, $transport, $audioCache);

        $this->speechUrl = preg_replace('#/synthesize/?$#', '', rtrim($settings->url, '/')) . self::SPEECH_PATH;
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
        return 'piper-tts';
    }

    /**
     * Describes Piper: the language comes from the voice model, no emotion, no sounds, no prompt, no cloning.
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
     * Returns no tags: Piper reads text only.
     */
    public function getNonVerbalTags(): array
    {
        return [];
    }

    /**
     * Rejects cloning: Piper voices are models installed on the server.
     */
    public function cloneVoice(string $voiceId, string $audio, ?string $text = null): string
    {
        throw new TTSUnsupportedOperationException('The piper-tts driver cannot clone voices; install voice models on the Piper server.');
    }

    /**
     * Rejects voice listing, which this driver does not use.
     */
    public function listVoices(): array
    {
        throw new TTSUnsupportedOperationException('The piper-tts driver cannot list voices.');
    }

    /**
     * Returns the Piper voice name for a requested voice.
     *
     * Game voice names mapped under imported_chim_voice_compat.voice_map are
     * looked up without regard to case; any other voice is sent as it is.
     */
    public function resolveVoiceId(string $voiceId): string
    {
        $voiceId = trim($voiceId);

        return $this->voiceAliases[strtolower($voiceId)] ?? $voiceId;
    }

    /**
     * Tells whether imported_chim_voice_compat.voice_map names the game voice.
     */
    public function speaksGameVoice(string $voiceId, ?string $cachedSamplePath): bool
    {
        return isset($this->voiceAliases[strtolower(trim($voiceId))]);
    }

    /**
     * Requires a plain base URL, because the speech path is appended to it.
     */
    protected function validateSettings(): void
    {
        parent::validateSettings();

        if (parse_url($this->settings->url, PHP_URL_QUERY) !== null || parse_url($this->settings->url, PHP_URL_FRAGMENT) !== null) {
            throw new TTSConfigurationException("{$this->settings->describe()} needs a URL without a query or fragment.");
        }
    }

    /**
     * Returns no settings: everything else comes from the connector metadata.
     */
    protected function getConfigurableOptions(): array
    {
        return [];
    }

    /**
     * Builds the request: text, voice and length scale, plus the optional metadata values that are set.
     *
     * "length_scale" defaults to 1.0 and is kept within 0.2 to 4.0. The noise
     * scales are kept within 0 to 1 and, as in the old connector, a value below
     * 0.1 counts as unset. "speaker" is sent when it is non-blank text and
     * "speaker_id" when it is a whole number above zero.
     */
    protected function buildSpeechRequest(TTSRequest $request): TTSHttpRequest
    {
        $voiceId = $this->resolveVoiceId($request->voiceId);
        if ($voiceId === '') {
            throw new TTSRequestException("{$this->settings->describe()} needs a Piper voice for every request.");
        }
        $this->checkVoiceId($voiceId, '');

        $lengthScale = $this->getFloatOption('length_scale', 1.0);
        $body = [
            'text' => $request->text,
            'voice' => $voiceId,
            'length_scale' => is_finite($lengthScale) ? max(self::MIN_LENGTH_SCALE, min(self::MAX_LENGTH_SCALE, $lengthScale)) : 1.0,
        ];
        foreach (['noise_scale', 'noise_w_scale'] as $name) {
            $value = $this->getFloatOption($name, 0.0);
            if (is_finite($value) && $value >= 0.1) {
                $body[$name] = min(1.0, $value);
            }
        }
        $speaker = $this->settings->getMetadataString('speaker');
        if ($speaker !== '') {
            $body['speaker'] = $speaker;
        }
        $speakerId = $this->settings->metadata['speaker_id'] ?? null;
        if (is_numeric($speakerId) && (int) $speakerId > 0) {
            $body['speaker_id'] = (int) $speakerId;
        }

        return new TTSHttpRequest(
            'POST',
            $this->speechUrl,
            ['Content-Type' => 'application/json', 'Accept' => 'audio/wav'],
            $this->encodeJson($body),
            $request->connectTimeout,
            $request->totalTimeout,
            $request->maxResponseBytes
        );
    }

    /**
     * Writes the received WAV bytes straight to the audio file.
     */
    protected function receiveAudio(TTSJob $job, string $data): void
    {
        $job->writeAudio($data);
    }

    /**
     * Checks that the reply is one complete WAV file and leaves it as 16-bit PCM.
     *
     * A 32-bit float reply is rewritten as 16-bit PCM before it is published;
     * any other sample format is refused, because CHIM would play it without lip sync.
     */
    protected function finishAudio(TTSJob $job): void
    {
        $status = $job->getConnection()?->getStatusCode();
        $contentType = (string) $job->getConnection()?->getContentType();
        if ($contentType !== '' && !str_starts_with($contentType, 'audio/') && !str_starts_with($contentType, 'application/octet-stream')) {
            throw new TTSRequestException("{$this->settings->describe()} returned \"{$contentType}\" instead of audio.", $status);
        }

        // Closing flushes the file so it can be read back; process() closes it again safely.
        $job->closeFile();
        $path = (string) $job->getTemporaryPath();
        $maxBytes = $job->getRequest()->maxResponseBytes;
        try {
            $format = PcmWavValidator::check($path, $maxBytes);
            if ($format['format'] === PcmWavValidator::FORMAT_FLOAT && $format['bits'] === 32) {
                Float32WavNormalizer::toPcm16($path, $format);
                $format = PcmWavValidator::check($path, $maxBytes);
            }
        } catch (UnexpectedValueException $exception) {
            throw new TTSRequestException(
                "{$this->settings->describe()} returned unusable WAV audio: {$exception->getMessage()}.",
                $status,
                $exception
            );
        }

        if ($format['format'] !== PcmWavValidator::FORMAT_PCM || $format['extensible'] || $format['bits'] !== 16) {
            $kind = ($format['extensible'] ? 'extensible ' : '') . $format['bits'] . '-bit ' . ($format['format'] === PcmWavValidator::FORMAT_FLOAT ? 'float' : 'PCM');
            throw new TTSRequestException(
                "{$this->settings->describe()} returned {$kind} WAV audio, which CHIM cannot lip sync."
                . ' Only 16-bit PCM (format tag 1) or 32-bit float WAV is accepted.',
                $status
            );
        }
    }

    /**
     * Names the Piper voice sent.
     */
    protected function describeVoice(array $body): string
    {
        return (string) ($body['voice'] ?? '');
    }

    /**
     * Refuses a voice name that is empty, too long, not UTF-8 or holds control characters or surrounding spaces.
     *
     * @param string $where Where the name was found, for the message.
     * @param class-string<TTSRequestException|TTSConfigurationException> $exceptionClass
     * @throws TTSRequestException|TTSConfigurationException
     */
    private function checkVoiceId(string $voiceId, string $where, string $exceptionClass = TTSRequestException::class): void
    {
        if (
            $voiceId === ''
            || strlen($voiceId) > self::MAX_VOICE_ID_BYTES
            || !mb_check_encoding($voiceId, 'UTF-8')
            || preg_match('/[\x00-\x1f\x7f]/', $voiceId) === 1
            || trim($voiceId) !== $voiceId
        ) {
            // Only the start of an invalid name is shown, so a long or binary value stays out of the log.
            $shown = preg_replace('/[^\x20-\x7e]/', '?', substr($voiceId, 0, 64));
            throw new $exceptionClass(
                "The voice \"{$shown}\"{$where} is not a Piper voice name: use a voice installed on the Piper server,"
                . ' up to 128 bytes, without control characters or surrounding spaces.'
            );
        }
    }
}
