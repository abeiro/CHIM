<?php

/**
 * Names the standing consent a general automatic diary may use.
 *
 * party_wait is the grant the current party-wait writer already stores.
 * nearby_wait and nearby_sleep are separate grants for the same author.
 * None of the three stands in for another, and a party grant's digest is not rebuilt from the scope.
 *
 * Storage can record these scopes now. The writers are not changed:
 * WaitIngress::record() still queues one core_wait_diary_job for a finished sleep or wait,
 * WaitDiaryWorker::run() still calls only WaitDiaries::runJob(), and WaitDiaries still reads,
 * grants and revokes party_wait by omitting the scope. A later writer passes NearbyWait or
 * NearbySleep into RequestedDiary, and sets a claim's provenance to after_sleep only for a sleep.
 * One author still has one automatic core_npc_diary row (after_wait or after_sleep) per wait_id.
 */
declare(strict_types=1);

namespace Chevo\Managers\Diary;

use InvalidArgumentException;

enum DiaryConsentScope: string
{
    case PartyWait = 'party_wait';
    case NearbyWait = 'nearby_wait';
    case NearbySleep = 'nearby_sleep';

    /**
     * Returns the scope named by this exact value, or refuses any other text.
     */
    public static function fromExact(string $value): self
    {
        return self::tryFrom($value) ?? throw new InvalidArgumentException(
            'A diary consent scope must be party_wait, nearby_wait or nearby_sleep.'
        );
    }
}
