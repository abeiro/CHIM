<?php

/**
 * Test plugin used by tests/Plugins: notes the turnKind each every-turn dialogue hook sees.
 */
declare(strict_types=1);

namespace ExtFixtures\TurnProbe;

use Chevo\Managers\PluginManager\Api\PluginInterface;
use Chevo\Managers\PluginManager\Api\PluginRegistrar;
use Chevo\Managers\PluginManager\Api\Hooks;
use Chevo\Managers\PluginManager\Api\Payload\ContextSectionsPayload;
use Chevo\Managers\PluginManager\Api\Payload\DialogueReplyCompletedEvent;
use Chevo\Managers\PluginManager\Api\Payload\PromptMessagesPayload;
use Chevo\Tests\Plugins\Support\FixtureLog;

final class TurnProbePlugin implements PluginInterface
{
    /**
     * Registers a section that names the turn, and two handlers that note it.
     */
    public function register(PluginRegistrar $registrar): void
    {
        FixtureLog::$registered[] = 'turn-probe';
        $registrar->promptSection('turn_note', static function (ContextSectionsPayload $context): array {
            FixtureLog::$events[] = 'sections:' . $context->turnKind();

            return ['This is a <' . $context->turnKind() . '> turn.'];
        });
        $registrar->filter(Hooks::DIALOGUE_PROMPT_MESSAGES, static function (PromptMessagesPayload $prompt): PromptMessagesPayload {
            FixtureLog::$events[] = 'messages:' . $prompt->turnKind();

            return $prompt;
        });
        $registrar->on(Hooks::DIALOGUE_REPLY_COMPLETED, static function (DialogueReplyCompletedEvent $reply): void {
            FixtureLog::$events[] = 'completed:' . $reply->turnKind();
        });
    }
}
