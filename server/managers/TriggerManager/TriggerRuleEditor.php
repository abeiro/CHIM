<?php

/**
 * Lists, creates, replaces and deletes trigger rules for the Triggers page.
 *
 * Input is read and checked before the database is used; a refusal is a
 * fixed message that never echoes the request.
 */
declare(strict_types=1);

namespace Chevo\Managers\TriggerManager;

use Chevo\Core\Entities\System\TriggerFire;
use Chevo\Core\Entities\System\TriggerRule;
use Chevo\Managers\ConfigManager\ConfigManager;
use Doctrine\DBAL\Exception\ForeignKeyConstraintViolationException;
use InvalidArgumentException;
use JsonException;

final class TriggerRuleEditor
{
    public const MAX_BODY_BYTES = 16384;
    public const ACTIVITY_LIMIT = 50;
    public const NPC_CHOICES = 3000;

    /**
     * Reads one rule from a request body, checked.
     *
     * @return array<string, mixed>
     * @throws InvalidArgumentException
     */
    public static function readRule(string|false $body): array
    {
        if ($body === false || $body === '' || strlen($body) > self::MAX_BODY_BYTES) {
            throw new InvalidArgumentException('The rule is missing or too large.');
        }
        try {
            $input = json_decode($body, true, 8, JSON_THROW_ON_ERROR);
        } catch (JsonException) {
            throw new InvalidArgumentException('The rule is not valid JSON.');
        }
        if (!is_array($input) || array_is_list($input)) {
            throw new InvalidArgumentException('The rule must be a JSON object.');
        }

        return TriggerRuleDefinition::normalize($input);
    }

    /**
     * The page data: every rule with when it last fired, the choices the editor offers and the director switches.
     *
     * @return array<string, mixed>
     */
    public function page(): array
    {
        $last = TriggerRule::lastFired();
        $config = new ConfigManager();

        return [
            'rules' => array_map(static fn (array $rule): array => $rule + ['last_fired_at' => $last[$rule['id']] ?? null], TriggerRule::all()),
            'choices' => [
                'triggers' => TriggerRuleDefinition::triggers(),
                'actions' => TriggerRuleDefinition::ACTIONS,
                'operators' => TriggerRuleDefinition::OPERATORS,
                'cooldown_scopes' => TriggerRuleDefinition::COOLDOWN_SCOPES,
            ],
            'npcs' => TriggerRule::npcChoices(self::NPC_CHOICES),
            'limits' => ['rules' => TriggerRuleDefinition::MAX_RULES, 'conditions' => TriggerRuleDefinition::MAX_CONDITIONS],
            'director' => [
                'enabled' => $config->get(ConfigManager::DIRECTOR_ENABLED) === true,
                'auto_enabled' => $config->get(ConfigManager::DIRECTOR_AUTO_ENABLED) === true,
            ],
        ];
    }

    /**
     * The newest fires and director moments.
     *
     * @return array{fires: list<array<string, mixed>>, moments: list<array<string, mixed>>}
     */
    public function activity(): array
    {
        return TriggerFire::recentActivity(self::ACTIVITY_LIMIT);
    }

    /**
     * Stores a new rule; returns it, or a refusal message when the rule limit is reached or the NPC is unknown.
     *
     * @param array<string, mixed> $rule
     * @return array<string, mixed>|string
     */
    public function create(array $rule): array|string
    {
        if (TriggerRule::count() >= TriggerRuleDefinition::MAX_RULES) {
            return 'There are already ' . TriggerRuleDefinition::MAX_RULES . ' rules.';
        }
        try {
            $id = TriggerRule::create($rule);
        } catch (ForeignKeyConstraintViolationException) {
            return 'That NPC does not exist.';
        }

        return TriggerRule::find($id) ?? 'The rule could not be read back.';
    }

    /**
     * Replaces a rule; returns it, null when it does not exist, or a refusal message.
     *
     * @param array<string, mixed> $rule
     * @return array<string, mixed>|string|null
     */
    public function replace(int $id, array $rule): array|string|null
    {
        try {
            if (!TriggerRule::replace($id, $rule)) {
                return null;
            }
        } catch (ForeignKeyConstraintViolationException) {
            return 'That NPC does not exist.';
        }

        return TriggerRule::find($id);
    }

    /**
     * Deletes a rule and its fires; false when it did not exist.
     */
    public function delete(int $id): bool
    {
        return TriggerRule::delete($id);
    }
}
