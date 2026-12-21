<?php

/** Holds one captured, qualified batch and the lease for its exact source version. */
declare(strict_types=1);

namespace Chim\Workers\Relationships;

use InvalidArgumentException;

final readonly class RelationshipWork
{
    /** The source adapter owns the opaque claim and its captured revisions. */
    public function __construct(
        public string $claim,
        public int $connectorId,
        public array $lines,
        public int $affinity,
        public string $type,
        public array $witness = [],
        private ?\Chim\Drivers\Llm\ModelSlot $reservation = null
    ) {
        if ($claim === '' || $connectorId < 1 || $lines === []) {
            throw new InvalidArgumentException('Relationship work requires a claim, connector and evidence.');
        }
    }
}
