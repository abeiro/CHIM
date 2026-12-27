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
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

use Chim\Core\DbManager\Dao\NpcSentimentDAO;
use Chim\Lib\SoftFailure;
use Chim\Managers\ReferenceResolver\LoadOrderSynchronizer;
use Chim\Managers\ReferenceResolver\RuntimeId;
use Chim\Managers\ReferenceResolver\RuntimeReferenceResolver;
use Throwable;

final class SentimentGameRelationships
{
    public const MAX = 64;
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
     * The game's relationship between two NPCs, seen from the source: the other NPC's role, label, family flag and
     * rank. The source's own entry first, else the target's entry for the source, inverted. Null when none.
     *
     * @return array{role: string, label: string, family: bool, rank: int, inverted: bool}|null
     */
    public static function find(int $sourceId, int $targetId): ?array
    {
        $rows = NpcSentimentDAO::findGameRelationships([$sourceId, $targetId]);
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
