<?php

/** Runs closed group questions through the configured decision connectors. */
declare(strict_types=1);

namespace Chim\Managers\ActionsManager;

use Chim\Drivers\Llm\Drivers\DecisionModelDriver;
use Chim\Drivers\Llm\LLMRequest;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Drivers\Llm\Logging\DatabaseLlmRequestRecorder;
use Chim\Drivers\Llm\Logging\NullLlmRequestRecorder;
use Chim\Lib\Logger;
use Chim\Managers\DecisionManager\ChoiceQuestion;
use Closure;
use Throwable;

final class GroupDecisionBatch {
    public const BUDGET_MS = 5000;

    /** Compare normalized weights across decision probabilities and chat scores. A tie never authorizes an order. */
    public static function winner(array $scores, float $floor): ?string {
        if (count($scores) < 2) {
            return null;
        }
        arsort($scores, SORT_NUMERIC);
        [$top, $second] = array_values($scores);
        return $top > $second && $top / array_sum($scores) >= $floor ? array_key_first($scores) : null;
    }

    /**
     * Return weights keyed by question and option. Retry a failed decision batch once within the same deadline.
     * $record keeps the request in the LLM request log. Only a question without private profiles may set it.
     */
    public static function ask(
        string $purpose,
        string $json,
        array $questions,
        array $connectors,
        int $deadline,
        Closure $stop,
        Closure $loadActive,
        bool $record = false,
    ): array {
        [$decisionId, $chat] = $connectors;
        if ($decisionId !== null && !$stop()) {
            try {
                $driver = LLMWrapper::forDecisionConnectorId($decisionId);
                $seconds = ($deadline - hrtime(true)) / 1e9;
                if ($seconds < ChoiceQuestion::MIN_TIMEOUT_MS / 1000 || $stop() || !$loadActive()) {
                    return [];
                }
                // Leave time for a single retry when the user has configured a chat fallback.
                return $driver->chooseMany(
                    $json, $questions, $chat === null ? $seconds : min(self::BUDGET_MS / 2000, $seconds), 16384, $stop, record: $record
                );
            } catch (Throwable $error) {
                Logger::log(Logger::WARN, 'GroupOrders', 'Group decision request failed: ' . $error::class);
            }
        }
        if ($chat === null || $stop() || !$loadActive()) {
            return [];
        }

        return self::chatWeights($chat, $purpose, $json, $questions, ($deadline - hrtime(true)) / 1e9, $stop, $record);
    }

    /** Reject ambiguous batches. An invalid or absent row cannot authorize that companion's order. */
    private static function chatWeights(
        int $chat, string $purpose, string $json, array $questions, float $seconds, Closure $stop, bool $record,
    ): array {
        if ($seconds < ChoiceQuestion::MIN_TIMEOUT_MS / 1000 || $stop()) {
            return [];
        }
        $keys = array_keys($questions);
        $rows = [];
        foreach ($questions as $key => $question) {
            $fields = array_fill_keys(array_keys($question['criteria']), ['type' => 'integer']);
            $rows[$key] = ['type' => 'object', 'properties' => $fields, 'required' => array_keys($fields), 'additionalProperties' => false];
        }
        $schema = ['type' => 'object', 'properties' => $rows, 'required' => $keys, 'additionalProperties' => false];
        $connector = LLMWrapper::fromConnectorId($chat, $record ? new DatabaseLlmRequestRecorder() : new NullLlmRequestRecorder());
        $reply = $connector->fastRequest(new LLMRequest(
            messages: [
                ['role' => 'system', 'content' => 'Return only a JSON object keyed by the exact question keys. '
                    . 'For each key give an object with integer weights from 0 to 100 for each option. '
                    . 'At least one weight per question must be positive. Questions: ' . json_encode($questions, JSON_THROW_ON_ERROR)],
                ['role' => 'user', 'content' => $json],
            ],
            stream: false, jsonMode: true,
            jsonSchema: ['name' => $purpose, 'strict' => true, 'schema' => $schema],
            connectTimeout: $seconds, readTimeout: $seconds, totalTimeout: $seconds,
            maxResponseBytes: 16384, cancelWhen: $stop,
            meta: ['purpose' => 'decision.dialogue.' . $purpose, 'omit_payload_logs' => true],
        ));
        // Accept one enclosing Markdown fence, as in ordinary choices. Keep the full object for duplicate checks.
        $content = trim($reply->content, " \t\r\n");
        if (preg_match('/\A```(?:json)?\s*(\{.*\})\s*```\z/is', $content, $match) === 1) {
            $content = $match[1];
        }
        $rows = json_decode($content, true, 16, JSON_THROW_ON_ERROR);
        if (!is_array($rows) || array_diff(array_keys($rows), $keys) || DecisionModelDriver::hasDuplicateKey($content)) {
            return [];
        }
        foreach ($rows as $key => $scores) {
            if (!is_array($scores) || count($scores) !== count($questions[$key]['criteria'])) {
                unset($rows[$key]);
                continue;
            }
            foreach ($questions[$key]['criteria'] as $option => $_) {
                $value = $scores[$option] ?? null;
                if (!is_int($value) || $value < 0 || $value > 100) {
                    unset($rows[$key]);
                    break;
                }
            }
        }
        return $rows;
    }
}
