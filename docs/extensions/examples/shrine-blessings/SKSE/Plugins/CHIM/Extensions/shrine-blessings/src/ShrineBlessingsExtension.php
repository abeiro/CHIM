<?php

/**
 * Shrine Blessings: the server half of the sample plugin in docs/extensions/examples/shrine-blessings.
 *
 * It records prayers the game reports, shows recent blessings in NPC prompts, writes the prompt of
 * the comment a nearby NPC makes, and offers NPCs a GrantBlessing action that runs in the game.
 * Started from "php bin/extensions.php new shrine-blessings --with section,action,page,event,papyrus".
 */
declare(strict_types=1);

namespace ShrineBlessings;

use Chevo\Lib\Logger;
use Chevo\Managers\ExtensionManager\Api\ExtensionContext;
use Chevo\Managers\ExtensionManager\Api\ExtensionInterface;
use Chevo\Managers\ExtensionManager\Api\ExtensionRegistrar;
use Chevo\Managers\ExtensionManager\Api\ExtensionRoute;
use Chevo\Managers\ExtensionManager\Api\Hooks;
use Chevo\Managers\ExtensionManager\Api\Payload\ActionCompletedPayload;
use Chevo\Managers\ExtensionManager\Api\Payload\ApiResponse;
use Chevo\Managers\ExtensionManager\Api\Payload\ContextSectionsPayload;
use Chevo\Managers\ExtensionManager\Api\Payload\ExtensionCommentPayload;
use Chevo\Managers\ExtensionManager\Api\Payload\GameEventRecordedEvent;
use Chevo\Managers\ExtensionManager\Api\Payload\SaveEvent;

final class ShrineBlessingsExtension implements ExtensionInterface {
    // The context event the game half sends; extension.json declares it as "prayed".
    private const PRAYED_EVENT = 'ext.shrine-blessings.prayed';
    // gamets counts game days times 10,000,000, so one game hour is a 24th of that.
    private const GAMETS_PER_HOUR = 10000000 / 24;

    /**
     * Attaches every handler. register() runs once per PHP process and must not read the database.
     */
    public function register(ExtensionRegistrar $registrar): void {
        $context = $registrar->context();

        $registrar->on(Hooks::SAVE_LOADED, fn (SaveEvent $save) => $this->forgetFuture($context, $save));
        $registrar->filter(Hooks::DIALOGUE_CONTEXT_SECTIONS, fn (ContextSectionsPayload $sections) => $this->addSection($context, $sections));
        $registrar->on(Hooks::GAME_EVENT_RECORDED, fn (GameEventRecordedEvent $event) => $this->recordPrayer($context, $event));
        $registrar->filter(Hooks::DIALOGUE_EXTENSION_COMMENT, fn (ExtensionCommentPayload $comment) => $this->writeComment($context, $comment));
        $registrar->action(new GrantBlessingAction($context));
        $registrar->filter(Hooks::EXTENSION_ACTION_COMPLETED, fn (ActionCompletedPayload $done) => $this->afterBlessing($context, $done));
        $registrar->page('blessings', fn () => ['blessings' => $this->recent($context, 50)]);
        $registrar->route('GET', 'blessings', fn (ExtensionRoute $route) => new ApiResponse(200, ['blessings' => $this->recent($context, 50)]));
    }

    /**
     * Deletes the blessings a loaded save made untrue: those recorded after the loaded moment of that playthrough.
     */
    private function forgetFuture(ExtensionContext $context, SaveEvent $save): void {
        $database = $context->database();
        $database->execute(
            'DELETE FROM ' . $database->table('log') . ' WHERE playthrough_id = ? AND gamets > ?',
            [$save->playthroughId, $save->gamets],
        );
    }

    /**
     * Shows blessings from the last few game hours in every NPC prompt, after the world section.
     */
    private function addSection(ExtensionContext $context, ContextSectionsPayload $sections): ContextSectionsPayload {
        $hours = (int) $context->setting('remember_hours');
        $since = $sections->gamets - (int) round($hours * self::GAMETS_PER_HOUR);
        $database = $context->database();
        $rows = $database->fetchAll(
            'SELECT deity, granted_by FROM ' . $database->table('log')
                . ' WHERE playthrough_id = ? AND gamets BETWEEN ? AND ? ORDER BY gamets DESC LIMIT 3',
            [$sections->playthroughId, $since, $sections->gamets],
        );
        if ($rows === []) {
            return $sections;
        }
        $lines = array_map(
            static fn (array $row): string => $row['granted_by'] === null
                ? "The player carries a blessing of {$row['deity']}."
                : "{$row['granted_by']} blessed the player in the name of {$row['deity']}.",
            $rows,
        );

        return $sections->withExtensionSection('recent_blessings', $lines, 'world');
    }

    /**
     * Stores one row per prayer. Runs later in the extension-events worker, at least once per event.
     */
    private function recordPrayer(ExtensionContext $context, GameEventRecordedEvent $event): void {
        if ($event->eventType !== self::PRAYED_EVENT) {
            return;
        }
        // The event id makes a second delivery of the same event harmless.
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
        if ($comment->eventType !== self::PRAYED_EVENT) {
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
        // The game reports the god it cast as the detail; the NPC's name goes in the log.
        $npc = $done->actorCharacterId === null ? null : $context->core()->npcs()->get($done->actorCharacterId);
        $playthrough = $context->core()->playthrough();
        if ($playthrough !== null) {
            $database = $context->database();
            $database->execute(
                'INSERT INTO ' . $database->table('log') . ' (event_id, playthrough_id, gamets, deity, granted_by) VALUES (NULL, ?, ?, ?, ?)',
                [$playthrough['id'], $playthrough['gamets'], $done->detail !== '' ? $done->detail : 'the Divines', $npc['name'] ?? 'Someone'],
            );
        }

        return $done->followUp('Tell the player, in one short sentence, that the blessing has taken hold.');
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
