<?php

/**
 * Produces speech with a Kokoro server through its OpenAI-compatible speech API (POST /v1/audio/speech).
 *
 * The voice is a Kokoro voice such as "af_sky", or a blend such as
 * "am_fenrir+am_onyx", sent as it is. A Skyrim voice type such as "malenord"
 * is translated first with the connector's imported voice map, then with the
 * built-in map the old CHIM connector used; a voice neither names is refused,
 * never replaced by a default. The whole WAV is asked for at once (no
 * streaming) and checked before it is published, left as 16-bit PCM for lip
 * sync. An API key is optional and sent only as a bearer token, for remote
 * OpenAI-compatible hosts.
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

final class KokoroDriver extends AbstractHttpTtsDriver
{
    private const SPEECH_PATH = '/v1/audio/speech';
    private const DEFAULT_MODEL = 'kokoro';
    // One Kokoro voice ("af_sky", optionally weighted as "af_sky(2)"), or several joined by "+".
    private const VOICE_PATTERN = '/^[a-z]{2}_[a-z0-9]+(?:\(\d+(?:\.\d+)?\))?(?:\+[a-z]{2}_[a-z0-9]+(?:\(\d+(?:\.\d+)?\))?)*$/';
    private const MAX_VOICE_ID_BYTES = 128;
    // Skyrim voice types, in lower case, to the Kokoro voices the old CHIM connector used for them.
    private const GAME_VOICES = [
        'maleorc' => 'am_fenrir+am_onyx',
        'femaleshrill' => 'af_sky',
        'nmeridia04tahlanivoice' => 'af_nova',
        'maleuniquegalmar' => 'am_michael',
        'gurund_whiterun_guard' => 'am_eric',
        'crhagravenvoice' => 'af_kore+af_heart',
        'maleuniquecicero' => 'am_puck',
        'dlc1maleuniqueflorentius' => 'am_liam',
        'maleguard' => 'am_eric',
        'femalecommoner' => 'af_jessica',
        'nmeridia08cleansmanybootsvoice' => 'af_nicole',
        'nmeridia04anvarilvoice' => 'af_aoede',
        'femaledarkelf' => 'af_river',
        'femalecoward' => 'af_bella',
        'maleuniqueseptimus' => 'am_v0gurney+am_santa',
        'maleoldgrumpy' => 'am_santa+am_adam',
        'maleeventonedaccented' => 'am_puck',
        'nmeridiagarinvoice' => 'af_v0irulan',
        'dlc1maleuniquejiub' => 'am_liam',
        'maleuniqueaventusaretino' => 'am_puck',
        'liviasalvianvoice' => 'af_heart',
        'femaleneivavoice' => 'af_nova',
        'nmeridiafindarvoice' => 'af_v0nicole',
        'femalekhajiit' => 'af_jadzia',
        'nmeridia06vaegravoice' => 'af_sarah',
        'thenarratorfemale' => 'af_heart',
        'dlc2maledarkelfcynical' => 'am_onyx',
        'specialfemaleuniquegormlaith' => 'af_aoede',
        'maleuniquekodlakwhitemane' => 'am_santa+am_eric',
        'maleuniquebrynjolf' => 'am_adam',
        'malecommoneraccented' => 'am_puck',
        'femaleuniquedelphine' => 'af_nova',
        'femalecondescending' => 'af_nova+af_aoede',
        'the narrator' => 'am_santa',
        'thenarrator' => 'am_santa',
        'femalesultry' => 'af_river',
        'dlc1maleuniquesnowelfghost' => 'am_v0gurney',
        'malecommoner' => 'am_adam',
        'nmeridiaalaravoice' => 'af_v0sky',
        'maleeventoned' => 'am_liam',
        'aqtalosvoice' => 'am_santa',
        'malenordcommander' => 'am_michael',
        'malenord' => 'am_michael',
        'dlc1malevampire' => 'am_onyx+am_fenrir',
        'crdremoravoice' => 'am_fenrir+am_onyx',
        'femaleelfhaughty' => 'af_kore',
        'dlc1maleuniqueisran' => 'am_michael',
        'maleuniquenazir' => 'am_onyx',
        'femaleoldgrumpy' => 'af_v0bella+af_aoede',
        'femaleoldkindly' => 'af_heart',
        'nmeridiamartihvoice' => 'af_v0sarah',
        'femalenord' => 'af_sky',
        'dlc1seranavoice' => 'af_river',
        'maleoldkindly' => 'am_santa',
        'specialmaleuniquehakon' => 'am_v0gurney+am_fenrir',
        'dlc2maleuniqueneloth' => 'am_puck',
        'maleuniquetullius' => 'am_michael',
        'femaleuniqueastrid' => 'af_nova',
        'dlc1maleuniqueharkon' => 'am_onyx+am_echo',
        'maleuniquearngeir' => 'am_santa+am_echo',
        'femalecommander' => 'af_sky',
        'malesoldier' => 'am_eric',
        'malecommander' => 'am_michael',
        'maleslycynical' => 'am_onyx',
        'dlc1femaleuniquefura' => 'af_kore',
        'dlc1maleuniquegelebor' => 'am_onyx',
        'dlc2maledarkelfcommoner' => 'am_onyx',
        'maleuniqueghostsvaknir' => 'am_v0gurney',
        'nmeridiafiyavoice' => 'af_nicole',
        'maledarkelf' => 'am_onyx',
        'femaleuniqueghost' => 'af_v0irulan',
        'malebrute' => 'am_fenrir',
        'femaleuniquemeridia' => 'af_nova',
        'dlc1maleuniquevyrthur' => 'am_echo',
        'malecoward' => 'am_puck',
        'dlc1femaleuniquevalerica' => 'af_heart',
        'maleforsworn' => 'am_fenrir+am_onyx',
        'maleuniquehircine' => 'am_fenrir+am_v0gurney',
        'dlc2maleuniqueadril' => 'am_onyx',
        'dlc1maleuniquedexion' => 'am_v0gurney',
        'maleuniquedbguardian' => 'am_fenrir',
        'maleuniqueamaundmotierre' => 'am_puck',
        'maleyoungeager' => 'am_liam',
        'maleuniquedelvinmallory' => 'am_eric',
        'cruniquepaarthurnax' => 'am_santa+am_echo',
        'maleuniquegallus' => 'am_echo',
        'femaleeventoned' => 'af_sarah',
        'maleargonian' => 'am_fenrir',
        'femaleuniquevex' => 'af_jessica',
        'nmeridiajailorvoice' => 'af_v0nicole',
        'malewarlock' => 'am_onyx+am_echo',
        'maledrunk' => 'am_santa+am_v0gurney',
        'femaleargonian' => 'af_kore+af_jadzia',
        'dlc2femaledarkelfcommoner' => 'af_river',
        'nmeridia04adelaidevoice' => 'af_aoede',
    ];

    private readonly string $speechUrl;
    /** @var array<string, string> Imported CHIM voice names, in lower case, to Kokoro voices. */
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

        $this->speechUrl = preg_replace('#/v1/audio/speech/?$#', '', rtrim($settings->url, '/')) . self::SPEECH_PATH;
        $this->voiceAliases = ImportedVoiceMap::read(
            $settings,
            function (string $voiceId): void {
                if (!$this->isKokoroVoice($voiceId)) {
                    throw new TTSConfigurationException(
                        "{$this->settings->describe()} maps a game voice to \"" . $this->showValue($voiceId)
                        . '" in imported_chim_voice_compat.voice_map, which is not a Kokoro voice such as af_sky or am_fenrir+am_onyx.'
                    );
                }
            }
        );
    }

    /**
     * Returns the driver name stored in core_tts_connector.driver.
     */
    public function getName(): string
    {
        return 'kokoro';
    }

    /**
     * Describes Kokoro: the language comes from the voice, no emotion, no sounds, no prompt, no cloning.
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
     * Returns no tags: Kokoro reads text only.
     */
    public function getNonVerbalTags(): array
    {
        return [];
    }

    /**
     * Rejects cloning: Kokoro speaks only with its built-in voices.
     */
    public function cloneVoice(string $voiceId, string $audio, ?string $text = null): string
    {
        throw new TTSUnsupportedOperationException('The kokoro driver cannot clone voices.');
    }

    /**
     * Rejects voice listing, which this driver does not use.
     */
    public function listVoices(): array
    {
        throw new TTSUnsupportedOperationException('The kokoro driver cannot list voices.');
    }

    /**
     * Returns the Kokoro voice for a requested voice, or the voice unchanged when it names none.
     *
     * The imported voice map comes first, then a voice already in Kokoro form,
     * then the built-in Skyrim voice map; names are compared in lower case.
     * An unknown voice is returned as it is so callers can still key their
     * cache; the request for it is refused.
     */
    public function resolveVoiceId(string $voiceId): string
    {
        $voiceId = trim($voiceId);
        $key = strtolower($voiceId);
        if (isset($this->voiceAliases[$key])) {
            return $this->voiceAliases[$key];
        }
        if ($this->isKokoroVoice($key)) {
            return $key;
        }

        return self::GAME_VOICES[$key] ?? $voiceId;
    }

    /**
     * Tells whether the imported or built-in voice map names the game voice.
     */
    public function speaksGameVoice(string $voiceId, ?string $cachedSamplePath): bool
    {
        $key = strtolower(trim($voiceId));

        return isset($this->voiceAliases[$key]) || isset(self::GAME_VOICES[$key]);
    }

    /**
     * Requires a plain base URL, because the speech path is appended to it.
     */
    protected function validateSettings(): void
    {
        parent::validateSettings();

        $parts = parse_url($this->settings->url);
        foreach (['user', 'pass', 'query', 'fragment'] as $part) {
            if (is_array($parts) && array_key_exists($part, $parts)) {
                throw new TTSConfigurationException("{$this->settings->describe()} needs a URL without a user name, password, query or fragment.");
            }
        }
    }

    /**
     * Returns no settings: the model and speed come from the connector metadata.
     */
    protected function getConfigurableOptions(): array
    {
        return [];
    }

    /**
     * Builds the request: model, input, Kokoro voice, WAV output, speed and no streaming.
     *
     * The model is the metadata "model", else "kokoro"; the speed is the
     * metadata "speed", else 1.0. The key, when the connector has one, goes
     * only into the Authorization header.
     */
    protected function buildSpeechRequest(TTSRequest $request): TTSHttpRequest
    {
        $voiceId = $this->resolveVoiceId($request->voiceId);
        if ($voiceId === '') {
            throw new TTSRequestException("{$this->settings->describe()} needs a Kokoro voice or a Skyrim voice type for every request.");
        }
        if (!$this->isKokoroVoice($voiceId)) {
            throw new TTSRequestException(
                "{$this->settings->describe()} does not know the voice \"{$this->showValue($voiceId)}\": use a Kokoro voice such as af_sky"
                . ' or am_fenrir+am_onyx, a Skyrim voice type Kokoro maps, or add it to imported_chim_voice_compat.voice_map.'
            );
        }

        $speed = $this->getFloatOption('speed', 1.0);
        $headers = ['Content-Type' => 'application/json', 'Accept' => 'audio/wav'];
        $apiKey = $this->settings->getApiKey();
        if ($apiKey !== '') {
            $headers['Authorization'] = 'Bearer ' . $apiKey;
        }

        return new TTSHttpRequest(
            'POST',
            $this->speechUrl,
            $headers,
            $this->encodeJson([
                'model' => $this->settings->getMetadataString('model', self::DEFAULT_MODEL),
                'input' => $request->text,
                'voice' => $voiceId,
                'response_format' => 'wav',
                'speed' => is_finite($speed) && $speed > 0 ? $speed : 1.0,
                'stream' => false,
            ]),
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
     * Names the Kokoro voice sent.
     */
    protected function describeVoice(array $body): string
    {
        return (string) ($body['voice'] ?? '');
    }

    /**
     * Tells whether a value is a Kokoro voice or blend, in the lower case Kokoro uses.
     */
    private function isKokoroVoice(string $voiceId): bool
    {
        return strlen($voiceId) <= self::MAX_VOICE_ID_BYTES && preg_match(self::VOICE_PATTERN, $voiceId) === 1;
    }

    /**
     * Returns the start of a value as printable text, so a long or binary value stays out of messages and logs.
     */
    private function showValue(string $value): string
    {
        return (string) preg_replace('/[^\x20-\x7e]/', '?', substr($value, 0, 64));
    }
}
