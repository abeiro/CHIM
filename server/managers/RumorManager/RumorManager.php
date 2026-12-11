<?php

/**
 * Returns the rumors an NPC has heard: the newest Gameplay Dynamic Oghma facts that have reached it.
 *
 * A fact reaches an NPC when its audience names one of the NPC's knowledge
 * tags (its stored tags, its own name and its article's reader tags), as
 * witnesses and rumor spread steps add them (GameplayOghmaBatch), or names
 * common. Facts about the NPC itself are left out, as are facts older than
 * oghma.gameplay.rumors.max_age_days. At most oghma.gameplay.rumors.in_prompt
 * are returned, newest first, one per happening. Nothing is returned while
 * Gameplay Dynamic Oghma is off or in shadow mode, or for an NPC that does not
 * learn from play.
 */
declare(strict_types=1);

namespace Chevo\Managers\RumorManager;

use Chevo\Core\DbManager\Dao\OghmaGameplayDAO;
use Chevo\Core\Entities\System\OghmaSubject;
use Chevo\Lib\PlayerName;
use Chevo\Lib\SoftFailure;
use Chevo\Managers\ConfigManager\ConfigManager;
use Chevo\Managers\ContextManager\NarrativeText;
use Chevo\Managers\OghmaManager\OghmaGameplayRules;
use Chevo\Managers\OghmaManager\OghmaGameplaySettings;
use Chevo\Managers\OghmaManager\OghmaRules;
use Chevo\Managers\WorldManager\WorldManager;
use Throwable;

final class RumorManager implements RumorManagerInterface
{
    /**
     * Returns the rumors the NPC has heard by this game time, newest first, each as {text, source}.
     *
     * $knowledgeTags are the NPC's stored Oghma knowledge tags, as retrieval reads them.
     *
     * @return array<int, array<string, mixed>>
     */
    public function rumorsFor(int $characterId, int $gamets, ?string $knowledgeTags = null): array
    {
        $config = new ConfigManager();
        if (!OghmaGameplaySettings::reachesPrompts($config) || !$config->isOn(ConfigManager::OGHMA_GAMEPLAY_NPC_LEARNS, $characterId)) {
            return [];
        }
        $limit = (int) $config->getForCharacter(ConfigManager::OGHMA_GAMEPLAY_RUMORS_IN_PROMPT, $characterId);
        if ($limit <= 0) {
            return [];
        }
        $about = OghmaSubject::about($characterId);
        $tags = OghmaRules::npcTags(implode(',', array_filter([(string) $knowledgeTags, ...$about['tags']], static fn (string $tag): bool => trim($tag) !== '')));
        $days = (int) $config->getForCharacter(ConfigManager::OGHMA_GAMEPLAY_RUMORS_MAX_AGE_DAYS, $characterId);
        $since = max(0, $gamets - $days * WorldManager::GAMETS_PER_DAY);
        try {
            $facts = OghmaGameplayDAO::readableFacts($tags, $since, $about['topics'], $limit);
        } catch (Throwable $exception) {
            // Rumors are optional: the prompt is built without them.
            SoftFailure::log('RumorManager', 'Reading the rumors', $exception);
            return [];
        }
        $rumors = [];
        foreach ($facts as $fact) {
            if ($fact['gamets'] > $gamets) {
                continue;
            }
            $text = str_replace(OghmaGameplayRules::PLAYER, PlayerName::forDisplay(), $fact['text']);
            $rumors[] = ['text' => ucfirst(NarrativeText::ago($fact['gamets'], $gamets)) . ': ' . $text, 'source' => 'oghma.gameplay'];
        }

        return $rumors;
    }
}
