<?php

/**
 * Filtered by bgl.talk.action: the model chose an action this plugin offered in bgl.talk.actions, after a
 * Background Life conversation. Only the plugin that offered it runs this filter.
 *
 * The handler decides whether it happens and says so with happened(), a sentence in the past tense that goes on
 * the conversation's summary and into the private event of the two, so both remember it and their memories, diaries
 * and the Background Life journal tell it. It answers with refuse() when it does not happen after all (a rule the
 * offer could not know); the talk is stored without it. Without an answer nothing happens.
 *
 * $first is the roster NPC and $second its partner; characterId is null for someone CHIM does not know. $summary
 * is the talk's own summary and $reason what the model gave as its reason, if anything. The filter runs in the
 * Background Life worker, nobody waits on it, but keep it quick.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Payload;

use Chim\Managers\PluginManager\Api\TurnKind;
use InvalidArgumentException;

final class BglTalkActionPayload
{
    public const MAX_TEXT = 300;

    /**
     * @param string $action The name the plugin offered.
     * @param array{characterId: int|null, name: string} $first
     * @param array{characterId: int|null, name: string} $second
     * @param string|null $happened The sentence set by happened().
     * @param string|null $refusal The reason set by refuse().
     */
    public function __construct(
        public readonly string $playthroughId,
        public readonly int $gamets,
        public readonly string $action,
        public readonly array $first,
        public readonly array $second,
        public readonly ?string $place = null,
        public readonly ?int $locationId = null,
        public readonly string $summary = '',
        public readonly ?string $reason = null,
        public readonly ?string $happened = null,
        public readonly ?string $refusal = null,
    ) {
    }

    /**
     * The turn kind of the conversation, so the filter runs as a background turn.
     */
    public function turnKind(): string
    {
        return TurnKind::BGL_CONVERSATION;
    }

    /**
     * Returns a copy that says what happened, 1 to 300 characters, in the past tense and with the two names.
     *
     * @throws InvalidArgumentException When the text is empty, too long, not UTF-8, or has control characters.
     */
    public function happened(string $text): self
    {
        $text = trim((string) preg_replace('/\s+/u', ' ', $text));
        if ($text === '' || !mb_check_encoding($text, 'UTF-8') || mb_strlen($text) > self::MAX_TEXT || preg_match('/[\x00-\x1F\x7F]/', $text) === 1) {
            throw new InvalidArgumentException('What happened is 1 to ' . self::MAX_TEXT . ' characters of valid UTF-8 without control characters.');
        }

        return new self($this->playthroughId, $this->gamets, $this->action, $this->first, $this->second, $this->place, $this->locationId,
            $this->summary, $this->reason, $text, null);
    }

    /**
     * Returns a copy that does not happen; $reason (lowercase snake_case of at most 40 characters) is logged.
     *
     * @throws InvalidArgumentException When the reason is not lowercase snake_case.
     */
    public function refuse(string $reason): self
    {
        if (preg_match('/\A[a-z][a-z0-9_]{0,39}\z/', $reason) !== 1) {
            throw new InvalidArgumentException('A refusal reason is lowercase snake_case of at most 40 characters, such as "not_today".');
        }

        return new self($this->playthroughId, $this->gamets, $this->action, $this->first, $this->second, $this->place, $this->locationId,
            $this->summary, $this->reason, null, $reason);
    }
}
