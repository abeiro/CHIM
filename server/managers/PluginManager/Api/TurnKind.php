<?php

/**
 * The kinds of AI turn the dialogue hooks report through turnKind().
 *
 * dialogue.context.sections, dialogue.prompt.messages and dialogue.reply.completed
 * fire on every AI turn and say which kind it is. A minor API version may add a
 * kind; a plugin treats an unknown kind like the closest known one, or skips it.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager\Api;

final class TurnKind
{
    // The player spoke, including the NPC's answer to an action result or a Soulgaze capture the player started.
    public const PLAYER = 'player';
    // An NPC answers another NPC in a Rechat exchange.
    public const RECHAT = 'rechat';
    // A companion's comment after a fight.
    public const COMPANION = 'companion';
    // An idle line from an NPC nobody spoke to.
    public const BORED = 'bored';
    // A comment on a core game event.
    public const EVENT_COMMENT = 'event_comment';
    // An NPC's comment on a quest objective.
    public const QUEST_COMMENT = 'quest_comment';
    // A turn a plugin started (game()->startTurn() or a followUp()) or the game asked for it (CHIM_API.RequestTurn),
    // short or full.
    public const PLUGIN_TURN = 'plugin_turn';
    // A narrator line.
    public const NARRATOR = 'narrator';
    // A Director instruction or a Director scene.
    public const DIRECTOR = 'director';
    // A combat bark: one short shout during a fight (API 1.6).
    public const BARK = 'bark';
    // An NPC greeting the player as they pass (API 1.6).
    public const GREETING = 'greeting';

    public const ALL = [
        self::PLAYER, self::RECHAT, self::COMPANION, self::BORED, self::EVENT_COMMENT, self::QUEST_COMMENT,
        self::PLUGIN_TURN, self::NARRATOR, self::DIRECTOR, self::BARK, self::GREETING,
    ];
}
