<?php

/**
 * Maps core_relationship_checkpoint: one immutable relationship state per issued token.
 *
 * Saved games keep these tokens, so a row is never rewritten or removed while
 * its playthrough exists. RelationshipCheckpointDAO writes and reads the rows
 * with DBAL (insert once, then an exact retry check); the mapping is read-only
 * and declares columns only, so the foreign key and CHECKs stay owned by
 * migration Version20261108230000. parent_token is added by Version20261128030500
 * and is null for every checkpoint issued before that column existed.
 * The timestamp defaults are database expressions that the schema tool cannot
 * write, so test schemas create this table from its migration.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\Base;

use Chevo\Core\DbManager\Types\PreciseDateTimeType;
use DateTimeImmutable;
use Doctrine\ORM\Mapping as ORM;

#[ORM\Entity(readOnly: true)]
#[ORM\Table(name: 'core_relationship_checkpoint')]
#[ORM\Index(name: 'core_relationship_checkpoint_playthrough_idx', columns: ['playthrough_id'])]
class AbstractRelationshipCheckpoint
{
    #[ORM\Id]
    #[ORM\Column(type: 'guid')]
    protected string $token;

    #[ORM\Column(name: 'playthrough_id', type: 'guid')]
    protected string $playthroughId;

    // The checkpoint this one was issued from. Null means no recorded parent, never a guessed one.
    #[ORM\Column(name: 'parent_token', type: 'guid', nullable: true)]
    protected ?string $parentToken = null;

    #[ORM\Column(name: 'history_exposed', type: 'boolean', options: ['default' => false])]
    protected bool $historyExposed = false;

    // Format version of the stored state; the database accepts only 1.
    #[ORM\Column(type: 'smallint')]
    protected int $version;

    /** @var array<string, mixed> */
    #[ORM\Column(type: 'json', options: ['jsonb' => true])]
    protected array $state;

    // Set by the database when the token is issued.
    #[ORM\Column(name: 'created_at', type: PreciseDateTimeType::NAME, insertable: false, updatable: false, options: ['default' => 'now()'])]
    protected DateTimeImmutable $createdAt;
}
