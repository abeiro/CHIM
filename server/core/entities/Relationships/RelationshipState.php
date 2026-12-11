<?php

/** Applies a bounded gameplay change while keeping authored relationship fields separate. */
declare(strict_types=1);

namespace Chevo\Core\Entities\Relationships;

use InvalidArgumentException;

final readonly class RelationshipState
{
    /** Checks state read from a checkpoint before it can affect a prompt. */
    public function __construct(
        public int $affinityDelta,
        public ?string $typeOverride,
        public int $affinityBaselineRevision,
        public int $typeBaselineRevision
    ) {
        if (abs($affinityDelta) > 200
            || ($typeOverride !== null && !in_array($typeOverride, RelationshipProposal::AUTOMATIC_TYPES, true))
            || $affinityBaselineRevision < 0
            || $typeBaselineRevision < 0
        ) {
            throw new InvalidArgumentException('Invalid relationship checkpoint state.');
        }
    }

    /** Resolves each component against its own current authored baseline revision. */
    public function effective(int $affinity, string $type, int $affinityRevision, int $typeRevision): array
    {
        if ($affinityRevision === $this->affinityBaselineRevision) {
            $affinity = max(-100, min(100, $affinity + $this->affinityDelta));
        }
        if ($type === 'neutral' && $typeRevision === $this->typeBaselineRevision && $this->typeOverride !== null) {
            $type = $this->typeOverride;
        }

        return ['affinity' => $affinity, 'type' => $type];
    }

    /** Reduces one approved batch. Callers must independently recheck full author revision at publication. */
    public function apply(
        RelationshipProposal $proposal,
        int $affinity,
        string $type,
        int $affinityRevision,
        int $typeRevision,
        bool $locked
    ): self {
        if ($locked || $proposal->delta === 0) {
            return $this;
        }

        $current = $this->effective($affinity, $type, $affinityRevision, $typeRevision);
        $nextAffinity = max(-100, min(100, $current['affinity'] + $proposal->delta));
        $nextType = $current['type'] === $type ? null : $current['type'];
        if ($type === 'neutral' && $nextAffinity !== $current['affinity']) {
            if ($current['type'] === 'neutral'
                && (($proposal->type === 'grateful' && $proposal->delta > 0 && $nextAffinity >= 20)
                    || ($proposal->type === 'suspicious' && $proposal->delta < 0 && $nextAffinity <= -20))
            ) {
                $nextType = $proposal->type;
            } elseif (($nextType === 'grateful' && $nextAffinity <= 0)
                || ($nextType === 'suspicious' && $nextAffinity >= 0)
            ) {
                $nextType = null;
            }
        }

        $nextEffectiveType = $nextType ?? $type;
        if ($nextAffinity === $current['affinity'] && $nextEffectiveType === $current['type']) {
            return $this;
        }

        return new self($nextAffinity - $affinity, $nextType, $affinityRevision, $typeRevision);
    }
}
