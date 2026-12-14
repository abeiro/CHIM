<?php

/** Prepare short, optional voice clips for the members of an authorized group order. */
declare(strict_types=1);

namespace Chim\Managers\ActionsManager;

use Chim\Core\Entities\System\Npc;
use Chim\Drivers\Tts\Audio\VoiceFilter;
use Chim\Drivers\Tts\Audio\VoiceFilterCatalog;
use Chim\Drivers\Tts\Storage\AudioCache;
use Chim\Lib\Logger;
use Chim\Managers\CharacterManager\NpcDialogueAudio;
use Chim\Managers\CharacterManager\NpcVoice;
use Chim\Managers\CharacterManager\PronunciationSpeaker;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\PluginManager\ActorOverrides;
use Closure;
use Throwable;

final class GroupAcknowledgements {
    /** Prepare optional voices outside the publication lock. No clip can add or remove an order. */
    public static function prepare(array $orders, int $lead, string $language, string $requestId, Closure $cancel): array {
        // Each follower uses their own voice. The lead already has a spoken reply.
        $phrases = [
            'en' => 'Understood.', 'de' => 'Verstanden.', 'es' => 'Entendido.', 'fr' => 'Compris.',
            'ja' => '了解。', 'it' => 'Ricevuto.', 'pt' => 'Entendido.', 'pl' => 'Rozumiem.',
            'ru' => 'Понятно.', 'zh' => '明白。', 'ko' => '알겠습니다.',
        ];
        $deadline = hrtime(true) + 1_500_000_000;
        $jobs = [];
        $muted = ActorOverrides::silenced(array_column($orders, 'id'));
        $config = new ConfigManager();
        foreach ($orders as $index => $order) {
            $id = $order['id'];
            if ($id === $lead || in_array($id, $muted, true)) {
                continue;
            }
            if ($cancel() || hrtime(true) >= $deadline) {
                break;
            }
            try {
                $connector = NpcVoice::connectorId($id);
                $voiceId = Npc::findVoiceId($id);
                if (!$connector || !is_string($voiceId) || trim($voiceId) === '') {
                    continue;
                }
                $lang = NpcVoice::replyLanguage($config, $id, $connector);
                if ($lang === 'auto') {
                    $lang = strtolower(substr($language, 0, 2)) ?: 'en';
                }
                if (!isset($phrases[$lang])) {
                    continue;
                }
                $voice = ['voice_id' => $voiceId, 'fallback_voice_id' => null];
                $filterId = Npc::findVoiceFilter($id);
                $filter = $filterId === VoiceFilterCatalog::NONE ? null : new VoiceFilter(new AudioCache(AudioCache::getDefaultDirectory()));
                $jobs[$index] = [NpcDialogueAudio::start(
                    [], ['lang' => $lang, 'character' => $order['name']], $phrases[$lang], $voice, $connector, $filter, $filterId,
                    $requestId, PronunciationSpeaker::fromVerifiedSpeaker($order['rid'], $id)
                ), $phrases[$lang]];
            } catch (Throwable $error) {
                Logger::log(Logger::DEBUG, 'GroupOrders', 'Voice unavailable: ' . $error::class);
            }
        }

        // Poll all voices against one deadline. Dropping an unfinished PendingNpcAudio closes its connection.
        while ($jobs && hrtime(true) < $deadline && !$cancel()) {
            foreach ($jobs as $index => [$job, $text]) {
                try {
                    if (!$job->isReady()) {
                        continue;
                    }
                    $orders[$index]['acknowledgement'] = ['text' => $text, 'file' => $job->finish()['cache_key']];
                } catch (Throwable $error) {
                    Logger::log(Logger::DEBUG, 'GroupOrders', 'Voice skipped: ' . $error::class);
                }
                unset($jobs[$index]);
            }
            if ($jobs) {
                usleep(10000);
            }
        }
        return $orders;
    }
}
