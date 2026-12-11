<?php

/**
 * Maps core_relationship_batch: one acknowledged exchange waiting for the relationship worker.
 *
 * A worker claims a batch with a lease (claim_id, claim_until) and at most
 * three attempts; the row disappears with its grant. Claims, retries and
 * offers are atomic DBAL statements in RelationshipBatchDAO; the mapping is
 * read-only and declares columns only.
 * The timestamp defaults are database expressions that the schema tool cannot
 * write, so test schemas create this table from its migration.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\Base;

use Chevo\Core\DbManager\Types\PreciseDateTimeType;
use DateTimeImmutable;
use Doctrine\ORM\Mapping as ORM;

#[ORM\Entity(readOnly: true)]
#[ORM\Table(name: 'core_relationship_batch')]
class AbstractRelationshipBatch
{
    #[ORM\Id]
    #[ORM\Column(name: 'grant_id', type: 'guid')]
    protected string $grantId;

    #[ORM\Id]
    #[ORM\Column(name: 'exchange_id', type: 'guid')]
    protected string $exchangeId;

    // Set by the database when the exchange is admitted; claims take the oldest first.
    #[ORM\Column(name: 'admitted_at', type: PreciseDateTimeType::NAME, insertable: false, updatable: false, options: ['default' => 'clock_timestamp()'])]
    protected DateTimeImmutable $admittedAt;

    // When the batch may next be claimed; a retry moves it later.
    #[ORM\Column(name: 'ready_at', type: PreciseDateTimeType::NAME, options: ['default' => 'clock_timestamp()'])]
    protected DateTimeImmutable $readyAt;

    #[ORM\Column(type: 'smallint', options: ['default' => 0])]
    protected int $attempts = 0;

    #[ORM\Column(name: 'claim_id', type: 'guid', nullable: true)]
    protected ?string $claimId = null;

    #[ORM\Column(name: 'claim_until', type: PreciseDateTimeType::NAME, nullable: true)]
    protected ?DateTimeImmutable $claimUntil = null;

    #[ORM\Column(name: 'offered_author_revision', type: 'bigint', nullable: true)]
    protected ?int $offeredAuthorRevision = null;

    // Revision of the source NPC's outgoing automatic-update lock when this offer was issued.
    #[ORM\Column(name: 'offered_source_lock_revision', type: 'bigint', nullable: true)]
    protected ?int $offeredSourceLockRevision = null;
}
