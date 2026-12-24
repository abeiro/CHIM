<?php

/**
 * Says why a relationship build preview was not returned. Nothing is written.
 */
declare(strict_types=1);

namespace Chim\Managers\Relationships;

use RuntimeException;

final class RelationshipBuildRefused extends RuntimeException
{
    public const NOT_FOUND = 'not_found';
    public const NO_CONNECTOR = 'no_connector';
    public const NO_EVIDENCE = 'no_evidence';
    public const INVALID_OUTPUT = 'invalid_output';
    public const SCOPE_CHANGED = 'scope_changed';

    private const MESSAGES = [
        self::NOT_FOUND => 'The playthrough or source NPC was not found.',
        self::NO_CONNECTOR => 'No relationship model is configured, and there is no large tasks model to use instead.',
        self::NO_EVIDENCE => 'No visible recent history with another saved NPC was found for this NPC.',
        self::INVALID_OUTPUT => 'The model answer could not be used. Nothing was stored.',
        self::SCOPE_CHANGED => 'The visible history changed while it was being read. Nothing was stored.',
    ];

    /**
     * Creates the refusal for one of the reason constants.
     */
    public function __construct(public readonly string $reason)
    {
        parent::__construct(self::MESSAGES[$reason] ?? 'The relationship preview was not made.');
    }
}
