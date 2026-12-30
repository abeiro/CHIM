<?php

declare(strict_types=1);

namespace ExtFixtures\Talker;

use Chim\Managers\PluginManager\Api\Hooks;
use Chim\Managers\PluginManager\Api\Payload\BglTalkActionPayload;
use Chim\Managers\PluginManager\Api\Payload\BglTalkActionsPayload;
use Chim\Managers\PluginManager\Api\PluginInterface;
use Chim\Managers\PluginManager\Api\PluginRegistrar;
use Chim\Tests\Plugins\Support\FixtureLog;

/**
 * Offers an action after a Background Life talk, and says what happened when the model chose it.
 */
final class TalkerPlugin implements PluginInterface
{
    public function register(PluginRegistrar $registrar): void
    {
        $registrar->filter(Hooks::BGL_TALK_ACTIONS, static function (BglTalkActionsPayload $talk): BglTalkActionsPayload {
            FixtureLog::$events[] = 'talker:' . json_encode([$talk->place, $talk->locationId, $talk->relations, $talk->interior]);

            return $talk->offer('share_a_meal', 'They sit down to eat together.');
        });
        $registrar->filter(Hooks::BGL_TALK_ACTION, static function (BglTalkActionPayload $talk): BglTalkActionPayload {
            return $talk->action === 'share_a_meal' && $talk->reason !== 'refuse'
                ? $talk->happened("{$talk->first['name']} and {$talk->second['name']} shared a meal.")
                : $talk->refuse('not_hungry');
        });
    }
}
