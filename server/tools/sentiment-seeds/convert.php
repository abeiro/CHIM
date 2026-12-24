<?php

/**
 * One-off converter: turns the stock biographies' relationships text into sentiment seeds.
 *
 *   php tools/sentiment-seeds/convert.php <old npc_biographies.json> <new npc_biographies.json>
 *
 * The old file is the catalog that still has the "relationships" field, for example
 * `git show 7e7fac38f:server/data/npc_biographies.json`. Each row's relationships JSON
 * ({name: {aff -100..100, type, relation, note, best?, worst?}}) becomes a "sentiments" field in the same
 * place, holding a NpcProfileValues::SENTIMENT_SEED_FORMAT document. Every other byte of the row is kept.
 * The output has LF line endings. It prints the counts per type and the new SHA-256 of the file.
 *
 * Rules (no model is asked; the same input always gives the same output):
 * - Vector: each catalog type has a weight per dimension for positive affinity and one for negative affinity
 *   (RULES below). A dimension is round(weight * |aff|), so affinity 0 gives an all-zero vector.
 * - Evidence: only labels a seed may claim (a Context or History source), from the type alone, with the
 *   catalog's relation text as the evidence (its note, then its type, when relation is blank). Labels with
 *   descriptors get max(0, aff) (Familial, Professional) or |aff| (Indebted) as strength.
 *   The catalog's direction of mentor, student, servant, client and patron is not uniform: the label records
 *   the catalog type, not a checked direction.
 * - Kind: "npc" when the name is a catalog NPC or in PERSON_NAMES. Otherwise the head of the name (the part
 *   before " of ") decides: "group" when its last word is a plural (ends in "s" but not "ss", "us", "is" or "as",
 *   and has no hyphen) or is in GROUP_WORDS, when its first word is in GROUP_PREFIXES, or when the name is in
 *   GROUP_NAMES; otherwise "npc". So "Thieves Guild", "Citizens of Whiterun", "House Telvanni" and "Thalmor"
 *   are groups; "Father", "Malacath", "Gallus" and "Jarl of Falkreath" are npc.
 * - relation, note, best and worst are copied when they are non-blank text.
 * Every target is checked with NpcProfileValues::validateSentimentSeed() (the classifier's vector and evidence
 * checks); any invalid entry or unknown type stops the run without writing.
 */
declare(strict_types=1);

use Chim\Core\Entities\System\NpcProfileValues;
use Chim\Managers\SentimentManager\SentimentClassifier;

require __DIR__ . '/../../vendor/autoload.php';

// type => [positive weights, negative weights, evidence label or null]
const RULES = [
    'familial' => [['Love' => .9, 'Affection' => .9, 'Loyalty' => .85, 'Trust' => .8, 'Protectiveness' => .6],
        ['Resentment' => .8, 'Distrust' => .6, 'Contempt' => .4], 'Familial'],
    'kinship' => [['Affection' => .8, 'Loyalty' => .8, 'Trust' => .7, 'Love' => .5],
        ['Resentment' => .7, 'Distrust' => .6], 'Family-like'],
    'romantic' => [['Love' => .95, 'Affection' => .9, 'Desire' => .85, 'Trust' => .6, 'Loyalty' => .6],
        ['Resentment' => .7, 'Jealousy' => .5, 'Distrust' => .4], null],
    'crush' => [['Desire' => .8, 'Admiration' => .7, 'Affection' => .5, 'Love' => .4],
        ['Resentment' => .5, 'Jealousy' => .5], null],
    'ex' => [['Affection' => .5, 'Desire' => .3, 'Respect' => .3],
        ['Resentment' => .8, 'Distrust' => .6, 'Contempt' => .4], 'Ex-Lover'],
    'platonic' => [['Affection' => .8, 'Trust' => .75, 'Loyalty' => .5, 'Respect' => .4],
        ['Distrust' => .5, 'Resentment' => .4], null],
    'companion' => [['Affection' => .8, 'Trust' => .8, 'Loyalty' => .7, 'Protectiveness' => .5],
        ['Distrust' => .5, 'Resentment' => .4], null],
    'protective' => [['Protectiveness' => .95, 'Affection' => .7, 'Loyalty' => .5, 'Love' => .3],
        ['Protectiveness' => .5, 'Distrust' => .5], null],
    'professional' => [['Respect' => .8, 'Trust' => .6, 'Loyalty' => .3],
        ['Distrust' => .7, 'Resentment' => .5, 'Contempt' => .3], 'Professional'],
    'transactional' => [['Trust' => .4, 'Respect' => .3],
        ['Distrust' => .7, 'Resentment' => .4], 'Transactional'],
    'mentor' => [['Respect' => .85, 'Admiration' => .7, 'Trust' => .7, 'Gratitude' => .5, 'Loyalty' => .5],
        ['Resentment' => .6, 'Distrust' => .5], 'Mentor'],
    'student' => [['Protectiveness' => .5, 'Affection' => .5, 'Respect' => .4, 'Trust' => .4],
        ['Contempt' => .5, 'Distrust' => .4], 'Student'],
    'servant' => [['Loyalty' => .8, 'Submission' => .6, 'Respect' => .5],
        ['Submission' => .7, 'Fear' => .6, 'Resentment' => .6], 'Servant'],
    'client' => [['Trust' => .5, 'Respect' => .4, 'Affection' => .3],
        ['Distrust' => .6, 'Resentment' => .4], 'Client'],
    'patron' => [['Gratitude' => .6, 'Respect' => .6, 'Loyalty' => .5, 'Trust' => .4],
        ['Resentment' => .6, 'Distrust' => .5], 'Patron'],
    'indebted' => [['Gratitude' => .85, 'Loyalty' => .5, 'Trust' => .3],
        ['Resentment' => .6, 'Fear' => .4, 'Submission' => .4], 'Indebted'],
    'grateful' => [['Gratitude' => .95, 'Affection' => .5, 'Loyalty' => .5, 'Trust' => .5],
        ['Resentment' => .5], null],
    'fanatical' => [['Admiration' => .95, 'Loyalty' => .95, 'Submission' => .8, 'Respect' => .7, 'Love' => .4],
        ['Fear' => .6, 'Submission' => .6], null],
    'admirer' => [['Admiration' => .9, 'Respect' => .7, 'Affection' => .4],
        ['Jealousy' => .5, 'Resentment' => .4], null],
    'awed' => [['Admiration' => .9, 'Respect' => .8, 'Submission' => .4, 'Fear' => .2],
        ['Fear' => .7, 'Submission' => .4], null],
    'respect' => [['Respect' => .9, 'Admiration' => .6, 'Trust' => .4],
        ['Rivalry' => .5, 'Distrust' => .4], null],
    'curious' => [['Admiration' => .5, 'Trust' => .2],
        ['Distrust' => .4], null],
    'neutral' => [['Respect' => .3, 'Trust' => .3],
        ['Distrust' => .4, 'Contempt' => .3], null],
    'pitying' => [['Affection' => .5, 'Protectiveness' => .5],
        ['Contempt' => .6], null],
    'obsessed' => [['Desire' => .9, 'Admiration' => .8, 'Love' => .5, 'Jealousy' => .5],
        ['Jealousy' => .7, 'Desire' => .5, 'Hate' => .5], null],
    'jealous' => [['Jealousy' => .7, 'Admiration' => .4],
        ['Jealousy' => .9, 'Resentment' => .6], null],
    'rival' => [['Rivalry' => .9, 'Respect' => .6],
        ['Rivalry' => .9, 'Resentment' => .6, 'Distrust' => .4], null],
    'suspicious' => [['Distrust' => .4, 'Trust' => .2, 'Respect' => .2],
        ['Distrust' => .95, 'Fear' => .3, 'Resentment' => .3], null],
    'dismissive' => [['Contempt' => .3, 'Respect' => .2],
        ['Contempt' => .9, 'Distrust' => .3], null],
    'contempt' => [['Contempt' => .4],
        ['Contempt' => .95, 'Resentment' => .5, 'Hate' => .4], null],
    'estranged' => [['Affection' => .5, 'Love' => .3, 'Resentment' => .3],
        ['Resentment' => .85, 'Distrust' => .7, 'Hate' => .3], 'Estranged'],
    'betrayed' => [['Resentment' => .4, 'Distrust' => .4, 'Affection' => .3],
        ['Resentment' => .95, 'Distrust' => .9, 'Hate' => .6], 'Betrayed'],
    'fearful' => [['Fear' => .5, 'Respect' => .5, 'Submission' => .4],
        ['Fear' => .95, 'Distrust' => .6, 'Submission' => .4], null],
    'avoidant' => [['Distrust' => .3],
        ['Distrust' => .7, 'Fear' => .5], null],
    'enemy' => [['Rivalry' => .5, 'Distrust' => .5],
        ['Hate' => .8, 'Resentment' => .8, 'Distrust' => .9, 'Contempt' => .5], null],
    'nemesis' => [['Rivalry' => .8, 'Distrust' => .6],
        ['Hate' => .95, 'Resentment' => .9, 'Distrust' => .95, 'Contempt' => .6, 'Rivalry' => .5], null],
    'predatory' => [['Desire' => .6, 'Contempt' => .4],
        ['Contempt' => .8, 'Desire' => .5, 'Hate' => .3], null],
];
// Evidence sources: History for what happened between them, Context for what they are to each other.
const HISTORY_LABELS = ['Ex-Lover', 'Estranged', 'Betrayed'];
const STRENGTH_LABELS = ['Familial' => 'positive', 'Professional' => 'positive', 'Indebted' => 'magnitude'];
const GROUP_WORDS = ['family', 'clan', 'guild', 'company', 'legion', 'order', 'college', 'temple', 'council', 'house',
    'brotherhood', 'pack', 'tribe', 'coven', 'cult', 'circle', 'court', 'empire', 'dominion', 'community', 'population',
    'band', 'gang', 'crew', 'staff', 'folk', 'townsfolk', 'people', 'children', 'village', 'stronghold', 'hierarchy',
    'leadership', 'authority', 'assemblage', 'guard', 'forces', 'hand', 'watch', 'synod', 'oculatus', 'skaal',
    'thalmor', 'dwemer', 'falmer', 'dawnguard', 'blades', 'men', 'townspeople', 'garrison', 'faculty', 'underground',
    'settlement', 'network', 'team', 'herd', 'pod', 'khajiit', 'dremora', 'daedra', 'forsworn', 'reachmen', 'draugr',
    'undead', 'wildlife', 'cattle', 'faithful', 'force', 'camp', 'line', 'tribunal', 'redoubt'];
// First words that make a name a group: "House Telvanni", "Clan Shatter-Shield", "Temple of Mara".
const GROUP_PREFIXES = ['house', 'clan', 'temple', 'college', 'cult', 'order', 'tribe', 'bandits', 'citizens'];
const GROUP_NAMES = ['empire', 'the skaal', 'the circle'];
// People whose names read as plurals.
const PERSON_NAMES = ['inge six-fingers', 'lars', 'varona nelas'];

[, $source, $target] = $argv + [null, null, null];
if (!is_string($source) || !is_string($target)) {
    fwrite(STDERR, "Usage: php tools/sentiment-seeds/convert.php <old npc_biographies.json> <new npc_biographies.json>\n");
    exit(1);
}
$content = is_file($source) ? file_get_contents($source) : false;
if ($content === false) {
    fwrite(STDERR, "Cannot read {$source}.\n");
    exit(1);
}
$lines = explode("\n", str_replace("\r\n", "\n", $content));
$catalogNames = [];
foreach (json_decode(implode("\n", $lines), true, 16, JSON_THROW_ON_ERROR) as $row) {
    $catalogNames[$row['npc_name']] = true;
}
$counts = ['rows' => 0, 'entries' => 0, 'npc' => 0, 'group' => 0, 'evidence' => 0, 'invalid' => 0];
$types = [];
foreach ($lines as $index => $line) {
    if (!str_starts_with($line, '{')) {
        continue;
    }
    $row = json_decode(rtrim($line, ','), true, 16, JSON_THROW_ON_ERROR);
    $old = json_encode($row['relationships'], JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE);
    if (substr_count($line, '"relationships": ' . $old) !== 1) {
        throw new RuntimeException("Row {$row['npc_name']} has no single relationships field.");
    }
    $targets = [];
    foreach (json_decode($row['relationships'], true, 8, JSON_THROW_ON_ERROR) as $name => $entry) {
        $name = (string) $name;
        $type = $entry['type'];
        $aff = $entry['aff'];
        [$positive, $negative, $label] = RULES[$type] ?? throw new RuntimeException("No rule for type '{$type}' ({$row['npc_name']} -> {$name}).");
        $vector = SentimentClassifier::zeroVector();
        foreach ($aff < 0 ? $negative : $positive as $dimension => $weight) {
            $vector[$dimension] = min(100, (int) round($weight * abs($aff)));
        }
        $texts = array_filter(
            array_intersect_key($entry, array_flip(['relation', 'note', 'best', 'worst'])),
            static fn ($text): bool => is_string($text) && trim($text) !== ''
        );
        $evidence = [];
        if ($label !== null) {
            $record = [
                'type' => $label,
                'source' => in_array($label, HISTORY_LABELS, true) ? 'History' : 'Context',
                'evidence' => $texts['relation'] ?? $texts['note'] ?? $type,
            ];
            if (isset(STRENGTH_LABELS[$label])) {
                $record['strength'] = STRENGTH_LABELS[$label] === 'positive' ? max(0, $aff) : abs($aff);
            }
            $evidence[] = $record;
        }
        $targets[$name] = ['kind' => targetKind($name, $catalogNames), 'vector' => $vector, 'evidence' => $evidence] + $texts;
        $types[$type] = ($types[$type] ?? 0) + 1;
        $counts['entries']++;
        $counts[$targets[$name]['kind']]++;
        $counts['evidence'] += count($evidence);
    }
    $seed = ['format' => NpcProfileValues::SENTIMENT_SEED_FORMAT, 'targets' => (object) $targets];
    $json = json_encode($seed, JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE | JSON_THROW_ON_ERROR);
    try {
        NpcProfileValues::validateSentimentSeed($json);
    } catch (InvalidArgumentException $error) {
        $counts['invalid']++;
        fwrite(STDERR, "{$row['npc_name']}: {$error->getMessage()}\n");
        continue;
    }
    $lines[$index] = str_replace('"relationships": ' . $old, '"sentiments": ' . json_encode($json, JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE), $line);
    $counts['rows']++;
}
arsort($types);
echo json_encode(['counts' => $counts, 'types' => $types], JSON_PRETTY_PRINT), "\n";
if ($counts['invalid'] > 0) {
    fwrite(STDERR, "Nothing written: {$counts['invalid']} rows are invalid.\n");
    exit(1);
}
$output = implode("\n", $lines);
file_put_contents($target, $output);
echo 'sha256 ', hash('sha256', $output), "\n";

/**
 * Returns npc for a catalog NPC or a name that reads as one person, group for a faction, group or institution.
 *
 * @param array<string, true> $catalogNames
 */
function targetKind(string $name, array $catalogNames): string
{
    $lower = mb_strtolower(trim($name));
    if (isset($catalogNames[preg_replace('/\s+/', '_', $lower)]) || in_array($lower, PERSON_NAMES, true)) {
        return 'npc';
    }
    // "Citizens of Whiterun" is read by its head, "Citizens"; "House Redoran" by its first word.
    $words = preg_split('/\s+/', explode(' of ', $lower)[0]);
    $last = end($words);
    if (in_array($lower, GROUP_NAMES, true) || in_array($last, GROUP_WORDS, true) || in_array($words[0], GROUP_PREFIXES, true)
        || (str_ends_with($last, 's') && !str_contains($last, '-') && !preg_match('/(ss|us|is|as)$/', $last))) {
        return 'group';
    }

    return 'npc';
}
