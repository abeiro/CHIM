<?php

/**
 * Builds a pronunciation scope from an actor the server has already resolved.
 *
 * Name and race are used only when the actor name and the NPC's canonical name
 * are both set and equal, ignoring ASCII case, as HerikaServer compares
 * HERIKA_NAME with npc_name. Anything else is an empty scope: global rules
 * still apply, and scoped rules do not.
 */
declare(strict_types=1);

namespace Chevo\Managers\CharacterManager;

use Chevo\Core\Entities\System\Npc;
use Chevo\Lib\Logger;
use Chevo\Lib\PronunciationDictionary;
use Chevo\Lib\PronunciationScope;
use Chevo\Managers\ReferenceResolver\ActorReferenceResolver;
use Chevo\Managers\ReferenceResolver\ReferenceResolution;
use Chevo\Managers\ReferenceResolver\RuntimeReferenceResolver;
use Throwable;

final class PronunciationSpeaker
{
    /**
     * Uses the actor resolution already chosen for this voice. A failed lookup stays empty and never drops the line.
     */
    public static function fromResolution(?ReferenceResolution $actor): PronunciationScope
    {
        if ($actor === null || !$actor->isResolved() || !is_int($actor->stableId)) {
            return PronunciationScope::none();
        }
        try {
            $npc = Npc::findByCharacterId($actor->stableId);
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'Pronunciation', 'Speaker lookup failed; global rules only: ' . $exception::class);

            return PronunciationScope::none();
        }
        if ($npc === null) {
            return PronunciationScope::none();
        }

        $speaker = trim((string) ($actor->details['name'] ?? ''));
        $npcName = trim($npc->getCanonicalName());
        if ($speaker === '' || $npcName === '' || strcasecmp($speaker, $npcName) !== 0) {
            return PronunciationScope::none();
        }
        $race = $actor->details['race'] ?? '';

        return new PronunciationScope(
            $npcName,
            is_string($race) ? trim($race) : '',
            PronunciationDictionary::knowledgeTagsFromStored($npc->getOghmaKnowledgeTags()),
        );
    }

    /**
     * Resolves the rid again and keeps it only when it is still that character. Otherwise the scope is empty.
     */
    public static function fromVerifiedSpeaker(string $rid, int $characterId): PronunciationScope
    {
        if ($characterId <= 0 || trim($rid) === '') {
            return PronunciationScope::none();
        }
        try {
            $actor = RuntimeReferenceResolver::createDefault()->resolve(ActorReferenceResolver::REFERENCE_TYPE, $rid);
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'Pronunciation', 'Speaker resolution failed; global rules only: ' . $exception::class);

            return PronunciationScope::none();
        }
        if (!$actor->isResolved() || $actor->stableId !== $characterId) {
            return PronunciationScope::none();
        }

        return self::fromResolution($actor);
    }
}
