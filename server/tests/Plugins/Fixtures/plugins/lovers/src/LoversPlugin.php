<?php

/**
 * Test plugin used by tests/Plugins and tests/BglManager: a Background Life action for spouses and lovers.
 */
declare(strict_types=1);

namespace ExtFixtures\Lovers;

use Chim\Managers\PluginManager\Api\Hooks;
use Chim\Managers\PluginManager\Api\Payload\BglActionChosenPayload;
use Chim\Managers\PluginManager\Api\Payload\BglActionsPayload;
use Chim\Managers\PluginManager\Api\PluginInterface;
use Chim\Managers\PluginManager\Api\PluginRegistrar;
use Chim\Tests\Plugins\Support\FixtureLog;

final class LoversPlugin implements PluginInterface
{
    /**
     * Offers make_love to a pair that are spouses or lovers, and an action named like core's, which core drops.
     */
    public function register(PluginRegistrar $registrar): void
    {
        FixtureLog::$registered[] = 'lovers';
        $registrar->filter(Hooks::BGL_ACTIONS_OFFER, static function (BglActionsPayload $payload): BglActionsPayload {
            FixtureLog::$events[] = 'lovers:offer:' . $payload->context->occasion;
            $context = $payload->context;
            $payload = $payload->offer('travel', 'Taken by core: dropped.');
            if ($context->partnerCharacterId === null || !($context->kinship() === 'spouse' || $context->hasLabel(['Lover']))) {
                return $payload;
            }

            return $payload->offer('make_love', "{$context->name} and {$context->partnerName} make love.", ['mood' => 'How it felt, in two words.']);
        });
        $registrar->filter(Hooks::BGL_ACTION_CHOSEN, static function (BglActionChosenPayload $payload): BglActionChosenPayload {
            FixtureLog::$events[] = 'lovers:chosen:' . $payload->name;
            if ($payload->name !== 'make_love') {
                return $payload->refuse('unknown_action');
            }
            $mood = $payload->arguments['mood'] ?? 'tender';

            return $payload->record("{$payload->context->name} and {$payload->context->partnerName} spent a {$mood} hour together.");
        });
    }
}
