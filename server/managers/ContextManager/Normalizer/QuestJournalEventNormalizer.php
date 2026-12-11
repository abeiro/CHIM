<?php

/**
 * Handles a reading of the player's tracked quests that the game gave the followers with the player.
 *
 * The payload is complete (false when the game's reading was cut) and quests,
 * each a journal name and its displayed objectives in the journal's wording,
 * within the bounds of the plugin's reading. The only people are the
 * witnesses QuestObjectiveIngress lists from the party the game sent. A
 * reading with no quests and no party says that nobody holds the journal
 * any more. QuestObjectiveIngress is the only way the game sends one.
 */
declare(strict_types=1);

namespace Chevo\Managers\ContextManager\Normalizer;

use Chevo\Managers\ContextManager\ContextEventInput;
use Chevo\Managers\ContextManager\ContextEventType;
use Chevo\Managers\ContextManager\QuestProgressText;
use InvalidArgumentException;

final class QuestJournalEventNormalizer implements ContextEventNormalizer
{
    public const FIELDS = ['complete', 'quests'];
    // The plugin's QuestJournal bounds: objectives in all, and bytes of all objectives together.
    public const MAX_OBJECTIVES = 10;
    public const MAX_TOTAL_BYTES = 2500;

    private const UUID_PATTERN = '/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/D';

    /**
     * Returns the quest.journal type.
     */
    public function eventType(): ContextEventType
    {
        return ContextEventType::QuestJournal;
    }

    /**
     * Names both payload fields; no role has to take part in it.
     */
    public function requirements(): array
    {
        return ['payload' => self::FIELDS, 'roles' => []];
    }

    /**
     * Checks the reading and its witnesses, and that it has a request ID to recognize a retried delivery.
     *
     * @throws InvalidArgumentException When the event has a chain, a lifetime or a location, a role other
     *     than a witness, no UUID request_id, or an invalid reading.
     */
    public function normalize(ContextEventInput $input): array
    {
        if ($input->locationId !== null || $input->chainId !== null || $input->lifetimeHours !== null) {
            throw new InvalidArgumentException('A quest.journal event has no location, chain_id or lifetime_hours.');
        }
        if (array_diff(array_column($input->characters, 'role'), [QuestObjectiveEventNormalizer::WITNESS_ROLE]) !== []) {
            throw new InvalidArgumentException('The witnesses of a quest.journal event have the role ' . QuestObjectiveEventNormalizer::WITNESS_ROLE . '.');
        }
        if ($input->requestId === null || preg_match(self::UUID_PATTERN, $input->requestId) !== 1) {
            throw new InvalidArgumentException('A quest.journal event needs request_id as a lowercase UUID.');
        }
        self::canonicalPayload($input->payload);

        return ['dialogue_status' => null, 'metadata' => []];
    }

    /**
     * Checks a reading and returns it in the stored field order.
     *
     * @param array<string, mixed> $payload
     * @return array{complete: bool, quests: list<array{name: string, objectives: list<string>}>}
     * @throws InvalidArgumentException When a field is missing, extra or out of bounds.
     */
    public static function canonicalPayload(array $payload): array
    {
        $refuse = static fn (): InvalidArgumentException => new InvalidArgumentException(
            'The payload of a quest.journal event is complete (boolean) and quests, each {name, objectives}, with at most '
            . self::MAX_OBJECTIVES . ' objectives of plain text in all.'
        );
        $complete = $payload['complete'] ?? null;
        $quests = $payload['quests'] ?? null;
        if (count($payload) !== count(self::FIELDS) || !is_bool($complete) || !is_array($quests) || !array_is_list($quests)) {
            throw $refuse();
        }
        $count = 0;
        $bytes = 0;
        $canonical = [];
        foreach ($quests as $quest) {
            $name = is_array($quest) ? ($quest['name'] ?? null) : null;
            $objectives = is_array($quest) ? ($quest['objectives'] ?? null) : null;
            if (!is_array($quest) || count($quest) !== 2 || !QuestProgressText::isPlain($name, QuestProgressText::MAX_NAME_BYTES)
                || !is_array($objectives) || !array_is_list($objectives) || $objectives === []) {
                throw $refuse();
            }
            foreach ($objectives as $objective) {
                if (!QuestProgressText::isPlain($objective, QuestProgressText::MAX_OBJECTIVE_BYTES)) {
                    throw $refuse();
                }
                $count++;
                $bytes += strlen($objective);
            }
            if ($count > self::MAX_OBJECTIVES || $bytes > self::MAX_TOTAL_BYTES) {
                throw $refuse();
            }
            $canonical[] = ['name' => $name, 'objectives' => $objectives];
        }

        return ['complete' => $complete, 'quests' => $canonical];
    }
}
