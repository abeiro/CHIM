<?php

/**
 * Maps core_relationship_output_proof: one delivered dialogue segment of the current grant.
 *
 * A proof holds only hashes and origin data, never the spoken text. It is
 * keyed by its grant and message and disappears with the grant. The capped
 * insert and the ten-minute pruning stay in RelationshipSessionDAO; the
 * mapping is read-only and declares columns only.
 * The timestamp defaults are database expressions that the schema tool cannot
 * write, so test schemas create this table from its migration.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\Base;

use Chevo\Core\DbManager\Types\PreciseDateTimeType;
use DateTimeImmutable;
use Doctrine\ORM\Mapping as ORM;

#[ORM\Entity(readOnly: true)]
#[ORM\Table(name: 'core_relationship_output_proof')]
#[ORM\Index(name: 'core_relationship_output_exchange_idx', columns: ['grant_id', 'exchange_id'])]
class AbstractRelationshipOutputProof
{
    #[ORM\Id]
    #[ORM\Column(name: 'grant_id', type: 'guid')]
    protected string $grantId;

    #[ORM\Id]
    #[ORM\Column(name: 'message_id', type: 'bigint')]
    protected int $messageId;

    #[ORM\Column(name: 'exchange_id', type: 'guid')]
    protected string $exchangeId;

    #[ORM\Column(name: 'event_id', type: 'bigint')]
    protected int $eventId;

    // "source" or "target".
    #[ORM\Column(name: 'speaker_side', type: 'text')]
    protected string $speakerSide;

    #[ORM\Column(name: 'text_sha256', type: 'string', length: 64, options: ['fixed' => true])]
    protected string $textSha256;

    /** @var array<string, mixed> */
    #[ORM\Column(type: 'json', options: ['jsonb' => true])]
    protected array $origin;

    // Set by the database with the wall clock, so pruning works inside long transactions.
    #[ORM\Column(name: 'created_at', type: PreciseDateTimeType::NAME, insertable: false, updatable: false, options: ['default' => 'clock_timestamp()'])]
    protected DateTimeImmutable $createdAt;
}
