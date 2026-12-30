<?php

/**
 * Filtered by bgl.action.chosen, for the plugin whose offered action the model chose (see BglActionsPayload).
 *
 * name is the action, arguments the string fields the model filled among those offered (others are dropped, each
 * is cut to MAX_ARGUMENT characters), and context the same moment the offer saw.
 *
 * record() says what happened, as one line in the third person ("Lydia and Farkas spent the night together at
 * Breezehome."). Core stores it as a bgl.action context event for the NPC and the partner CHIM knows, so both
 * remember it, it reaches their memories and bgl.event.recorded. refuse() records nothing and logs the reason.
 * A handler that does neither records nothing. The filter runs inside a Background Life run, so it must be quick.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Payload;

use InvalidArgumentException;

final class BglActionChosenPayload
{
    public const MAX_TEXT = 1600;
    public const MAX_ARGUMENT = 300;

    /**
     * @param array<string, string> $arguments
     */
    public function __construct(
        public readonly BglActionContext $context,
        public readonly string $name,
        public readonly array $arguments = [],
        public readonly ?string $text = null,
        public readonly ?string $refusal = null,
    ) {
    }

    /**
     * Returns a copy that records what happened: one line in the third person, at most MAX_TEXT characters.
     *
     * @throws InvalidArgumentException When the text is empty or too long.
     */
    public function record(string $text): self
    {
        $text = trim($text);
        if ($text === '' || mb_strlen($text) > self::MAX_TEXT) {
            throw new InvalidArgumentException('What happened is a text of 1 to ' . self::MAX_TEXT . ' characters.');
        }

        return new self($this->context, $this->name, $this->arguments, $text, null);
    }

    /**
     * Returns a copy that records nothing; $reason, lowercase snake_case of at most 40 characters, is logged.
     *
     * @throws InvalidArgumentException When the reason is not lowercase snake_case.
     */
    public function refuse(string $reason): self
    {
        if (preg_match('/\A[a-z][a-z0-9_]{0,39}\z/', $reason) !== 1) {
            throw new InvalidArgumentException('A refusal reason is lowercase snake_case of at most 40 characters, such as "not_lovers".');
        }

        return new self($this->context, $this->name, $this->arguments, null, $reason);
    }
}
