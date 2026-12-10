<?php

/**
 * Shrine Blessings: the server half of the sample plugin in docs/extensions/examples/shrine-blessings.
 *
 * It records prayers the game reports, shows recent blessings in NPC prompts, writes the prompt of
 * the comment a nearby NPC makes, and offers NPCs a GrantBlessing action that runs in the game.
 * Docs only: this targets planned APIs (chevo extension API 1.6) and is not built.
 */
declare(strict_types=1);

namespace ShrineBlessings;

use Chevo\Lib\Logger;
use Chevo\Managers\ExtensionManager\Api\ExtensionContext;
use Chevo\Managers\ExtensionManager\Api\ExtensionInterface;
use Chevo\Managers\ExtensionManager\Api\ExtensionRegistrar;
use Chevo\Managers\ExtensionManager\Api\ExtensionRoute;
use Chevo\Managers\ExtensionManager\Api\Payload\ActionCompletedPayload;
use Chevo\Managers\ExtensionManager\Api\Payload\ApiResponse;
use Chevo\Managers\ExtensionManager\Api\Payload\ContextSectionsPayload;
use Chevo\Managers\ExtensionManager\Api\Payload\ExtensionCommentPayload;
use Chevo\Managers\ExtensionManager\Api\Payload\GameEventRecordedEvent;
use Chevo\Managers\ExtensionManager\Api\Payload\SaveEvent;

final class ShrineBlessingsExtension implements ExtensionInterface {
    private const EVENT_TYPE = 'ext.shrine-blessings.prayed';
    // gamets counts game days times 10,000,000, so one game hour is a 24th of that.
    private const GAMETS_PER_HOUR = 10000000 / 24;

    /**
     * Declares every handler: game events, the comment prompt, the prompt section, the action, saves, the route and the page.
     */
    public function register(ExtensionRegistrar $registrar): void {
        $context = $registrar->context();

        $registrar->on('game.event.recorded', fn (GameEventRecordedEvent $event) => $this->recordPrayer($context, $event));
        $registrar->filter('dialogue.extension_comment', fn (ExtensionCommentPayload $comment) => $this->writeComment($context, $comment));
        $registrar->filter('dialogue.context.sections', fn (ContextSectionsPayload $sections) => $this->addSection($context, $sections));
        $registrar->action(new GrantBlessingAction($context));
        $registrar->filter('extension.action.completed', fn (ActionCompletedPayload $done) => $this->afterBlessing($context, $done));
        $registrar->on('save.loaded', fn (SaveEvent $save) => $this->forgetFuture($context, $save));
        $registrar->route('GET', 'blessings', fn (ExtensionRoute $route) => new ApiResponse(200, ['blessings' => $this->recent($context, 50)]));
        $registrar->page('blessings', fn () => ['blessings' => $this->recent($context, 50)]);
    }

    /**
     * Stores one row per prayer, so prompts and the page can show it. Runs in the background worker.
     */
    private function recordPrayer(ExtensionContext $context, GameEventRecordedEvent $event): void {
        if ($event->eventType !== self::EVENT_TYPE) {
            return;
        }
        $database = $context->database();
        $database->execute(
            'INSERT INTO ' . $database->table('log') . ' (event_id, playthrough_id, gamets, deity, granted_by)'
                . ' VALUES (?, ?, ?, ?, NULL) ON CONFLICT (event_id) DO NOTHING',
            [$event->eventId, $event->playthroughId, $event->gamets, (string) ($event->payload['deity'] ?? 'an unknown god')],
        );
    }

    /**
     * Writes the prompt for the line the game asked for after a prayer, or skips it when switched off.
     */
    private function writeComment(ExtensionContext $context, ExtensionCommentPayload $comment): ExtensionCommentPayload {
        if ($comment->eventType !== self::EVENT_TYPE) {
            return $comment;
        }
        if ($context->setting('comment_on_prayer') !== true) {
            return $comment->skip('comments switched off');
        }
        $deity = (string) ($comment->details['deity'] ?? 'the gods');

        return $comment->withPrompt(
            "React briefly to the player praying at a shrine of {$deity}.",
            "The player just knelt at a shrine of {$deity} and received its blessing.",
            25,
        );
    }

    /**
     * Shows blessings from the last few game hours in every NPC prompt.
     */
    private function addSection(ExtensionContext $context, ContextSectionsPayload $sections): ContextSectionsPayload {
        $hours = (int) $context->setting('remember_hours');
        $since = $sections->gamets - (int) round($hours * self::GAMETS_PER_HOUR);
        $database = $context->database();
        $rows = $database->fetchAll(
            'SELECT deity, granted_by FROM ' . $database->table('log')
                . ' WHERE playthrough_id = ? AND gamets >= ? ORDER BY gamets DESC LIMIT 3',
            [$sections->playthroughId, $since],
        );
        $lines = array_map(
            static fn (array $row): string => $row['granted_by'] === null
                ? "The player carries a blessing of {$row['deity']}."
                : "{$row['granted_by']} blessed the player in the name of {$row['deity']}.",
            $rows,
        );

        return $sections->withExtensionSection('recent_blessings', $lines, 'world');
    }

    /**
     * Logs a blessing the game confirmed and lets the NPC say one line about it.
     */
    private function afterBlessing(ExtensionContext $context, ActionCompletedPayload $done): ActionCompletedPayload {
        if ($done->action !== 'GrantBlessing') {
            return $done;
        }
        if ($done->status !== 'succeeded') {
            $context->log(Logger::INFO, "GrantBlessing ended as {$done->status}: {$done->detail}");

            return $done;
        }
        $npc = $context->core()->npcs()->get($done->actorCharacterId);
        $playthrough = $context->core()->playthrough();
        if ($npc !== null && $playthrough !== null) {
            $database = $context->database();
            $database->execute(
                'INSERT INTO ' . $database->table('log') . ' (event_id, playthrough_id, gamets, deity, granted_by) VALUES (NULL, ?, ?, ?, ?)',
                [$playthrough['id'], $playthrough['gamets'], $done->detail !== '' ? $done->detail : 'the Divines', $npc['name']],
            );
        }

        return $done->followUp('Tell the player, in one short sentence, that the blessing has taken hold.');
    }

    /**
     * Removes rows a loaded save made untrue: anything recorded after the loaded moment.
     */
    private function forgetFuture(ExtensionContext $context, SaveEvent $save): void {
        $database = $context->database();
        $database->execute(
            'DELETE FROM ' . $database->table('log') . ' WHERE playthrough_id = ? AND gamets > ?',
            [$save->playthroughId, $save->gamets],
        );
    }

    /**
     * Returns the newest blessings of the active playthrough for the route and the page.
     *
     * @return list<array<string, mixed>>
     */
    private function recent(ExtensionContext $context, int $limit): array {
        $playthrough = $context->core()->playthrough();
        if ($playthrough === null) {
            return [];
        }
        $database = $context->database();

        return $database->fetchAll(
            'SELECT deity, granted_by, gamets FROM ' . $database->table('log')
                . ' WHERE playthrough_id = ? ORDER BY gamets DESC LIMIT ' . max(1, min($limit, 200)),
            [$playthrough['id']],
        );
    }
}
