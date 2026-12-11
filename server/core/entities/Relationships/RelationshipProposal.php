<?php

/** Validates the small set of changes a relationship evaluator can suggest. */
declare(strict_types=1);

namespace Chevo\Core\Entities\Relationships;

use InvalidArgumentException;
use JsonException;
use stdClass;

final readonly class RelationshipProposal
{
    public const MAX_DELTA = 5;
    public const MAX_SIGNIFICANCE = 100;
    public const REASON_MAX_CHARS = 240;
    public const MAX_JSON_BYTES = 1536;
    public const LAST_SEED_SIGNIFICANCE = 3;
    public const EXTREME_SIGNIFICANCE = 10;
    public const AUTOMATIC_TYPES = ['grateful', 'suspicious'];

    private const SIGNAL_TEXT_MAX_CHARS = 240;
    private const SENTENCE_TERMINATORS = '.!?。！？';

    /** Only validated model output can construct a proposal. */
    private function __construct(
        public int $delta,
        public ?string $type,
        public ?string $reason,
        public int $significance,
    ) {
    }

    /**
     * Accepts an explicit no-change or one bounded affinity change.
     *
     * Decision, delta, type, the JSON document and its size stay strict.
     * A change may include one public sentence and a signed significance.
     * An optional sentence that is not one safe sentence is left out, after
     * harmless outer space is removed. Significance must share the sign of the
     * nonzero delta and stay within -100 to 100. When it is omitted or not
     * usable, it is the delta. Errors never quote the document.
     */
    public static function fromJson(string $json): self
    {
        if (strlen($json) > self::MAX_JSON_BYTES) {
            throw new InvalidArgumentException('Relationship proposal is too large.');
        }
        try {
            $data = json_decode($json, false, 3, JSON_THROW_ON_ERROR);
        } catch (JsonException) {
            throw new InvalidArgumentException('Relationship proposal is not valid JSON.');
        }
        if (!$data instanceof stdClass || !is_string($data->decision ?? null)) {
            throw new InvalidArgumentException('Missing relationship decision.');
        }
        $fields = get_object_vars($data);
        if ($data->decision === 'no_change' && count($fields) === 1) {
            return new self(0, null, null, 0);
        }
        if ($data->decision !== 'change'
            || array_diff(array_keys($fields), ['decision', 'delta', 'type', 'reason', 'significance']) !== []
            || !is_int($data->delta ?? null)
            || $data->delta === 0
            || abs($data->delta) > self::MAX_DELTA
            || (array_key_exists('type', $fields) && !in_array($data->type, self::AUTOMATIC_TYPES, true))
        ) {
            throw new InvalidArgumentException('Invalid relationship change.');
        }
        $reason = array_key_exists('reason', $fields) ? self::optionalReason($data->reason) : null;
        $significance = array_key_exists('significance', $fields)
            ? self::checkSignificance($data->significance, $data->delta) ?? $data->delta
            : $data->delta;

        return new self($data->delta, $data->type ?? null, $reason, $significance);
    }

    /** Returns the same change with no public sentence. Delta, type and significance stay. */
    public function withoutReason(): self
    {
        if ($this->reason === null) {
            return $this;
        }

        return new self($this->delta, $this->type, null, $this->significance);
    }

    /**
     * Projects donor Last, Best and Worst for a later save.
     *
     * Last is written when it is empty or the absolute significance is at least 3.
     * Best and Worst are written only at or beyond 10 and -10, and an equal stored
     * delta may be replaced. No database is read or written. Without a reason, the
     * current object is returned unchanged.
     *
     * @param array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null} $signals
     * @return array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null}
     */
    public function projectSignals(array $signals): array
    {
        $current = self::checkStoredSignals($signals);
        if ($this->delta === 0 || $this->reason === null) {
            return $current;
        }

        return self::applyAutomaticSignal($current, $this->reason, $this->significance);
    }

    /**
     * Applies one accepted public sentence to a signal object.
     *
     * Last is replaced when it is empty or the magnitude is at least 3. Best and Worst
     * are replaced only at or beyond 10 and -10, and an equal stored delta is replaced.
     * A sentence or significance that would not have been accepted is left unused.
     * No database is read. The input object is not modified.
     *
     * @param array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null} $signals
     * @return array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null}
     */
    public static function applyAutomaticSignal(array $signals, string $reason, int $significance): array
    {
        $current = self::checkStoredSignals($signals);
        if (self::reasonProblem($reason) !== null
            || $significance === 0
            || $significance < -self::MAX_SIGNIFICANCE
            || $significance > self::MAX_SIGNIFICANCE
        ) {
            return $current;
        }
        $next = $current;
        if ($current['last'] === '' || abs($significance) >= self::LAST_SEED_SIGNIFICANCE) {
            $next['last'] = $reason;
        }
        if ($significance >= self::EXTREME_SIGNIFICANCE
            && ($current['best_delta'] === null || $significance >= $current['best_delta'])
        ) {
            $next['best'] = $reason;
            $next['best_delta'] = $significance;
        }
        if ($significance <= -self::EXTREME_SIGNIFICANCE
            && ($current['worst_delta'] === null || $significance <= $current['worst_delta'])
        ) {
            $next['worst'] = $reason;
            $next['worst_delta'] = $significance;
        }

        return $next;
    }

    /** Keeps one short public sentence. Outer space is removed. Anything unsafe is left out. */
    private static function optionalReason(mixed $reason): ?string
    {
        if (!is_string($reason) || !mb_check_encoding($reason, 'UTF-8')) {
            return null;
        }
        $trimmed = preg_replace('/\A\p{Z}+|\p{Z}+\z/u', '', $reason);
        if (!is_string($trimmed) || self::reasonProblem($trimmed) !== null) {
            return null;
        }

        return $trimmed;
    }

    /** Returns why a sentence cannot be stored, without repeating the sentence. */
    private static function reasonProblem(string $reason): ?string
    {
        if (!mb_check_encoding($reason, 'UTF-8')) {
            return 'encoding';
        }
        $length = mb_strlen($reason, 'UTF-8');
        if ($length < 2 || $length > self::REASON_MAX_CHARS || preg_match('/\p{C}/u', $reason) !== 0) {
            return 'length';
        }
        if (preg_match('/\A\s|\s\z/u', $reason) === 1) {
            return 'space';
        }
        $last = mb_substr($reason, -1, 1, 'UTF-8');
        if (!str_contains(self::SENTENCE_TERMINATORS, $last)) {
            return 'terminator';
        }
        $body = mb_substr($reason, 0, -1, 'UTF-8');
        if ($body === ''
            || preg_match('/[.!?。！？]/u', $body) === 1
            || preg_match('/[\p{L}\p{N}]/u', $body) !== 1
        ) {
            return 'sentence';
        }

        return null;
    }

    /** Returns a usable significance, or null when the optional value cannot be stored. */
    private static function checkSignificance(mixed $significance, int $delta): ?int
    {
        if (!is_int($significance)
            || $significance === 0
            || $significance < -self::MAX_SIGNIFICANCE
            || $significance > self::MAX_SIGNIFICANCE
            || ($significance > 0) !== ($delta > 0)
        ) {
            return null;
        }

        return $significance;
    }

    /**
     * Copies one authored signal object.
     *
     * The text rules match the stored object. Values are not repeated in the error.
     *
     * @return array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null}
     */
    private static function checkStoredSignals(array $signals): array
    {
        if (array_is_list($signals)
            || array_diff(array_map('strval', array_keys($signals)), ['last', 'best', 'worst', 'best_delta', 'worst_delta']) !== []
            || array_diff(['last', 'best', 'worst', 'best_delta', 'worst_delta'], array_keys($signals)) !== []
        ) {
            throw new InvalidArgumentException('Invalid relationship signals.');
        }
        $texts = [];
        foreach (['last', 'best', 'worst'] as $key) {
            $text = $signals[$key];
            if (!is_string($text)
                || !mb_check_encoding($text, 'UTF-8')
                || str_contains($text, "\0")
                || mb_strlen($text, 'UTF-8') > self::SIGNAL_TEXT_MAX_CHARS
            ) {
                throw new InvalidArgumentException('Invalid relationship signals.');
            }
            $texts[$key] = $text;
        }
        $deltas = [];
        foreach (['best_delta', 'worst_delta'] as $key) {
            $delta = $signals[$key];
            if ($delta !== null && (!is_int($delta) || $delta < -self::MAX_SIGNIFICANCE || $delta > self::MAX_SIGNIFICANCE)) {
                throw new InvalidArgumentException('Invalid relationship signals.');
            }
            $deltas[$key] = $delta;
        }

        return [
            'last' => $texts['last'],
            'best' => $texts['best'],
            'worst' => $texts['worst'],
            'best_delta' => $deltas['best_delta'],
            'worst_delta' => $deltas['worst_delta'],
        ];
    }
}
