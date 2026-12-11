<?php

/**
 * Decides what the automatic director does with one quiet moment the game reported.
 *
 * Order: the master switches, the caller's quiet check (live work, combat,
 * open scenes, the player's recent lines, the shared unprompted gate), the
 * scene budget, then the idle rules and the waiting rule fires, and only then
 * a chance-gated, budget-capped model judgement among pairs of the nearest
 * NPCs. An answer is either a skip with a reason or an offered moment: a
 * roster and a direction the game may turn into one scene, once, within
 * LIFETIME_SECONDS (api/v1/dialogue/director-scene.php with moment_id).
 *
 * The model call never runs under the caller's lock: rules are decided inside
 * it, the judgement outside it, and the quiet check and budget are read again
 * inside it before a judged moment is offered.
 */
declare(strict_types=1);

namespace Chevo\Managers\TriggerManager;

use Chevo\Core\DbManager\Dao\TriggerDAO;
use Chevo\Core\Entities\System\DirectorMoment;
use Chevo\Core\Entities\System\TriggerFire;
use Chevo\Lib\Logger;
use Chevo\Managers\ConfigManager\ConfigManager;
use Closure;

final class DirectorMoments
{
    // How long an offered moment can be turned into a scene.
    public const LIFETIME_SECONDS = 20;
    public const MAX_ROSTER = 6;
    // How many pairs of the nearest NPCs a judgement compares.
    public const ASKED_PAIRS = 4;
    // At most this many NPCs take part in a rule scene.
    public const RULE_SCENE_CAST = 3;

    public const SKIPPED = 'skipped';
    public const SCENE = 'scene';

    /** @var Closure(string): mixed */
    private Closure $setting;

    /** @var Closure(string, string): ?string */
    private Closure $quiet;

    /** @var Closure(callable): mixed */
    private Closure $withLock;

    /** @var Closure(array<string, mixed>, list<array{id: string, description: string}>): ?string */
    private Closure $judge;

    /** @var Closure(int): bool */
    private Closure $roll;

    /** @var Closure(list<int>): array<int, string> */
    private Closure $names;

    private TriggerEngine $engine;

    /**
     * @param Closure(string): mixed $setting Reads a global setting.
     * @param Closure(string, string): ?string $quiet Why the load is not quiet now, or null when it is.
     * @param Closure(callable): mixed $withLock Runs the callable under the serialized dialogue lock and returns its result.
     * @param (Closure(array<string, mixed>, list<array{id: string, description: string}>): ?string)|null $judge
     *        Asks the Decisions model; returns a chosen option id, 'none', or null when no model answered.
     * @param (Closure(int): bool)|null $roll Whether a chance in percent hits.
     * @param (Closure(list<int>): array<int, string>)|null $names NPC names by character id.
     */
    public function __construct(
        Closure $setting,
        Closure $quiet,
        Closure $withLock,
        ?Closure $judge,
        ?Closure $roll = null,
        ?Closure $names = null,
        ?TriggerEngine $engine = null,
    ) {
        $this->setting = $setting;
        $this->quiet = $quiet;
        $this->withLock = $withLock;
        $this->judge = $judge ?? static fn (): ?string => null;
        $this->roll = $roll ?? static fn (int $chance): bool => $chance >= 100 || ($chance > 0 && random_int(1, 100) <= $chance);
        $this->names = $names ?? TriggerDAO::npcNames(...);
        $this->engine = $engine ?? new TriggerEngine();
    }

    /**
     * Returns the answer for one moment: ['status' => 'skipped', 'reason' => ...] or
     * ['status' => 'scene', 'moment_id' => ..., 'roster' => [rids]].
     *
     * @param list<array{rid: string, character_id: int, distance: float, follower: bool}> $roster Nearest first.
     * @return array<string, mixed>
     */
    public function decide(string $playthroughId, string $sessionId, string $momentId, int $gamets, array $roster): array
    {
        if (($this->setting)(ConfigManager::DIRECTOR_AUTO_ENABLED) !== true) {
            return self::skip('off');
        }
        if (($this->setting)(ConfigManager::DIRECTOR_ENABLED) !== true) {
            return self::skip('director_off');
        }
        usort($roster, static fn (array $a, array $b): int => $a['distance'] <=> $b['distance']);
        $roster = array_slice($roster, 0, self::MAX_ROSTER);

        $ruled = ($this->withLock)(function () use ($playthroughId, $sessionId, $momentId, $gamets, $roster): array {
            if (DirectorMoment::exists($momentId)) {
                return self::skip('repeated');
            }
            $refusal = $this->refusal($playthroughId, $sessionId);
            if ($refusal !== null) {
                return self::skip($refusal);
            }
            $characters = array_column($roster, 'character_id');
            $this->engine->forMoment($playthroughId, $sessionId, $characters, TriggerDAO::currentLocationName($playthroughId), $gamets);

            return $this->fromRules($playthroughId, $sessionId, $momentId, $roster) ?? ['status' => 'judge'];
        });
        if (($ruled['status'] ?? null) !== 'judge') {
            return $ruled;
        }

        return $this->fromJudgement($playthroughId, $sessionId, $momentId, $gamets, $roster);
    }

    /**
     * Offers the best waiting rule fire this roster can play, or returns null.
     *
     * @param list<array{rid: string, character_id: int, distance: float, follower: bool}> $roster
     * @return array<string, mixed>|null
     */
    private function fromRules(string $playthroughId, string $sessionId, string $momentId, array $roster): ?array
    {
        $fires = TriggerFire::waiting(
            $playthroughId,
            $sessionId,
            [TriggerRuleDefinition::NPC_COMMENT, TriggerRuleDefinition::SCENE]
        );
        foreach ($fires as $fire) {
            $cast = self::castFor($fire, $roster);
            if ($cast === null || !TriggerFire::use($fire['id'], $playthroughId, $sessionId, 'moment ' . $momentId)) {
                continue;
            }
            $names = ($this->names)(array_column($cast, 'character_id'));
            $direction = self::ruleDirection($fire['action'], $fire['text'], $cast, $names);
            $this->offer($playthroughId, $sessionId, $momentId, 'rule', $fire['id'], false, $cast, $direction, 'rule ' . $fire['rule_id']);

            return self::scene($momentId, $cast);
        }

        return null;
    }

    /**
     * Asks the model whether a pair of the nearest NPCs should talk, within the chance and the hourly cap.
     *
     * @param list<array{rid: string, character_id: int, distance: float, follower: bool}> $roster
     * @return array<string, mixed>
     */
    private function fromJudgement(string $playthroughId, string $sessionId, string $momentId, int $gamets, array $roster): array
    {
        if (count($roster) < 2) {
            return self::skip('no_pair');
        }
        if (!($this->roll)((int) ($this->setting)(ConfigManager::DIRECTOR_AUTO_CHANCE))) {
            return self::skip('chance');
        }
        $budget = DirectorMoment::budget($playthroughId);
        if ($budget['judgements_last_hour'] >= (int) ($this->setting)(ConfigManager::DIRECTOR_AUTO_MAX_JUDGEMENTS_PER_HOUR)) {
            return self::skip('judgement_cap');
        }
        $names = ($this->names)(array_column($roster, 'character_id'));
        $pairs = self::pairs($roster);
        $options = [];
        foreach ($pairs as $index => $pair) {
            $options[] = [
                'id' => 'p' . ($index + 1),
                'description' => mb_substr(sprintf(
                    '%s and %s talk to each other.',
                    self::label($pair[0], $names),
                    self::label($pair[1], $names)
                ), 0, 300),
            ];
        }
        $context = [
            'location' => TriggerDAO::currentLocationName($playthroughId),
            'hour_of_day' => \Chevo\Managers\BglManager\BglNeeds::hour($gamets),
            'nearby' => array_map(static fn (array $actor): array => [
                'name' => $names[$actor['character_id']] ?? 'Someone',
                'travels_with_player' => $actor['follower'],
                'distance' => (int) round($actor['distance']),
            ], $roster),
            'recent_events' => TriggerDAO::recentEventTexts($playthroughId, 5),
        ];
        $chosen = ($this->judge)($context, $options);

        return ($this->withLock)(function () use ($playthroughId, $sessionId, $momentId, $chosen, $pairs, $names): array {
            if (DirectorMoment::exists($momentId)) {
                return self::skip('repeated');
            }
            if ($chosen === null) {
                return self::skip('no_judgement');
            }
            if (preg_match('/\Ap([1-9])\z/', $chosen, $match) !== 1 || !isset($pairs[(int) $match[1] - 1])) {
                $this->offer($playthroughId, $sessionId, $momentId, 'judgement', null, true, [], null, 'none', DirectorMoment::DECLINED);

                return self::skip('declined');
            }
            // The world may have changed during the call: check again before anything is offered.
            $refusal = $this->refusal($playthroughId, $sessionId);
            if ($refusal !== null) {
                return self::skip($refusal);
            }
            $cast = $pairs[(int) $match[1] - 1];
            $direction = sprintf(
                '%s and %s share a brief, natural exchange about something in their surroundings, their work or something '
                . 'that happened recently that both would know. They talk to each other, not to the player. Two to four short lines.',
                $names[$cast[0]['character_id']] ?? 'Someone',
                $names[$cast[1]['character_id']] ?? 'someone'
            );
            $this->offer($playthroughId, $sessionId, $momentId, 'judgement', null, true, $cast, $direction, 'judged');

            return self::scene($momentId, $cast);
        });
    }

    /**
     * Why no automatic scene may start now, or null: the caller's quiet check, then the scene gap and hourly cap.
     */
    private function refusal(string $playthroughId, string $sessionId): ?string
    {
        $reason = ($this->quiet)($playthroughId, $sessionId);
        if ($reason !== null) {
            return $reason;
        }
        $budget = DirectorMoment::budget($playthroughId);
        $gap = (int) ($this->setting)(ConfigManager::DIRECTOR_AUTO_MIN_GAP_SECONDS);
        if ($budget['since_last_scene'] !== null && $budget['since_last_scene'] < $gap) {
            return 'gap';
        }
        if ($budget['scenes_last_hour'] >= (int) ($this->setting)(ConfigManager::DIRECTOR_AUTO_MAX_PER_HOUR)) {
            return 'hour_cap';
        }

        return null;
    }

    /**
     * Stores the moment and logs the outcome.
     *
     * @param list<array{rid: string, character_id: int, distance: float, follower: bool}> $cast
     */
    private function offer(
        string $playthroughId,
        string $sessionId,
        string $momentId,
        string $source,
        ?int $fireId,
        bool $judged,
        array $cast,
        ?string $direction,
        string $reason,
        string $status = DirectorMoment::OFFERED,
    ): void {
        DirectorMoment::store(
            $momentId,
            $playthroughId,
            $sessionId,
            $source,
            $fireId,
            $judged,
            $status,
            array_map(static fn (array $actor): array => ['rid' => $actor['rid'], 'character_id' => $actor['character_id']], $cast),
            $direction,
            $reason,
            self::LIFETIME_SECONDS
        );
        Logger::log(Logger::INFO, 'DirectorMoments', sprintf('Moment %s %s (%s, %d actors)', $momentId, $status, $reason, count($cast)));
    }

    /**
     * The cast a rule fire needs from this roster, or null when the roster cannot play it now.
     *
     * A comment is one speaker: the rule's NPC, else the nearest. A scene is the
     * rule's NPC first, then the nearest others, two to RULE_SCENE_CAST actors.
     *
     * @param array<string, mixed> $fire
     * @param list<array{rid: string, character_id: int, distance: float, follower: bool}> $roster Nearest first.
     * @return list<array{rid: string, character_id: int, distance: float, follower: bool}>|null
     */
    public static function castFor(array $fire, array $roster): ?array
    {
        $wanted = $fire['character_id'] ?? null;
        $first = null;
        $others = [];
        foreach ($roster as $actor) {
            if ($first === null && is_int($wanted) && $actor['character_id'] === $wanted) {
                $first = $actor;
            } else {
                $others[] = $actor;
            }
        }
        if (is_int($wanted) && $first === null) {
            return null;
        }
        if ($first === null) {
            $first = array_shift($others);
        }
        if ($first === null) {
            return null;
        }
        if ($fire['action'] === TriggerRuleDefinition::NPC_COMMENT) {
            return [$first];
        }
        $cast = array_merge([$first], array_slice($others, 0, self::RULE_SCENE_CAST - 1));

        return count($cast) >= 2 ? $cast : null;
    }

    /**
     * The direction of a rule scene or comment, naming the cast; the rule text is the author's steer.
     *
     * @param list<array{rid: string, character_id: int, distance: float, follower: bool}> $cast
     * @param array<int, string> $names
     */
    public static function ruleDirection(string $action, string $text, array $cast, array $names): string
    {
        $who = array_map(static fn (array $actor): string => $names[$actor['character_id']] ?? 'Someone', $cast);
        $direction = $action === TriggerRuleDefinition::NPC_COMMENT
            ? sprintf('%s says one short line to the player. Direction: %s', $who[0], $text)
            : sprintf('%s share a brief exchange among themselves, not with the player, in two to four short lines. Direction: %s',
                self::listNames($who), $text);

        return mb_substr($direction, 0, 1000);
    }

    /**
     * Pairs of the nearest NPCs, nearest pairs first, at most ASKED_PAIRS.
     *
     * @param list<array{rid: string, character_id: int, distance: float, follower: bool}> $roster Nearest first.
     * @return list<array{0: array{rid: string, character_id: int, distance: float, follower: bool}, 1: array{rid: string, character_id: int, distance: float, follower: bool}}>
     */
    public static function pairs(array $roster): array
    {
        $pairs = [];
        $count = count($roster);
        for ($sum = 1; $sum < 2 * $count && count($pairs) < self::ASKED_PAIRS; $sum++) {
            for ($i = 0; $i < $count && count($pairs) < self::ASKED_PAIRS; $i++) {
                $j = $sum - $i;
                if ($j > $i && $j < $count) {
                    $pairs[] = [$roster[$i], $roster[$j]];
                }
            }
        }

        return $pairs;
    }

    /**
     * Names joined as "A, B and C".
     *
     * @param list<string> $names
     */
    private static function listNames(array $names): string
    {
        $last = array_pop($names);

        return $names === [] ? (string) $last : implode(', ', $names) . ' and ' . $last;
    }

    /**
     * A roster entry as the judgement sees it.
     *
     * @param array{rid: string, character_id: int, distance: float, follower: bool} $actor
     * @param array<int, string> $names
     */
    private static function label(array $actor, array $names): string
    {
        $name = (string) preg_replace('/\s+/u', ' ', $names[$actor['character_id']] ?? 'Someone');

        return $actor['follower'] ? $name . ' (travels with the player)' : $name;
    }

    /**
     * A skip answer.
     *
     * @return array{status: string, reason: string}
     */
    private static function skip(string $reason): array
    {
        return ['status' => self::SKIPPED, 'reason' => $reason];
    }

    /**
     * A scene answer.
     *
     * @param list<array{rid: string, character_id: int, distance: float, follower: bool}> $cast
     * @return array{status: string, moment_id: string, roster: list<string>}
     */
    private static function scene(string $momentId, array $cast): array
    {
        return ['status' => self::SCENE, 'moment_id' => $momentId, 'roster' => array_column($cast, 'rid')];
    }
}
