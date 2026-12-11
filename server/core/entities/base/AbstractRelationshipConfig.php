<?php

/**
 * Stores what an author wrote about how one character relates to another in one playthrough.
 *
 * The key is the exact playthrough and the directed pair source → target; the
 * reverse direction is a separate row. There are no foreign keys: loading an
 * older save or deleting an NPC must neither remove these rows nor be blocked
 * by them, so a row can outlive its characters or its playthrough. Every
 * write goes through RelationshipConfigDAO, which checks the revision; the
 * length, range and revision checks exist only in the migration.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\Base;

use DateTimeImmutable;
use Doctrine\ORM\Mapping as ORM;

#[ORM\Entity]
#[ORM\Table(name: 'core_relationship_config')]
class AbstractRelationshipConfig
{
    #[ORM\Id]
    #[ORM\Column(name: 'playthrough_id', type: 'guid')]
    protected string $playthroughId;

    #[ORM\Id]
    #[ORM\Column(name: 'source_character_id', type: 'integer')]
    protected int $sourceCharacterId;

    #[ORM\Id]
    #[ORM\Column(name: 'target_character_id', type: 'integer')]
    protected int $targetCharacterId;

    #[ORM\Column(name: 'relation_detail', type: 'text', options: ['default' => ''])]
    protected string $relationDetail = '';

    #[ORM\Column(name: 'custom_info', type: 'text', options: ['default' => ''])]
    protected string $customInfo = '';

    // Never part of a prompt; see RelationshipConfigDAO::readPromptSafe().
    #[ORM\Column(name: 'private_notes', type: 'text', options: ['default' => ''])]
    protected string $privateNotes = '';

    #[ORM\Column(name: 'automatic_updates_locked', type: 'boolean', options: ['default' => false])]
    protected bool $automaticUpdatesLocked = false;

    #[ORM\Column(name: 'baseline_affinity', type: 'integer', options: ['default' => 0])]
    protected int $baselineAffinity = 0;

    #[ORM\Column(name: 'baseline_type', type: 'text', options: ['default' => 'neutral'])]
    protected string $baselineType = 'neutral';

    // Moves on with every change; an edit must name the current value.
    #[ORM\Column(type: 'bigint')]
    protected int $revision;

    // The revision at which the baseline affinity last changed, 0 while it never left its default.
    #[ORM\Column(name: 'affinity_baseline_revision', type: 'bigint', options: ['default' => 0])]
    protected int $affinityBaselineRevision = 0;

    // The revision at which the baseline type last changed, 0 while it never left its default.
    #[ORM\Column(name: 'type_baseline_revision', type: 'bigint', options: ['default' => 0])]
    protected int $typeBaselineRevision = 0;

    // Set to revision when this exact pair was explicitly removed; null on every ordinary authored row.
    #[ORM\Column(name: 'removed_at_revision', type: 'bigint', nullable: true)]
    protected ?int $removedAtRevision = null;

    // Authored last / best / worst memory and optional deltas. Not detail, notes, or gameplay text.
    /** @var array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null} */
    #[ORM\Column(type: 'json', options: ['jsonb' => true, 'default' => '{"last":"","best":"","worst":"","best_delta":null,"worst_delta":null}'])]
    protected array $signals = [
        'last' => '',
        'best' => '',
        'worst' => '',
        'best_delta' => null,
        'worst_delta' => null,
    ];

    #[ORM\Column(name: 'created_at', type: 'datetime_immutable')]
    protected DateTimeImmutable $createdAt;

    #[ORM\Column(name: 'updated_at', type: 'datetime_immutable')]
    protected DateTimeImmutable $updatedAt;
}
