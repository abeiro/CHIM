<?php

/**
 * Maps one trigger rule: a condition on a game event or a quiet moment and the action it starts.
 *
 * Rules are global. Rows are written only by TriggerDAO's SQL, so the mapping
 * is read-only. Migration Version20261208230000 creates the table with its
 * checks; managers/TriggerManager/README.md describes the fields.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\Base;

use Chevo\Core\DbManager\Types\PreciseDateTimeType;
use DateTimeImmutable;
use Doctrine\ORM\Mapping as ORM;

#[ORM\Entity(readOnly: true)]
#[ORM\Table(name: 'core_trigger_rule')]
#[ORM\Index(name: 'core_trigger_rule_trigger_idx', columns: ['trigger_on'])]
class AbstractTriggerRule
{
    #[ORM\Id]
    #[ORM\GeneratedValue]
    #[ORM\Column(type: 'integer')]
    protected ?int $id = null;

    #[ORM\Column(type: 'string', length: 120)]
    protected string $name;

    #[ORM\Column(type: 'boolean')]
    protected bool $enabled = true;

    #[ORM\Column(name: 'trigger_on', type: 'string', length: 120)]
    protected string $triggerOn;

    /** @var list<array<string, mixed>> */
    #[ORM\Column(type: 'json', options: ['jsonb' => true])]
    protected array $conditions = [];

    #[ORM\Column(name: 'npc_character_id', type: 'integer', nullable: true)]
    protected ?int $npcCharacterId = null;

    #[ORM\Column(name: 'location_text', type: 'string', length: 120, nullable: true)]
    protected ?string $locationText = null;

    #[ORM\Column(name: 'hour_from', type: 'smallint', nullable: true)]
    protected ?int $hourFrom = null;

    #[ORM\Column(name: 'hour_to', type: 'smallint', nullable: true)]
    protected ?int $hourTo = null;

    #[ORM\Column(type: 'smallint')]
    protected int $chance = 100;

    #[ORM\Column(name: 'cooldown_seconds', type: 'integer')]
    protected int $cooldownSeconds = 600;

    #[ORM\Column(name: 'cooldown_scope', type: 'string', length: 16)]
    protected string $cooldownScope = 'rule';

    #[ORM\Column(type: 'smallint')]
    protected int $priority = 0;

    #[ORM\Column(type: 'string', length: 32)]
    protected string $action;

    #[ORM\Column(name: 'action_text', type: 'text')]
    protected string $actionText;

    #[ORM\Column(name: 'wait_seconds', type: 'integer')]
    protected int $waitSeconds = 120;

    #[ORM\Column(name: 'created_at', type: PreciseDateTimeType::NAME)]
    protected DateTimeImmutable $createdAt;

    #[ORM\Column(name: 'updated_at', type: PreciseDateTimeType::NAME)]
    protected DateTimeImmutable $updatedAt;
}
