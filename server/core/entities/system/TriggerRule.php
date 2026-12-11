<?php

/**
 * Provides application-facing operations for trigger rules.
 *
 * Values are checked by TriggerRuleDefinition before they reach these methods.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\TriggerDAO;
use Chevo\Core\Entities\Base\AbstractTriggerRule;

class TriggerRule extends AbstractTriggerRule
{
    /**
     * Every rule, highest priority first (TriggerDAO::listRules()).
     *
     * @return list<array<string, mixed>>
     */
    public static function all(): array
    {
        return TriggerDAO::listRules();
    }

    /**
     * The enabled rules for one trigger name (TriggerDAO::enabledRules()).
     *
     * @return list<array<string, mixed>>
     */
    public static function enabledFor(string $trigger): array
    {
        return TriggerDAO::enabledRules($trigger);
    }

    /**
     * One rule, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function find(int $id): ?array
    {
        return TriggerDAO::findRule($id);
    }

    /**
     * How many rules are stored.
     */
    public static function count(): int
    {
        return TriggerDAO::countRules();
    }

    /**
     * Stores a checked rule and returns its id.
     *
     * @param array<string, mixed> $rule
     */
    public static function create(array $rule): int
    {
        return TriggerDAO::insertRule($rule);
    }

    /**
     * Replaces a rule with checked values; false when it does not exist.
     *
     * @param array<string, mixed> $rule
     */
    public static function replace(int $id, array $rule): bool
    {
        return TriggerDAO::updateRule($id, $rule);
    }

    /**
     * Deletes a rule and its fires; false when it did not exist.
     */
    public static function delete(int $id): bool
    {
        return TriggerDAO::deleteRule($id);
    }

    /**
     * When each rule last fired, by rule id.
     *
     * @return array<int, string>
     */
    public static function lastFired(): array
    {
        return TriggerDAO::lastFired();
    }

    /**
     * The NPCs a rule may be scoped to, by name, at most $limit.
     *
     * @return list<array{character_id: int, name: string}>
     */
    public static function npcChoices(int $limit): array
    {
        return TriggerDAO::npcChoices($limit);
    }
}
