<?php

/**
 * Writes an opted-in NPC's individual memory bank from visible raw context, with the summary connector.
 *
 * The switch is that NPC's extended_data.individual_memory_enabled alone.
 * Missing, empty and PHP-empty values are off, and a profile or global value
 * is never read. While it is off this worker stores nothing.
 * A batch waits until INDIVIDUAL_THRESHOLD closed context windows after the
 * NPC's own cursor each contain an event that NPC can see. One run stores at
 * most INDIVIDUAL_MAX_BATCHES summaries per NPC. The summary's game time is
 * the end of the last window in the batch, which is the next cursor, so a
 * save load that deletes that summary also reopens only the source that remains.
 * The prompt is the visible raw events, not the shared context summary. The
 * call uses the same summary connector as memory-context. That connector is
 * read when the batch is captured and again immediately before the paid call,
 * and the call uses that same connector. A batch that fails waits on its
 * WorkerUnit key before another paid call. The row is an ordinary core_memory
 * the embedding worker already indexes.
 */
declare(strict_types=1);

namespace Chevo\Workers\IndividualMemory;

use Chevo\Core\DbManager\Dao\MemoryDAO;
use Chevo\Core\DbManager\Database;
use Chevo\Core\Entities\System\Memory;
use Chevo\Core\Entities\System\Npc;
use Chevo\Core\Entities\System\Playthrough;
use Chevo\Core\Entities\System\WorkerUnit;
use Chevo\Lib\Logger;
use Chevo\Managers\ConfigManager\ConfigManager;
use Chevo\Managers\ContextManager\ContextEventType;
use Chevo\Managers\ContextManager\ContextManager;
use Chevo\Managers\ContextManager\EventTypeRegistry;
use Chevo\Managers\PromptManager\PromptWording;
use Chevo\Managers\WorldManager\WorldManager;
use Chevo\Workers\LlmTextCompletion;
use Chevo\Workers\MemoryContext\MemoryContextWorker;
use Chevo\Workers\TextCompletion;
use Chevo\Workers\WorkerInterface;
use Chevo\Workers\WorkerLimits;
use Chevo\Workers\WorkerReport;
use Closure;
use RuntimeException;
use Throwable;

final class IndividualMemoryWorker implements WorkerInterface
{
    public const NAME = 'memory-individual';

    // Donor default: three eligible source windows, and at most three batches per NPC per compaction.
    public const THRESHOLD = 3;
    public const MAX_BATCHES = 3;

    /**
     * Uses the given completion, or else the stored context-summary connector.
     *
     * The connector closures are the capture-time and pre-call reads. Tests pass
     * them. A run leaves them empty and reads the stored summary connector.
     *
     * @param null|Closure(int): TextCompletion $completionFor
     * @param null|Closure(): (?int) $summaryConnectorId
     */
    public function __construct(
        private readonly ?TextCompletion $completion = null,
        private readonly string $templateDirectory = __DIR__ . '/templates',
        private readonly ?EventTypeRegistry $eventTypes = null,
        private readonly ?Closure $completionFor = null,
        private readonly ?Closure $summaryConnectorId = null,
    ) {
    }

    /**
     * Returns the worker's command-line name.
     */
    public function name(): string
    {
        return self::NAME;
    }

    /**
     * Describes the worker for "bin/worker.php list".
     */
    public function description(): string
    {
        return 'Summarizes visible raw context into each opted-in NPC\'s own memory bank (LLM).';
    }

    /**
     * Counts the batches waiting for NPCs whose own bank is on, at most MAX_BATCHES each.
     */
    public function pendingUnits(): int
    {
        $playthroughId = Playthrough::findActiveId();
        if ($playthroughId === null) {
            return 0;
        }
        $pending = 0;
        foreach ($this->enabledCharacters() as $characterId) {
            $visibility = $this->visibility($characterId);
            $windows = MemoryDAO::countIndividualSourceWindows(
                $playthroughId,
                $characterId,
                $visibility['visible'],
                $visibility['party'],
                $visibility['everyone']
            );
            $pending += min(self::MAX_BATCHES, intdiv($windows, self::THRESHOLD));
        }

        return $pending;
    }

    /**
     * Stores up to MAX_BATCHES bank summaries per opted-in NPC, oldest source first.
     *
     * Each batch is captured with the timeline control values, summarized with
     * no transaction open, and stored only while the flag, the NPC identity,
     * the summary connector and the captured visible events still hold.
     * A batch whose WorkerUnit key is still waiting is not sent again.
     */
    public function run(WorkerLimits $limits): WorkerReport
    {
        $playthroughId = Playthrough::findActiveId();
        if ($playthroughId === null) {
            return WorkerReport::idle(self::NAME, 'no active playthrough');
        }
        if ($this->completion === null && $this->completionFor === null && $this->summaryConnectorId === null
            && ConfigManager::storedMemorySummaryConnectorId() === null) {
            return WorkerReport::idle(self::NAME, 'no stored summary connector');
        }

        $report = new WorkerReport(self::NAME);
        $waiting = WorkerUnit::findWaitingKeys(self::NAME);
        $attempted = 0;
        foreach ($this->enabledCharacters() as $characterId) {
            if ($limits->reached($attempted)) {
                break;
            }
            if (!WorkerUnit::tryLock(self::NAME, $characterId)) {
                $report->unitsSkipped++;
                continue;
            }
            try {
                $batches = 0;
                while ($batches < self::MAX_BATCHES && !$limits->reached($attempted)) {
                    $capture = null;
                    $unitKey = "npc:{$characterId}";
                    try {
                        $capture = $this->capture($characterId);
                        if ($capture['playthrough_id'] !== $playthroughId) {
                            $report->unitsSkipped++;
                            break 2;
                        }
                        $work = $capture['input'];
                        if (!is_array($work)) {
                            break;
                        }
                        $unitKey = (string) $work['source_key'];
                        if (in_array($unitKey, $waiting, true)) {
                            $report->unitsSkipped++;
                            break;
                        }
                        if (!$this->stillEnabled($characterId)) {
                            break;
                        }
                        $attempted++;
                        $batches++;
                        $stored = $this->summarize($capture);
                        if ($stored === null) {
                            $report->unitsSkipped++;
                            break 2;
                        }
                        if ($stored) {
                            $report->unitsDone++;
                        } else {
                            $report->unitsSkipped++;
                            break;
                        }
                    } catch (Throwable $exception) {
                        $recorded = $capture === null || $capture['input'] === null
                            ? ['outcome' => Playthrough::REJECTED]
                            : Playthrough::withCurrentWorkerCapture(
                                $capture,
                                static fn () => WorkerUnit::recordFailure(self::NAME, $unitKey, $exception->getMessage())
                            );
                        $report->addFailure($unitKey, $exception->getMessage());
                        Logger::log(Logger::ERROR, 'IndividualMemoryWorker', "NPC {$characterId} failed: {$exception->getMessage()}"
                            . ($recorded['outcome'] === Playthrough::ACCEPTED ? '' : ' (not recorded: the load changed)'));
                        break;
                    }
                }
            } finally {
                WorkerUnit::unlock(self::NAME, $characterId);
            }
        }

        return $report->finish($this->pendingUnits());
    }

    /**
     * Captures one batch and the prompt built only from its visible events.
     *
     * @return array<string, mixed>
     */
    private function capture(int $characterId): array
    {
        return Playthrough::captureWorkerControl(function (array $control) use ($characterId): ?array {
            if ($control['playthrough_id'] === null) {
                return null;
            }
            $visibility = $this->visibility($characterId);
            $work = MemoryDAO::captureIndividualBank(
                (string) $control['playthrough_id'],
                $characterId,
                $visibility['visible'],
                $visibility['party'],
                $visibility['everyone'],
                self::THRESHOLD
            );
            if ($work === null) {
                return null;
            }

            return $work + [
                'messages' => $this->messages($work),
                'connector_id' => $this->currentSummaryConnectorId(),
            ];
        });
    }

    /**
     * Summarizes one captured batch. Null when the load changed, false when the inputs changed, true when stored.
     *
     * The connector is read again here, immediately before the paid call, and
     * the completion is the one for that same id. A different id makes no call.
     *
     * @param array<string, mixed> $capture
     */
    private function summarize(array $capture): ?bool
    {
        $work = $capture['input'];
        $connectorId = $this->currentSummaryConnectorId();
        if ($connectorId !== ($work['connector_id'] ?? null)) {
            return false;
        }
        $completion = $this->completionForConnector(is_int($connectorId) ? $connectorId : null);
        if ($completion === null) {
            return false;
        }
        $answer = $completion->complete($work['messages'], true, [
            'purpose' => 'worker.' . self::NAME,
            'request_id' => $work['source_key'],
        ]);
        $episode = MemoryContextWorker::parseEpisodes($answer)[0];
        $published = Playthrough::withCurrentWorkerCapture($capture, function () use ($capture, $work, $episode): bool {
            if ($this->currentSummaryConnectorId() !== $work['connector_id']) {
                return false;
            }
            if (!$this->stillEnabled((int) $work['character_id'])) {
                return false;
            }
            $visibility = $this->visibility((int) $work['character_id']);
            if ($visibility['visible'] !== $work['visible_types']
                || $visibility['party'] !== $work['party_types']
                || $visibility['everyone'] !== $work['everyone_types']) {
                return false;
            }
            $stored = MemoryDAO::commitIndividualBank((string) $capture['playthrough_id'], $this->bankWork($work), $episode);
            if ($stored) {
                WorkerUnit::clear(self::NAME, (string) $work['source_key']);
            }

            return $stored;
        });

        return $published['outcome'] === Playthrough::ACCEPTED ? $published['result'] : null;
    }

    /**
     * Returns the captured bank fields without the prompt, so publication compares the source and not the rendered text.
     *
     * @param array<string, mixed> $work
     * @return array<string, mixed>
     */
    private function bankWork(array $work): array
    {
        unset($work['messages'], $work['connector_id']);

        return $work;
    }

    /**
     * Builds the summary prompt from the NPC's biography and the visible raw lines only.
     *
     * @param array<string, mixed> $work
     * @return list<array{role: string, content: string}>
     */
    private function messages(array $work): array
    {
        $name = (string) $work['name'];
        $bio = $this->biography($work);
        $values = ['{{npc}}' => $name, '{{bio}}' => $bio === '' ? '- (none)' : $bio];
        $messages = [['role' => 'system', 'content' => PromptWording::worker('individual_memory', $this->template('system'), $values)]];
        $previous = trim((string) $work['previous']);
        if ($previous !== '') {
            $messages[] = ['role' => 'user', 'content' => "#PREVIOUS NPC MEMORY SUMMARY#\n{$previous}\n#END OF PREVIOUS NPC MEMORY SUMMARY#"];
        }
        $history = implode("\n", array_map(
            fn (array $event): string => $this->describe($event, $work['names']),
            $work['events']
        ));
        $messages[] = ['role' => 'user', 'content' => "#NPC EVENT HISTORY#\n{$history}\n#END OF NPC EVENT HISTORY#"];
        $messages[] = ['role' => 'user', 'content' => strtr(
            "Write one memory for {$name} as JSON {\"memories\":[{\"summary\":\"...\",\"tags\":[],\"emotion\":\"...\",\"importance\":0.5,\"type\":\"experience\"}]}\n"
            . 'Emotions: {{emotions}}. Types: {{types}}.',
            ['{{emotions}}' => implode(', ', Memory::EMOTIONS), '{{types}}' => implode(', ', Memory::TYPES)]
        )];

        return $messages;
    }

    /**
     * Returns the biography lines the donor summary shows for this NPC.
     *
     * @param array<string, mixed> $work
     */
    private function biography(array $work): string
    {
        $goals = $this->goalsText((string) $work['goals']);
        $lines = [];
        foreach (['core' => 'Core', 'bio' => 'Static Bio', 'personality' => 'Personality', 'speechstyle' => 'Speech Style'] as $field => $label) {
            $value = trim((string) $work[$field]);
            if ($value !== '') {
                $lines[] = "- {$label}: {$value}";
            }
        }
        if ($goals !== '') {
            $lines[] = "- Goals: {$goals}";
        }

        return implode("\n", $lines);
    }

    /**
     * Reads structured or plain goals as one line.
     */
    private function goalsText(string $goals): string
    {
        $trimmed = trim($goals);
        if ($trimmed === '' || $trimmed === 'null') {
            return '';
        }
        $decoded = json_decode($trimmed, true);
        if (!is_array($decoded)) {
            return $trimmed;
        }
        $parts = [];
        foreach ($decoded as $goal) {
            if (is_string($goal) && trim($goal) !== '') {
                $parts[] = trim($goal);
            } elseif (is_array($goal) && is_string($goal['text'] ?? null) && trim($goal['text']) !== '') {
                $parts[] = trim($goal['text']);
            }
        }

        return implode('; ', $parts);
    }

    /**
     * Writes one visible event as a dated raw line.
     *
     * @param array<string, mixed> $event
     * @param array<int, ?string> $names
     */
    private function describe(array $event, array $names): string
    {
        $payload = json_decode((string) $event['payload'], true);
        $payload = is_array($payload) ? $payload : [];
        $text = is_string($payload['text'] ?? null) ? $payload['text'] : '';
        $description = is_string($payload['description'] ?? null) ? $payload['description'] : '';
        $body = $text !== '' ? $text : ($description !== '' ? $description : (string) $event['event_type']);
        $speaker = $this->speakerName($event, $names);
        $clock = WorldManager::clock((int) $event['gamets']);

        return "[{$clock['date']}, {$clock['time']}] " . ($speaker === null ? $body : "{$speaker}: {$body}");
    }

    /**
     * Returns the speaker's name for a dialogue line, or null when the event has no speaker.
     *
     * @param array<string, mixed> $event
     * @param array<int, ?string> $names
     */
    private function speakerName(array $event, array $names): ?string
    {
        if (!in_array((string) $event['event_type'], ['dialogue', 'ambient_dialogue', 'menu_dialogue'], true)) {
            return null;
        }
        $payload = json_decode((string) $event['payload'], true);
        if (is_array($payload) && is_string($payload['speaker_name'] ?? null) && $payload['speaker_name'] !== '') {
            return $payload['speaker_name'];
        }
        $present = json_decode((string) $event['present'], true);
        foreach (is_array($present) ? $present : [] as $entry) {
            if (!is_array($entry) || ($entry['role'] ?? null) !== 'speaker') {
                continue;
            }
            if (isset($entry['player'])) {
                return 'Player';
            }
            if (is_int($entry['character_id'] ?? null)) {
                return $names[$entry['character_id']] ?? null;
            }
        }

        return null;
    }

    /**
     * Returns the event types this NPC can witness, using the same switches as compact scene history.
     *
     * Types that must never become memories stay out, so a private thought or a recall cannot enter the bank.
     *
     * @return array{visible: list<string>, party: list<string>, everyone: list<string>}
     */
    private function visibility(int $characterId): array
    {
        $config = new ConfigManager();
        $never = array_map(static fn (ContextEventType $type): string => $type->value, ContextEventType::NEVER_SUMMARIZED);
        $visible = [];
        foreach (ContextManager::SPOKEN_EVENT_TYPES as $type) {
            $switch = ContextManager::SPOKEN_SWITCHES[$type] ?? null;
            if (!in_array($type, $never, true) && ($switch === null || $config->isOn($switch, $characterId))) {
                $visible[] = $type;
            }
        }
        $party = [];
        foreach (ContextManager::SWITCHED_EVENT_TYPES as $type => $switch) {
            if (in_array($type, $never, true) || !$config->isOn($switch, $characterId)) {
                continue;
            }
            $visible[] = $type;
            $party[] = $type;
        }
        foreach (($this->eventTypes ?? EventTypeRegistry::createDefault())->offeredPluginTypes() as $type) {
            if (!in_array($type, $never, true)) {
                $visible[] = $type;
                $party[] = $type;
            }
        }
        $everyone = array_values(array_intersect(ContextManager::EVERYONE_EVENT_TYPES, $visible));

        return ['visible' => array_values(array_unique($visible)), 'party' => array_values(array_unique($party)), 'everyone' => $everyone];
    }

    /**
     * Returns the character IDs whose own bank flag is on, narrators excluded.
     *
     * @return list<int>
     */
    private function enabledCharacters(): array
    {
        $rows = Database::getEntityManager()->getConnection()->fetchFirstColumn(
            'SELECT character_id FROM core_npc WHERE ' . MemoryDAO::individualFlagSql('core_npc')
            . " AND canonical_name <> 'The Narrator' ORDER BY character_id"
        );

        return array_map('intval', $rows);
    }

    /**
     * Tells whether this NPC's flag is still on. A failed read is off, so a bad row cannot widen what is stored.
     */
    private function stillEnabled(int $characterId): bool
    {
        try {
            return Npc::individualMemoryEnabled($characterId);
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'IndividualMemoryWorker', 'Reading individual memory flag failed: ' . $exception->getMessage());

            return false;
        }
    }

    /**
     * Returns the summary connector to capture and to check again before the paid call.
     */
    private function currentSummaryConnectorId(): ?int
    {
        if ($this->summaryConnectorId !== null) {
            return ($this->summaryConnectorId)();
        }

        return ConfigManager::storedMemorySummaryConnectorId();
    }

    /**
     * Returns the completion for this connector id, built at the call and not earlier.
     */
    private function completionForConnector(?int $connectorId): ?TextCompletion
    {
        if ($this->completionFor !== null && $connectorId !== null) {
            $completion = ($this->completionFor)($connectorId);
            if (!$completion instanceof TextCompletion) {
                throw new RuntimeException('Individual memory was not given a completion for connector ' . $connectorId . '.');
            }

            return $completion;
        }
        if ($this->completion !== null) {
            return $this->completion;
        }
        if ($connectorId === null) {
            return null;
        }

        return new LlmTextCompletion($connectorId);
    }

    /**
     * Reads one of the worker's prompt templates.
     */
    private function template(string $name): string
    {
        $text = @file_get_contents("{$this->templateDirectory}/{$name}.txt");
        if ($text === false) {
            throw new RuntimeException("Individual memory template '{$name}' is missing.");
        }

        return trim($text);
    }
}
