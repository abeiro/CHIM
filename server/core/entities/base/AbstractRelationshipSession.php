<?php

/**
 * Maps core_relationship_session: the single current relationship grant of the loaded session.
 *
 * The table holds at most one row, keyed by the Boolean column singleton,
 * which the database forces to true. Loading a save replaces or deletes the
 * row, and deleting it removes its proofs and batches through their cascading
 * foreign keys. RelationshipSessionDAO and RelationshipBatchDAO lock and change
 * the row with DBAL; the mapping is read-only and declares columns only.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\Base;

use Doctrine\ORM\Mapping as ORM;

#[ORM\Entity(readOnly: true)]
#[ORM\Table(name: 'core_relationship_session')]
#[ORM\UniqueConstraint(name: 'core_relationship_session_grant_id_key', columns: ['grant_id'])]
class AbstractRelationshipSession
{
    #[ORM\Id]
    #[ORM\Column(type: 'boolean', options: ['default' => true])]
    protected bool $singleton = true;

    #[ORM\Column(name: 'playthrough_id', type: 'guid')]
    protected string $playthroughId;

    #[ORM\Column(name: 'session_id', type: 'guid')]
    protected string $sessionId;

    // Created by the database on each new grant; proofs and batches refer to it.
    #[ORM\Column(name: 'grant_id', type: 'guid')]
    protected string $grantId;

    #[ORM\Column(name: 'loaded_token', type: 'guid', nullable: true)]
    protected ?string $loadedToken = null;

    // Fixed when the grant is created: whether the client sent relationship_retention, and the checkpoint used instead of loaded_token.
    #[ORM\Column(name: 'retention_requested', type: 'boolean', options: ['default' => false])]
    protected bool $retentionRequested = false;

    #[ORM\Column(name: 'retained_token', type: 'guid', nullable: true)]
    protected ?string $retainedToken = null;

    #[ORM\Column(name: 'applied_token', type: 'guid', nullable: true)]
    protected ?string $appliedToken = null;

    #[ORM\Column(name: 'offered_token', type: 'guid', nullable: true)]
    protected ?string $offeredToken = null;

    #[ORM\Column(name: 'offered_exchange', type: 'guid', nullable: true)]
    protected ?string $offeredExchange = null;

    #[ORM\Column(name: 'offered_exposed', type: 'boolean', options: ['default' => false])]
    protected bool $offeredExposed = false;
}
