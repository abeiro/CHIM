<?php

/**
 * The game's own relationships between NPCs (Skyrim relationship records, RELA), as npc.add reports them, and the
 * NPC -> NPC start they give when the NPC's bio has no seed for the other one.
 *
 * Every npc.add of an actor sends the relationships of its base record (npc.relationships): the other NPC's base
 * record, its role in the record ("parent" for the record's first NPC, "child" for its second), the association's
 * label for the other NPC's sex ("Father", "Daughter", "Wife", "Cousin", "Brother-in-Law", "Jarl"...), whether the
 * association is a family one, and the rank (-4 Archnemesis .. 4 Lover). store() keeps them, plugin and local FormID
 * of the other base, in core_npc.extended_data.relationships, replaced whole by each registration that sends them. The
 * other NPC is found by its base record when read (find()), so it may register later. Both NPCs' base records hold
 * the same record, so either side finds it; the other side's entry is read inverted (the role swaps; the label then
 * names the other sex's member as seen from here, so only its kind is used).
 *
 * start() turns a family relationship into a start: the tie (SentimentKinship::fromText() on the label, so "Father"
 * is parent, "Wife" spouse, "Cousin" or "Brother-in-Law" relative), a Familial evidence record and, with a rank of 0
 * or more, warm feelings rising with the rank. A negative rank keeps the tie and starts no feeling. A relationship
 * that is no family one (Jarl and Steward, Boss and Employee, Courting) starts nothing: its rank alone is not a feeling.
 *
 * When a start is needed (find() with $askGame: the worker starting a pair, Recalculate, the script, the report) and an
 * NPC of the pair has nothing stored yet, the game is asked (fetch(), RPC npc.relationships.get through notify-server):
 * the DLL reads the base record's relationships on its socket thread, also while the game is paused or in the background, and whether or
 * not the NPC is loaded, and the answer is stored as npc.add's is, so later reads work without the game. A game that
 * is closed, busy or late stores nothing (it is no "no relationship") and the next start asks again; within one
 * process a failed NPC is not asked again for RETRY_SECONDS. Page reads never ask the game.
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

use Chim\Core\DbManager\Dao\NpcSentimentDAO;
use Chim\Core\Entities\System\NpcActor;
use Chim\Lib\Logger;
use Chim\Lib\SoftFailure;
use Chim\Managers\GameRpc\GameRpcClient;
use Chim\Managers\ReferenceResolver\LoadOrderSynchronizer;
use Chim\Managers\ReferenceResolver\RuntimeId;
use Chim\Managers\ReferenceResolver\RuntimeReferenceResolver;
use Closure;
use InvalidArgumentException;
use Throwable;

final class SentimentGameRelationships
{
    public const MAX = 64;
    public const METHOD = 'npc.relationships.get';
    public const TIMEOUT_MS = 2000;
    public const RETRY_SECONDS = 60;
    private const MAX_NAME_LENGTH = 128;
    private const MAX_LABEL_LENGTH = 64;
    private const MAX_PLUGIN_LENGTH = 255;
    private const CONFIG_FILE = __DIR__ . '/../../config/config.inc.php';
    // Tests replace the game call: fn (string $method, array $params, int $timeoutMs): array, throwing on failure.
    public static ?Closure $call = null;
    /** @var array<int, int> NPCs whose last fetch failed, with the time. */
    private static array $failed = [];
    public const ROLES = ['parent', 'child'];
    // Feelings a family relationship starts with, by rank (0 Acquaintance, 1 Friend, 2 Confidant, 3 Ally, 4 Lover).
    // Love and Affection lead; Trust, Loyalty and Protectiveness follow lower. Desire never: a spouse's desire is left
    // to what the pair says, and a blood tie blocks it anyway.
    private const WARM = [
        0 => ['Love' => 45, 'Affection' => 45, 'Trust' => 35, 'Loyalty' => 35, 'Protectiveness' => 25],
        1 => ['Love' => 55, 'Affection' => 55, 'Trust' => 45, 'Loyalty' => 45, 'Protectiveness' => 35],
        2 => ['Love' => 65, 'Affection' => 65, 'Trust' => 50, 'Loyalty' => 55, 'Protectiveness' => 40],
        3 => ['Love' => 70, 'Affection' => 70, 'Trust' => 55, 'Loyalty' => 60, 'Protectiveness' => 45],
        4 => ['Love' => 75, 'Affection' => 75, 'Trust' => 60, 'Loyalty' => 65, 'Protectiveness' => 50],
    ];
    private const LOG_CLASSIFIER = 'SentimentGameRelationships';

    /**
     * Keeps the reported relationships of an NPC; null (not sent) keeps the stored ones. An entry whose base record no
     * loaded plugin owns, or whose plugin is not that owner, is left out. Never fails a registration.
     *
     * @param list<array{rid: RuntimeId, plugin: string, name: string, role: string, label: string, family: bool, rank: int}>|null $reported
     */
    public static function store(int $characterId, ?array $reported, RuntimeReferenceResolver $resolver): void
    {
        if ($reported === null) {
            return;
        }
        try {
            $entries = [];
            foreach ($reported as $entry) {
                $owner = $resolver->decode($entry['rid']->value);
                if ($owner === null || LoadOrderSynchronizer::canonicalName($entry['plugin']) !== $owner->plugin) {
                    continue;
                }
                $entries[] = ['plugin' => $owner->plugin, 'formid' => $owner->baseId, 'name' => $entry['name'], 'role' => $entry['role'],
                    'label' => $entry['label'], 'family' => $entry['family'], 'rank' => $entry['rank']];
            }
            NpcSentimentDAO::storeGameRelationships($characterId, $entries);
        } catch (Throwable $exception) {
            SoftFailure::log(self::LOG_CLASSIFIER, 'Storing the relationships of an NPC', $exception);
        }
    }

    /**
     * Reads a relationship list as npc.add and npc.relationships.get send it: {rid, plugin, name, role ("parent" or
     * "child", the other NPC's member in the record), label (the association's title for the other NPC), family,
     * rank (-4..4)}. Unusable entries are left out; null stays null.
     *
     * @return list<array{rid: RuntimeId, plugin: string, name: string, role: string, label: string, family: bool, rank: int}>|null
     * @throws InvalidArgumentException When the value is sent and is not a list.
     */
    public static function read(mixed $relationships): ?array
    {
        if ($relationships === null) {
            return null;
        }
        if (!is_array($relationships) || !array_is_list($relationships)) {
            throw new InvalidArgumentException('The relationships field must be a list.');
        }
        $clean = static fn (string $text, int $max): string => trim(mb_substr(trim((string) preg_replace(['/\p{Cf}+/u', '/[\s\p{Cc}]+/u'], ['', ' '], $text)), 0, $max));
        $read = [];
        foreach (array_slice($relationships, 0, self::MAX) as $entry) {
            if (!is_array($entry)) {
                continue;
            }
            $rid = RuntimeId::tryParse($entry['rid'] ?? null);
            $plugin = $entry['plugin'] ?? null;
            $name = $entry['name'] ?? '';
            $label = $entry['label'] ?? '';
            $rank = $entry['rank'] ?? null;
            if ($rid === null || $rid->isRuntime() || !is_string($plugin) || trim($plugin) === '' || mb_strlen($plugin) > self::MAX_PLUGIN_LENGTH
                || !in_array($entry['role'] ?? null, self::ROLES, true)
                || !is_string($name) || !mb_check_encoding($name, 'UTF-8') || !is_string($label) || !mb_check_encoding($label, 'UTF-8')
                || !is_int($rank) || $rank < -4 || $rank > 4) {
                continue;
            }
            $read[] = ['rid' => $rid, 'plugin' => trim($plugin), 'name' => $clean($name, self::MAX_NAME_LENGTH), 'role' => $entry['role'],
                'label' => $clean($label, self::MAX_LABEL_LENGTH), 'family' => ($entry['family'] ?? null) === true, 'rank' => $rank];
        }

        return $read;
    }

    /**
     * Asks the game for an NPC's relationships and stores them; false when the game could not answer (closed, busy,
     * late, an error), when the NPC has no plugin actor to name, or within RETRY_SECONDS of a failed ask.
     */
    public static function fetch(int $characterId): bool
    {
        if ((self::$failed[$characterId] ?? 0) > time() - self::RETRY_SECONDS) {
            return false;
        }
        try {
            $actor = null;
            foreach (NpcActor::findByCharacterId($characterId) as $candidate) {
                if ($candidate->getPlugin() !== NpcActor::RUNTIME_PLUGIN || $candidate->getBasePlugin() !== null) {
                    $actor = $candidate;
                    break;
                }
            }
            if ($actor === null) {
                return false;
            }
            // The base record names the NPC whether or not its reference is loaded; the reference is the fallback.
            $params = $actor->getBasePlugin() !== null && $actor->getBaseFormid() !== null
                ? ['plugin' => $actor->getBasePlugin(), 'base_formid' => $actor->getBaseFormid()]
                : ['plugin' => $actor->getPlugin(), 'refid' => $actor->getRefId()];
            $call = self::$call ?? static fn (string $method, array $params, int $timeoutMs): array => GameRpcClient::fromConfig(
                is_file(self::CONFIG_FILE) ? require self::CONFIG_FILE : throw new InvalidArgumentException('config/config.inc.php is missing.')
            )->call($method, $params, $timeoutMs);
            $answer = $call(self::METHOD, $params, self::TIMEOUT_MS);
            $relationships = self::read($answer['relationships'] ?? throw new InvalidArgumentException('The answer has no relationships.'));
            self::store($characterId, $relationships, RuntimeReferenceResolver::createDefault());
            unset(self::$failed[$characterId]);

            return true;
        } catch (Throwable $exception) {
            self::$failed[$characterId] = time();
            Logger::log(Logger::INFO, self::LOG_CLASSIFIER, "Relationships of NPC {$characterId} not read from the game: {$exception->getMessage()}");

            return false;
        }
    }

    /**
     * Whether the game's relationships of either NPC are still unknown: nothing stored yet, because the game has not
     * been asked or did not answer (an empty list stored is known: no records).
     */
    public static function unknown(int $sourceId, int $targetId): bool
    {
        $rows = NpcSentimentDAO::findGameRelationships([$sourceId, $targetId]);

        return count($rows) < 2 || in_array(null, array_column($rows, 'entries'), true);
    }

    /**
     * Everyone the game relates this NPC to, as stored: the other's name, the word for them ("wife", "Employee"),
     * whether it is family and the rank. The game is not asked.
     *
     * @return list<array{name: string, label: string, family: bool, rank: int}>
     */
    public static function listed(int $characterId): array
    {
        $listed = [];
        foreach (NpcSentimentDAO::findGameRelationships([$characterId]) as $row) {
            foreach (json_decode((string) ($row['entries'] ?? 'null'), true) ?: [] as $entry) {
                if (is_array($entry) && trim((string) ($entry['name'] ?? '')) !== '' && trim((string) ($entry['label'] ?? '')) !== '') {
                    $listed[] = ['name' => trim($entry['name']), 'label' => trim($entry['label']), 'family' => ($entry['family'] ?? false) === true,
                        'rank' => (int) ($entry['rank'] ?? 0)];
                }
            }
        }

        return $listed;
    }

    /** Forgets failed asks; for tests. */
    public static function forgetFailures(): void
    {
        self::$failed = [];
    }

    /**
     * The game's relationship between two NPCs, seen from the source: the other NPC's role, label, family flag and
     * rank. The source's own entry first, else the target's entry for the source, inverted. Null when none.
     * With $askGame, an NPC of the pair with nothing stored is asked for first (fetch()).
     *
     * @return array{role: string, label: string, family: bool, rank: int, inverted: bool}|null
     */
    public static function find(int $sourceId, int $targetId, bool $askGame = false): ?array
    {
        $rows = NpcSentimentDAO::findGameRelationships([$sourceId, $targetId]);
        if ($askGame) {
            $asked = false;
            foreach ($rows as $row) {
                if ($row['entries'] === null) {
                    $asked = self::fetch((int) $row['character_id']) || $asked;
                }
            }
            if ($asked) {
                $rows = NpcSentimentDAO::findGameRelationships([$sourceId, $targetId]);
            }
        }
        $by = [];
        foreach ($rows as $row) {
            $by[(int) $row['character_id']] = [
                'entries' => is_array($entries = json_decode((string) ($row['entries'] ?? 'null'), true)) ? $entries : [],
                'bases' => array_map(static fn (array $base): string => mb_strtolower($base['plugin']) . '|' . strtoupper($base['formid']),
                    json_decode((string) ($row['bases'] ?? 'null'), true) ?? []),
            ];
        }
        foreach ([[$sourceId, $targetId, false], [$targetId, $sourceId, true]] as [$from, $to, $inverted]) {
            foreach ($by[$from]['entries'] ?? [] as $entry) {
                if (is_array($entry) && in_array(mb_strtolower((string) ($entry['plugin'] ?? '')) . '|' . strtoupper((string) ($entry['formid'] ?? '')), $by[$to]['bases'] ?? [], true)) {
                    $role = in_array($entry['role'] ?? null, self::ROLES, true) ? $entry['role'] : null;
                    if ($role === null) {
                        continue;
                    }

                    return ['role' => $inverted ? ($role === 'parent' ? 'child' : 'parent') : $role, 'label' => (string) ($entry['label'] ?? ''),
                        'family' => ($entry['family'] ?? false) === true, 'rank' => max(-4, min(4, (int) ($entry['rank'] ?? 0))), 'inverted' => $inverted];
                }
            }
        }

        return null;
    }

    /**
     * The tie a found relationship gives, seen from the source (what the target is to it), or null: only a family
     * association. The label names the target when the entry is the source's own; inverted, it names the source, so
     * its kind is read and turned around (a "Daughter" seen from her father makes him her parent).
     *
     * @param array{role: string, label: string, family: bool, rank: int, inverted: bool}|null $relationship
     */
    public static function kinship(?array $relationship): ?string
    {
        if ($relationship === null || !$relationship['family']) {
            return null;
        }
        $kinship = SentimentKinship::fromText($relationship['label'], true) ?? SentimentKinship::FAMILY;

        return $relationship['inverted'] ? SentimentKinship::inverse($kinship) : $kinship;
    }

    /**
     * The start a family relationship gives: anchor vector, Familial evidence with its tie, and state.seed naming the
     * game as source. Null for no relationship or no family one.
     *
     * @param array{role: string, label: string, family: bool, rank: int, inverted: bool}|null $relationship
     * @return array{vector: array<string, int>, evidence: list<array<string, mixed>>, seed: array<string, mixed>}|null
     */
    public static function start(?array $relationship, string $targetName): ?array
    {
        $kinship = self::kinship($relationship);
        if ($kinship === null) {
            return null;
        }
        $vector = SentimentClassifier::zeroVector();
        if ($relationship['rank'] >= 0) {
            $vector = self::WARM[$relationship['rank']] + $vector;
        }
        $relation = $relationship['inverted'] ? (SentimentQuestions::KINSHIP[$kinship] ?? 'Family') : $relationship['label'];
        $evidence = ['type' => 'Familial', 'source' => 'Context', 'evidence' => mb_strtolower($relation), 'strength' => 70]
            + (isset(SentimentQuestions::KINSHIP[$kinship]) ? ['kinship' => $kinship] : []);

        return [
            'vector' => $vector,
            'evidence' => [$evidence],
            'seed' => ['name' => $targetName, 'relation' => mb_strtolower($relation), 'digest' => hash('sha256', json_encode($relationship, JSON_THROW_ON_ERROR)),
                'source' => 'game', 'rank' => $relationship['rank']],
        ];
    }
}
