<?php

/**
 * The tunable numbers of the sentiments for one NPC, read from its settings.
 *
 * Every field has the proof of concept's value as default. Fields without a setting yet (combat strength, combat
 * recovery, repeated diary weight, Hirer fade) keep their defaults; adding a setting for one is one ConfigManager
 * entry and one line in forCharacter(). Changing a number never changes a model request: the requests carry only
 * the lines and diaries, so a recalculation after a change is answered from the cache.
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\WorldManager\WorldManager;
use InvalidArgumentException;

final readonly class SentimentParameters
{
    /**
     * @param float $reactionStrength Multiplier of the first interaction (4 / sqrt(n + 1) by default).
     * @param float $minimumReaction The multiplier never falls below this.
     * @param int $fadeGamets Game time for a feeling to fade from its value to zero without contact; 0 never fades.
     * @param float $combatStrength How much more a combat start weighs than a line.
     * @param float $combatRecovery Share of the remaining combat change a warm line undoes.
     * @param float $repeatedDiaryFactor Weight of a diary or thought within a game day of the previous one.
     * @param int $hirerFadeGamets Game time for the Hirer label to fade.
     * @param int $promptMinFeeling Feelings below this stay out of the prompt.
     * @param int $promptFeelings The strongest feelings named in the prompt; 0 names only the labels.
     * @param float $npcReactionStrength The reaction strength toward other NPCs (see towardNpc()).
     */
    public function __construct(
        public float $reactionStrength = SentimentRules::INITIAL_MULTIPLIER,
        public float $minimumReaction = SentimentRules::MIN_MULTIPLIER,
        public int $fadeGamets = SentimentRules::SILENCE_DECAY_GAMETS,
        public float $combatStrength = SentimentRules::COMBAT_MULTIPLIER,
        public float $combatRecovery = SentimentRules::COMBAT_RECOVERY_RATE,
        public float $repeatedDiaryFactor = SentimentRules::REPEATED_DIARY_FACTOR,
        public int $hirerFadeGamets = SentimentClassifier::HIRER_DECAY_GAMETS,
        public int $promptMinFeeling = 15,
        public int $promptFeelings = 5,
        public float $npcReactionStrength = 6.0,
    ) {
        if (!is_finite($reactionStrength) || $reactionStrength <= 0 || !is_finite($npcReactionStrength) || $npcReactionStrength <= 0 || !is_finite($minimumReaction) || $minimumReaction < 0
            || $fadeGamets < 0 || $combatStrength < 0 || $combatRecovery < 0 || $combatRecovery > 1
            || $repeatedDiaryFactor < 0 || $hirerFadeGamets <= 0 || $promptMinFeeling < 0 || $promptMinFeeling > 100
            || $promptFeelings < 0 || $promptFeelings > count(SentimentClassifier::DIMENSIONS)) {
            throw new InvalidArgumentException('A sentiment parameter is out of range.');
        }
    }

    /**
     * The parameters of one NPC: its own settings, else its profile's, NPC defaults, then Global. With $targetId (an
     * NPC -> NPC pair) the reaction strength is the NPC one (towardNpc()).
     */
    public static function forCharacter(ConfigManager $config, int $characterId, ?int $targetId = null): self
    {
        $values = $config->valuesForCharacterNow(
            $characterId,
            ConfigManager::SENTIMENTS_REACTION_STRENGTH,
            ConfigManager::SENTIMENTS_NPC_REACTION_STRENGTH,
            ConfigManager::SENTIMENTS_MIN_REACTION,
            ConfigManager::SENTIMENTS_FADE_DAYS,
            ConfigManager::SENTIMENTS_PROMPT_MIN_FEELING,
            ConfigManager::SENTIMENTS_PROMPT_FEELINGS,
        );
        $defaults = new self();
        $number = static fn (string $key, float $default): float => is_int($values[$key] ?? null) || is_float($values[$key] ?? null) ? (float) $values[$key] : $default;

        $parameters = new self(
            reactionStrength: $number(ConfigManager::SENTIMENTS_REACTION_STRENGTH, $defaults->reactionStrength),
            minimumReaction: $number(ConfigManager::SENTIMENTS_MIN_REACTION, $defaults->minimumReaction),
            fadeGamets: (int) round($number(ConfigManager::SENTIMENTS_FADE_DAYS, $defaults->fadeDays()) * WorldManager::GAMETS_PER_DAY),
            promptMinFeeling: (int) $number(ConfigManager::SENTIMENTS_PROMPT_MIN_FEELING, $defaults->promptMinFeeling),
            promptFeelings: (int) $number(ConfigManager::SENTIMENTS_PROMPT_FEELINGS, $defaults->promptFeelings),
            npcReactionStrength: $number(ConfigManager::SENTIMENTS_NPC_REACTION_STRENGTH, $defaults->npcReactionStrength),
        );

        return $targetId === null ? $parameters : $parameters->towardNpc();
    }

    /**
     * The same parameters for feelings toward another NPC: the NPC reaction strength in place of the player's. The
     * minimum reaction stays shared: with few interactions the multiplier stays far above it.
     */
    public function towardNpc(): self
    {
        return new self($this->npcReactionStrength, $this->minimumReaction, $this->fadeGamets, $this->combatStrength, $this->combatRecovery,
            $this->repeatedDiaryFactor, $this->hirerFadeGamets, $this->promptMinFeeling, $this->promptFeelings, $this->npcReactionStrength);
    }

    /**
     * The fade time in in-game days.
     */
    public function fadeDays(): float
    {
        return $this->fadeGamets / WorldManager::GAMETS_PER_DAY;
    }

    /**
     * The classifier with these parameters (the Hirer fade).
     */
    public function classifier(): SentimentClassifier
    {
        if ($this->hirerFadeGamets === SentimentClassifier::HIRER_DECAY_GAMETS) {
            return new SentimentClassifier();
        }
        $hirer = SentimentClassifier::LABEL_METADATA['Hirer'];
        $hirer['decay']['duration'] = $this->hirerFadeGamets;

        return new SentimentClassifier([], ['Hirer' => $hirer]);
    }

    /**
     * The values shown as the NPC's effective settings.
     *
     * @return array{reaction_strength: float, npc_reaction_strength: float, min_reaction: float, fade_days: float, prompt_min_feeling: int, prompt_feelings: int}
     */
    public function summary(): array
    {
        return [
            'reaction_strength' => $this->reactionStrength,
            'npc_reaction_strength' => $this->npcReactionStrength,
            'min_reaction' => $this->minimumReaction,
            'fade_days' => round($this->fadeDays(), 2),
            'prompt_min_feeling' => $this->promptMinFeeling,
            'prompt_feelings' => $this->promptFeelings,
        ];
    }
}
