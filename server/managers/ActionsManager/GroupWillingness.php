<?php

/** Evaluates group orders privately and shares only each companion's public answer. */
declare(strict_types=1);

namespace Chim\Managers\ActionsManager;

use Chim\Core\Entities\Relationships\RelationshipPair;
use Chim\Core\Entities\System\Npc;
use Chim\Lib\Logger;
use Chim\Managers\DecisionManager\ChoiceQuestion;
use Chim\Managers\DecisionManager\TypedChoice;
use Chim\Managers\MemoryManager\DialogueIntent;
use Chim\Managers\MemoryManager\MemoryManager;
use Chim\Managers\MemoryManager\MemoryRecallQuery;
use Chim\Managers\PromptManager\PromptContextSelection;
use Chim\Workers\Relationships\RelationshipDialogue;
use Closure;
use Throwable;

final class GroupWillingness {
    private const BUDGET_MS = 5000;

    /** Only approved proposals enter here. A cancelled line publishes no decisions or orders. */
    public static function decide(
        array $orders,
        array $roster,
        array $input,
        DialogueIntent $intent,
        ?RelationshipDialogue $relationship,
        Closure $cancel,
        Closure $resolverFor,
    ): array {
        $deadline = hrtime(true) + self::BUDGET_MS * 1_000_000;
        $stop = static fn (): bool => hrtime(true) >= $deadline || $cancel();
        $names = array_column($roster, 'name', 'rid');
        $answers = [];
        foreach ($orders as $index => $order) {
            $answers[$index] = [
                'companion' => $order['name'],
                'order' => $order['action'],
                'target' => $names[$order['target']] ?? null,
                'answer' => 'unknown',
            ];
            if ($order['action'] === 'unavailable') {
                $answers[$index]['answer'] = 'unavailable';
                continue;
            }
            // Finish each request before starting the next. A slow companion must not consume another's timeout.
            if ($stop()) {
                continue;
            }
            try {
                $context = self::context($order, $answers[$index], $input, $intent, $relationship);
                $remaining = (int) (($deadline - hrtime(true)) / 1_000_000);
                if ($context === null || $remaining < ChoiceQuestion::MIN_TIMEOUT_MS || $stop()) {
                    continue;
                }
                $result = $resolverFor()?->chooseClosed(new ChoiceQuestion(
                    purpose: 'dialogue.group_willingness',
                    instruction: 'Decide only for this companion. Weigh their personality, goals, relationship with the player, '
                        . 'memories and current situation. A cooperative companion normally agrees to routine requests. '
                        . 'Refuse only for a concrete in-character reason. Missing history alone is not a reason to refuse. '
                        . 'Judge only the assigned order and target. Never choose for anyone else.',
                    context: $context,
                    options: [
                        ['id' => 'accept', 'description' => 'Willing to attempt the requested order now.'],
                        ['id' => 'refuse', 'description' => 'Would deliberately decline for an in-character reason.'],
                        ['id' => 'clarify', 'description' => 'Needs the player to clarify the instruction or target.'],
                    ],
                    fallback: 'clarify',
                    meta: ['omit_payload_logs' => true],
                    timeoutMs: min($remaining, TypedChoice::TIMEOUT_MS),
                    cancelWhen: $stop,
                ));
                // A timeout, provider failure or weak answer is never a character choice.
                if ($result?->isFromModel() && !$stop()) {
                    $answers[$index]['answer'] = $result->chosen;
                }
            } catch (Throwable $error) {
                Logger::log(Logger::WARN, 'GroupOrders', 'Companion decision unavailable: ' . $error::class);
            }
        }

        $accepted = [];
        $refusals = [];
        foreach ($orders as $index => $order) {
            if ($answers[$index]['answer'] === 'accept') {
                $accepted[] = $order;
            } elseif ($answers[$index]['answer'] === 'refuse') {
                $refusals[$order['rid']] = $order['id'];
            }
        }
        return $cancel() ? [[], [], []] : [$accepted, $answers, $refusals];
    }

    /** Read this recipient's own profile and scene. Never reuse the speaker's memory tracking state. */
    private static function context(
        array $order,
        array $answer,
        array $input,
        DialogueIntent $intent,
        ?RelationshipDialogue $relationship,
    ): ?array {
        $id = $order['id'];
        $npc = Npc::findByCharacterId($id);
        if ($npc === null) {
            return null;
        }
        $selection = PromptContextSelection::forCharacter($id);
        $profile = $npc->getPromptProfileTexts(!$selection->excludes('character.skills'));
        unset($answer['answer']);
        $text = $input['dialogue']['text'];
        $context = $answer + ['player_line' => $text];
        foreach (['short_description', 'bio', 'personality', 'goals', 'recent_developments'] as $field) {
            $section = in_array($field, ['short_description', 'bio'], true) ? 'basic_summary' : $field;
            if (!$selection->excludes('character.' . $section) && !empty($profile[$field])) {
                $context[$field] = mb_substr($profile[$field], 0, 500);
            }
        }
        if (!$selection->excludes('world')) {
            $location = $selection->excludes('world.location') ? null : ($input['location']['name'] ?? null);
            if ($location === null && !$selection->excludes('world.hold')) {
                $location = $input['location']['hold'] ?? null;
            }
            if (is_string($location)) {
                $context['location'] = mb_substr($location, 0, 128);
            }
        }
        if (!$selection->excludes('relationships')) {
            $context['attitude_to_player'] = $relationship?->effective(
                $input['playthrough_id'], $input['session_id'], new RelationshipPair($id, 'player', null)
            );
        }
        // Use the original line's memory intent and embedding. This read neither writes recall nor advances history.
        $recall = new MemoryRecallQuery(
            $input['playthrough_id'], $input['gamets'], $input['gametm'], $text, $intent, $input['gamets']
        );
        // Recall diagnostics include the player line and excerpts from other candidate memories.
        $memories = Logger::withoutLogging(static fn (): array => (new MemoryManager())->memoriesFor(
            $id, $input['gamets'], $recall, !$selection->excludes('character.middle_term_memory')
        ));
        foreach (array_slice($memories, 0, 3) as $memory) {
            $context['memories'][] = mb_substr($memory['text'], 0, 400);
        }
        return $context;
    }
}
