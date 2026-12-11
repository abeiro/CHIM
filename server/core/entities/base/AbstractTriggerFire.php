<?php

/**
 * Maps one firing of a trigger rule in a load of a playthrough.
 *
 * A speech fire waits for a director moment or a narrator trigger until it
 * expires; a task fire is done at once. Rows are written only by TriggerDAO's
 * SQL. Migration Version20261208230000 creates the table with its checks.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\Base;

use Chevo\Core\DbManager\Types\PreciseDateTimeType;
use DateTimeImmutable;
use Doctrine\ORM\Mapping as ORM;

#[ORM\Entity(readOnly: true)]
#[ORM\Table(name: 'core_trigger_fire')]
#[ORM\Index(name: 'core_trigger_fire_cooldown_idx', columns: ['rule_id', 'cooldown_key', 'created_at'])]
#[ORM\Index(name: 'core_trigger_fire_recent_idx', columns: ['created_at'])]
class AbstractTriggerFire
{
    #[ORM\Id]
    #[ORM\GeneratedValue]
    #[ORM\Column(type: 'bigint')]
    protected ?int $id = null;

    #[ORM\Column(name: 'rule_id', type: 'integer')]
    protected int $ruleId;

    #[ORM\Column(name: 'playthrough_id', type: 'guid')]
    protected string $playthroughId;

    #[ORM\Column(name: 'session_id', type: 'guid')]
    protected string $sessionId;

    #[ORM\Column(name: 'cooldown_key', type: 'string', length: 200)]
    protected string $cooldownKey;

    #[ORM\Column(name: 'character_id', type: 'integer', nullable: true)]
    protected ?int $characterId = null;

    #[ORM\Column(name: 'event_id', type: 'bigint', nullable: true)]
    protected ?int $eventId = null;

    #[ORM\Column(type: 'string', length: 32)]
    protected string $action;

    #[ORM\Column(type: 'text')]
    protected string $text;

    #[ORM\Column(type: 'smallint')]
    protected int $priority = 0;

    #[ORM\Column(type: 'string', length: 16)]
    protected string $status;

    #[ORM\Column(type: 'string', length: 200, nullable: true)]
    protected ?string $reason = null;

    #[ORM\Column(name: 'created_at', type: PreciseDateTimeType::NAME)]
    protected DateTimeImmutable $createdAt;

    #[ORM\Column(name: 'expires_at', type: PreciseDateTimeType::NAME)]
    protected DateTimeImmutable $expiresAt;

    #[ORM\Column(name: 'used_at', type: PreciseDateTimeType::NAME, nullable: true)]
    protected ?DateTimeImmutable $usedAt = null;
}
