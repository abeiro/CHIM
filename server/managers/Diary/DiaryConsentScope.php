<?php

/**
 * Names the kind of automatic diary an author writes, and the consent it needs.
 *
 * party_wait follows ConfigManager::DIARY_AUTO_WAIT; nearby_wait and nearby_sleep follow DIARY_AUTO_NEARBY;
 * all three also need DIARY_AUTO_ENABLED (WaitDiaries::settingConsent()). Each scope has its own consent digest.
 * core_wait_diary_consent still stores the per-playthrough grants of each scope, but the writer no longer reads them.
 */
declare(strict_types=1);

namespace Chim\Managers\Diary;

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
