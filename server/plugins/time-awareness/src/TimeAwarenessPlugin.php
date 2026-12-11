<?php

/**
 * Time Awareness: tells NPCs how long ago they last talked to the player, as a prompt section.
 *
 * Each NPC keeps, in its core_npc.plugins_data entry, the game time of
 * its first and its last talk with the player:
 *
 *   {"time-awareness": {"first_gamets": 120000, "last_gamets": 9800000}}
 *
 * Because that entry is part of the NPC row, saving copies it and loading a
 * save restores it, so the NPC never remembers a talk from a future the
 * player discarded. A talk is recorded after the reply reached the game
 * (the deferred dialogue.reply.completed event), and the prompt section is
 * written from what was recorded before the current dialogue. An NPC with
 * no record yet, or a dialogue started by another NPC, gets no section.
 */
declare(strict_types=1);

namespace Chim\TimeAwareness;

use Chevo\Managers\PluginManager\Api\PluginContext;
use Chevo\Managers\PluginManager\Api\PluginInterface;
use Chevo\Managers\PluginManager\Api\PluginRegistrar;
use Chevo\Managers\PluginManager\Api\Hooks;
use Chevo\Managers\PluginManager\Api\Payload\ContextSectionsPayload;
use Chevo\Managers\PluginManager\Api\Payload\DialogueReplyCompletedEvent;
use Chevo\Managers\PluginManager\Api\TurnKind;

final class TimeAwarenessPlugin implements PluginInterface
{
    public const SECTION = 'time_since_last_talk';

    private PluginContext $context;

    /**
     * Adds the prompt section, right after the NPC's character description, and the handler that records each talk.
     */
    public function register(PluginRegistrar $registrar): void
    {
        $this->context = $registrar->context();
        $registrar->promptSection(self::SECTION, $this->lines(...), after: 'character');
        $registrar->on(Hooks::DIALOGUE_REPLY_COMPLETED, $this->recordTalk(...));
    }

    /**
     * Returns the sentence for this dialogue, or nothing.
     *
     * @return list<string>
     */
    public function lines(ContextSectionsPayload $context): array
    {
        if ($context->npcCharacterId === null || $context->speakerCharacterId !== null
            || ($context->npcName ?? '') === '' || ($context->speakerName ?? '') === '') {
            return [];
        }

        $talk = $this->context->npcData($context->npcCharacterId);
        if (!is_int($talk['first_gamets'] ?? null) || !is_int($talk['last_gamets'] ?? null)) {
            return [];
        }
        $text = TimeText::describe(
            $talk['first_gamets'],
            $talk['last_gamets'],
            $context->gamets,
            (string) $context->npcName,
            (string) $context->speakerName,
            (int) $this->context->setting('min_hours'),
            (string) $this->context->setting('language')
        );

        return $text === null ? [] : [$text];
    }

    /**
     * Records a talk between the player and an NPC once the reply reached the game.
     *
     * Only a reply to the player counts; comments, idle lines and other unprompted turns do not.
     */
    public function recordTalk(DialogueReplyCompletedEvent $event): void
    {
        if ($event->turnKind() !== TurnKind::PLAYER || $event->npcCharacterId === null || $event->speakerCharacterId !== null) {
            return;
        }

        $talk = $this->context->npcData($event->npcCharacterId);
        $first = is_int($talk['first_gamets'] ?? null) ? min($talk['first_gamets'], $event->gamets) : $event->gamets;
        $last = is_int($talk['last_gamets'] ?? null) ? max($talk['last_gamets'], $event->gamets) : $event->gamets;
        $this->context->setNpcData($event->npcCharacterId, ['first_gamets' => $first, 'last_gamets' => $last]);
    }
}
