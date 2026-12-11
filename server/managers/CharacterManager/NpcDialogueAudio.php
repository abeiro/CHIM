<?php

/** Synthesizes NPC dialogue with the selected connector, voice, language and filter. */
declare(strict_types=1);

namespace Chevo\Managers\CharacterManager;

use Chevo\Core\Entities\System\TtsConnector;
use Chevo\Drivers\Tts\Audio\VoiceFilter;
use Chevo\Drivers\Tts\Audio\VoiceFilterCatalog;
use Chevo\Drivers\Tts\Exception\TTSConfigurationException;
use Chevo\Drivers\Tts\Exception\TTSException;
use Chevo\Drivers\Tts\NpcVoiceFallback;
use Chevo\Drivers\Tts\TTSRequest;
use Chevo\Drivers\Tts\TTSWrapper;
use Chevo\Lib\Logger;
use Chevo\Lib\PronunciationScope;
use Chevo\Managers\TtsStudio\StudioVoiceBindings;
use DomainException;

final class NpcDialogueAudio
{
    // After a failed link or clone, lines of that voice skip it for this long instead of retrying on every line.
    private const ACCOUNT_VOICE_RETRY_SECONDS = 600;

    /**
     * Resolves a fallback once and returns the same cache payload for replies and reading passages.
     *
     * A proposed race voice the connector speaks replaces voice_id. Otherwise a
     * default_gender on the same proposal (the exact actor, or a verified
     * preview, using male when its gender is unknown) may supply that
     * connector's explicit default ID. The result is written back as
     * voice_id with no fallback, so a later line or a book
     * passage that already holds this array requests the same voice.
     * resolveVoiceId() then supplies the cache identity. An array without a
     * fallback or default_gender is left as it was, including an explicit ''.
     *
     * @param array{voice_id: string, fallback_voice_id: string|null, default_gender?: 'male'|'female'} $voice
     */
    public static function synthesize(
        array $input,
        array $data,
        string $text,
        array &$voice,
        ?int $connectorId,
        ?VoiceFilter $voiceFilter = null,
        string $voiceFilterId = VoiceFilterCatalog::NONE,
        string $requestId = '',
        ?PronunciationScope $scope = null,
        ?string $soundTag = null,
        bool $protectInlineTags = false,
    ): array {
        return self::start(
            $input, $data, $text, $voice, $connectorId, $voiceFilter, $voiceFilterId, $requestId, $scope, $soundTag, $protectInlineTags
        )->finish();
    }

    /**
     * Sends the line to the TTS provider and returns at once, so its audio generates while other work goes on.
     *
     * The voice is resolved as in synthesize() and written back to $voice, so the later lines of a reply use the
     * same voice. Collect the audio with finish() on the returned job; a job never collected is closed when dropped.
     *
     * @param array{voice_id: string, fallback_voice_id: string|null, default_gender?: 'male'|'female'} $voice
     * @throws TTSException When no connector is chosen or the request cannot be started.
     */
    public static function start(
        array $input,
        array $data,
        string $text,
        array &$voice,
        ?int $connectorId,
        ?VoiceFilter $voiceFilter = null,
        string $voiceFilterId = VoiceFilterCatalog::NONE,
        string $requestId = '',
        ?PronunciationScope $scope = null,
        ?string $soundTag = null,
        bool $protectInlineTags = false,
    ): PendingNpcAudio {
        // NpcVoice chose no connector: the line has no audio, as when its connector is missing.
        $tts = TTSWrapper::fromConnectorId($connectorId ?? throw new TTSConfigurationException('No NPC voice connector is chosen.'));
        if ($voice['fallback_voice_id'] !== null || (array_key_exists('default_gender', $voice) && $voice['voice_id'] === '')) {
            $voice = ['voice_id' => NpcVoiceFallback::requestedVoice($tts, $voice)[0], 'fallback_voice_id' => null];
        }
        // Inworld and Cartesia, as CHIM did: a game voice without an account copy is linked or cloned on its first line.
        if (self::prepareAccountVoice($connectorId, $voice['voice_id'])) {
            $tts = TTSWrapper::fromConnectorId($connectorId);
        }
        $voiceId = $tts->resolveVoiceId($voice['voice_id']);
        $request = new TTSRequest(
            text: $text,
            cacheKey: hash('sha256', $text . '|' . ($data['character'] ?? '') . '|' . $connectorId . '|' . $voiceId . ($soundTag === null ? '' : '|' . $soundTag)) . '.wav',
            voiceId: $voiceId,
            mood: (string) ($input['dialogue']['mood'] ?? ''),
            emotion: ['emotion' => (string) ($data['emotion'] ?? ''), 'intensity' => (string) ($data['emotion_intensity'] ?? '')],
            language: TTSRequest::optionalLanguage($data['lang'] ?? null),
        );
        $job = $tts->open($request, scope: $scope, soundTag: $soundTag, protectInlineTags: $protectInlineTags);

        return new PendingNpcAudio($tts, $job, $voiceFilter, $voiceFilterId, $requestId);
    }

    /**
     * Links or clones the account voice of an Inworld or Cartesia connector for a game voice (StudioVoiceBindings::prepare()).
     *
     * Returns true when a binding was added, so the caller reloads the connector. A failure
     * is logged and the line goes on as before; the voice is then not tried again for
     * ACCOUNT_VOICE_RETRY_SECONDS, so a missing workspace or sample never costs a provider
     * call or a log entry on every line. A busy Studio lock is retried on the next line.
     */
    private static function prepareAccountVoice(int $connectorId, string $voiceId): bool
    {
        if (trim($voiceId) === '') {
            return false;
        }
        $marker = sys_get_temp_dir() . '/chevo-account-voice-' . hash('sha256', $connectorId . '|' . strtolower(trim($voiceId)));
        if (is_file($marker) && time() - (int) filemtime($marker) < self::ACCOUNT_VOICE_RETRY_SECONDS) {
            return false;
        }
        $connector = TtsConnector::findById($connectorId);
        if ($connector === null) {
            return false;
        }
        try {
            $added = StudioVoiceBindings::prepare($connector, $voiceId);
        } catch (DomainException $exception) {
            Logger::log(Logger::ERROR, 'NpcDialogueAudio', "Account voice for \"{$voiceId}\" on connector #{$connectorId} not prepared: {$exception->getMessage()}");
            if ($exception->getMessage() !== 'studio_busy') {
                @touch($marker);
            }

            return false;
        }
        if ($added) {
            Logger::log(Logger::INFO, 'NpcDialogueAudio', "Account voice for \"{$voiceId}\" on connector #{$connectorId} linked or cloned from its sample.");
        }

        return $added;
    }
}
