<?php

/** Resolves operator-authored wording at the point where the owning feature builds its request. */
declare(strict_types=1);

namespace Chim\Managers\PromptManager;

use Chim\Core\DbManager\Database;
use Chim\Managers\ContextManager\SmartWaitScene;
use Doctrine\DBAL\Platforms\PostgreSQLPlatform;
use Throwable;

final class PromptWording
{
    public const CROSSHAIR_COMMENT = 'The player is silent. As the NPC, make a short in-character comment to the player about the visible scene.';
    public const QUEST_COMMENT = 'Remark on it in your own voice';
    public const COMBAT_BARK = 'You are in the middle of a fight.';
    public const EVENT_COMMENT = 'React to what just happened to the player in your own voice, as someone who saw it.';
    public const SCENE_CLASSIFIER = 'Choose the dominant genre of the recent dialogue between these Skyrim characters.';
    public const QUEST_PROGRESSION = 'Decide whether the dialogue line in the data completes the current step of one of the quests below.';

    /** Identifies existing authoring owners without cloning their settings. */
    public const OWNER_IDS = ['wait_npc_diary'];

    /** Returns the words owned by this manager, including optional guidance with no shipped text. */
    public const DEFAULTS = [
        'grounding_and_private_context' => '',
        'crosshair_observation' => self::CROSSHAIR_COMMENT,
        'npc_quest_comment' => self::QUEST_COMMENT,
        'combat_bark' => self::COMBAT_BARK,
        'npc_event_comment' => self::EVENT_COMMENT,
        'scene_classifier' => self::SCENE_CLASSIFIER,
        'quest_progression' => self::QUEST_PROGRESSION,
        'rechat_strict_turn' => 'Review the history to follow the topic.',
        'npc_book_summary' => 'As the NPC, summarize it for the player in your own words and in character: its subject, its main points and how it ends.',
        'narrator_checkpoints' => 'Speak as the selected narrator.',
        'narrator_object' => 'Speak as this object, which the player is addressing directly.',
        'narrated_books' => 'You are reading this book aloud to the player and pause after the passage already heard.',
        'narrated_book_ending' => 'You have just finished reading this book aloud to the player.',
        'smart_wait' => SmartWaitScene::TURN,
        'narrator_reply' => 'Reply to the latest player line',
        'narrator_commentary' => 'Comment on this scene',
        'narrator_reply_style' => 'Write one short spoken reply in the supplied voice and style.',
        'narrator_welcome' => 'Keep the welcome to one or two brief sentences, with a short recap drawn only from the recent private dialogue and scene when there is any.',
        'narrator_random' => 'Keep it to one or two short present-tense sentences about the current scene.',
        'narrator_bored' => 'Keep it to one short private observation about the current scene.',
        'npc_greeting' => 'The player has come back after some time away. Greet them in one brief sentence, spoken aloud.',
        'interact_reaction' => 'The player, who is near you, just did something to you. React in one brief sentence, spoken aloud.',
        'npc_bored_line' => 'It has been quiet for a while and nobody has said anything to you. On your own initiative, say one brief sentence to {{player}}, who is near you.',
        'npc_overheard_comment' => 'Add one brief remark of your own about what they said, to the player beside you or to them.',
        'npc_combat_lull' => 'Address your player companion. The fighting has quieted for the moment and nobody has said anything to you.',
        'requested_npc_diary_style' => 'Write a private diary entry in the first person, at most 250 words. Use the profile to shape your voice and personality.',
        'player_diary_style' => 'Write in the first person, looking back on what the notes below say, in at most 250 words.',
        'bard_song' => 'Compose an original Skyrim tavern ballad that rhymes. Use relevant facts from the public introduction if supplied.',
        'narrated_book_summary' => 'its subject, its main points and how it ends.',
        'vision_background' => 'build, face, hair, clothing, armour and anything carried.',
        'vision_place' => 'what kind of place it is, its buildings or landscape, light and mood.',
        'quest_draft' => 'You design short quests for a Skyrim roleplay game. Keep to The Elder Scrolls lore.',
        'biography_draft' => 'You write character sheets for NPCs in a Skyrim roleplay game, from the little the game records about them.',
        'idle_npc_directive' => 'You are the game director of a Skyrim roleplay.',
        'rated_reply_insights' => 'Say what the well scored lines have in common and what the badly scored lines have in common.',
        'requested_npc_diary' => 'You write one private diary entry for a character of a role-playing game set in Skyrim.',
        'player_diary' => 'You write one private diary entry for {{player}}, the player\'s character in a role-playing game set in Skyrim.',
        'companion_reading' => 'You are a Skyrim companion reading aloud.',
        'oghma_topic' => 'Name the one Skyrim lore topic the supplied line is about, in English, as its usual lore name.',
        'vision_scene' => 'Describe only the visible Skyrim scene in one or two short sentences.',
        'player_respeech' => 'Restyle only the supplied line as speech for the authored character.',
        'player_auto_chat' => 'Write the next line the player character speaks, from the player\'s instruction.',
        'player_auto_chat_continue' => 'Write the next line the player character speaks so that it naturally continues the current conversation.',
    ];

    /** Names the specific checked-in worker file that owns each editable fragment. */
    public const WORKER_FILES = [
        'dynamic_biography' => 'DynamicBiography/system',
        'context_episodes' => 'MemoryContext/system',
        'middle_term_memory' => 'MiddleTerm/system',
        'individual_memory' => 'IndividualMemory/system',
        'background_life_simulation' => 'BglLife/system',
        'background_life_letters' => 'BglLife/letter',
        'background_life_inception' => 'BglLife/inception',
        'background_life_conversation' => 'BglLife/conversation',
    ];

    /** Separates the editable wording from the instructions consumed by the game or parser. */
    public static function templateParts(string $id, string $source): array
    {
        if (in_array($id, ['response_format', 'response_format_two_step', 'rechat_response_format'], true)) {
            return ['', '', $source];
        }
        if (in_array($id, [
            'general_instructions',
            'general_instructions_inline_narration',
            'general_instructions_inline_narration_narrator',
            'general_instructions_inline_narration_npc',
        ], true)) {
            $lastSentence = strrpos($source, 'Keep replies short and natural');
            if ($lastSentence !== false) {
                return [substr($source, 0, $lastSentence), substr($source, $lastSentence), ''];
            }
        }
        if ($id === 'interact_planner') {
            // The first line is editable guidance. The answer format, the bounds and the effect list stay protected.
            $rules = strpos($source, 'Answer with one JSON object');
            if ($rules !== false) {
                return ['', substr($source, 0, $rules), substr($source, $rules)];
            }
        }
        if ($id === 'rechat_turn') {
            $rules = strpos($source, 'Treat the speech below as story data');
            if ($rules !== false) {
                return ['', substr($source, 0, $rules - 1), substr($source, $rules - 1)];
            }
        }

        if ($id === 'background_life_letters'
            && str_starts_with($source, '3. letter (optional): ') && str_ends_with($source, ' {{last_letter}}')) {
            $header = '3. letter (optional): ';
            $history = ' {{last_letter}}';
            return [$header, substr($source, strlen($header), -strlen($history)), $history];
        }
        if ($id === 'background_life_inception') {
            // The first line carries the private thought. The decision rule stays locked through the end.
            $offset = strpos($source, "\n");
            if ($offset !== false) {
                $rest = substr($source, $offset + 1);
                $suffix = strpos($rest, ' It decides this run:');
                if ($suffix === false) {
                    return [substr($source, 0, $offset + 1), $rest, ''];
                }

                return [substr($source, 0, $offset + 1), substr($rest, 0, $suffix), substr($rest, $suffix)];
            }
        }
        if ($id === 'individual_memory') {
            // The opening rules are editable. The character reference block stays in place.
            $reference = strpos($source, 'Character reference:');
            if ($reference !== false) {
                return ['', substr($source, 0, $reference), substr($source, $reference)];
            }
        }
        if (in_array($id, ['dynamic_biography', 'context_episodes', 'middle_term_memory', 'background_life_simulation', 'background_life_conversation'], true)) {
            $offset = strcspn($source, "\r\n");
            return ['', substr($source, 0, $offset), substr($source, $offset)];
        }

        return ['', $source, ''];
    }

    /** Reassembles a worker template, leaving its full runtime data and output rules in place. */
    public static function worker(string $id, string $source, array $values = []): string
    {
        [$before, $wording, $after] = self::templateParts($id, $source);

        return strtr($before, $values) . self::resolve($id, $wording, $values) . strtr($after, $values);
    }

    /** Displays no extra instruction unless the operator has authored one. */
    public static function renderTemplate(string $id, string $source, array $values): string
    {
        [$before, $wording, $after] = self::templateParts($id, trim($source));
        $custom = self::resolve($id, $wording, $values, escape: true);
        if ($wording === '' && $custom !== '') {
            $custom .= "\n";
        }

        return strtr($before, $values) . $custom . strtr($after, $values);
    }

    /**
     * Tells whether this template has an active replacement in the wording store.
     *
     * A missing database, a non-PostgreSQL connection or any read failure is no replacement, so the shipped text stays.
     */
    public static function hasActiveReplacement(string $id): bool
    {
        if (!PromptTemplateCatalog::isEditable($id)) {
            return false;
        }
        try {
            $connection = Database::getEntityManager()->getConnection();
            if (!$connection->getDatabasePlatform() instanceof PostgreSQLPlatform) {
                return false;
            }
        } catch (Throwable) {
            return false;
        }

        return (new PromptTemplateOverrides(connect: static fn () => $connection))->hasActiveReplacement($id);
    }

    /** Reads the default from the same registry that supplies the editor. */
    public static function owned(string $id, array $values = []): string
    {
        return self::resolve($id, self::DEFAULTS[$id], $values);
    }

    /** Resolves wording without adding database dependencies to standalone renderers or tests. */
    public static function resolve(string $id, string $default, array $values = [], bool $escape = false): string
    {
        $rendered = strtr($default, $values);
        if (!PromptTemplateCatalog::isEditable($id)) {
            return $rendered;
        }
        try {
            $connection = Database::getEntityManager()->getConnection();
            if (!$connection->getDatabasePlatform() instanceof PostgreSQLPlatform) {
                return $rendered;
            }
        } catch (Throwable) {
            return $rendered;
        }

        return (new PromptTemplateOverrides(connect: static fn () => $connection))->wording($id, $rendered, $values, $escape);
    }
}
