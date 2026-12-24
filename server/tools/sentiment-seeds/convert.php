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
 * The output has LF line endings. It prints the counts per type, the targets kept and dropped, the rows left with
 * no target, the kept names that are not catalog NPCs, and the new SHA-256 of the file.
 *
 * Rules (no model is asked; the same input always gives the same output):
 * - Targets: only individual NPCs are kept (see Kind); every group, faction, institution, people, creature kind,
 *   place, unnamed role or relative and god is dropped. A row whose targets are all dropped keeps a seed with an
 *   empty targets object.
 * - Vector: each catalog type has a weight per dimension for positive affinity and one for negative affinity
 *   (RULES below). A dimension is weight * |aff| rounded to the nearest multiple of 5 (halves up, at most 100),
 *   so affinity 0 gives an all-zero vector.
 * - Evidence: only labels a seed may claim (a Context or History source), from the type alone, with the
 *   catalog's relation text as the evidence (its note, then its type, when relation is blank). Labels with
 *   descriptors get max(0, aff) (Familial, Professional) or |aff| (Indebted) as strength, rounded to the
 *   nearest multiple of 5 the same way.
 *   The catalog's direction of mentor, student, servant, client and patron is not uniform: the label records
 *   the catalog type, not a checked direction.
 * - Kind: every kept target is "npc". A name in PERSON_NAMES is kept. A name in CATALOG_KIND_NAMES (catalog rows
 *   for a kind of NPC: "Thalmor", "Forsworn", "Whiterun Guard", "Dog") or UNNAMED_NAMES (a role or relative with
 *   no name, several of them the player: "Father", "Jarl of Falkreath", "Thane of Solitude", "The Listener") is
 *   dropped. Any other catalog NPC is kept. A name outside the catalog is dropped as a group or place when it is in
 *   GROUP_NAMES or PLACE_NAMES, joins two names with " and ", ends in "faction", or when the head of the name (the
 *   part before " of ") has a last word that is a plural (ends in "s" but not "ss", "us", "is" or "as", and has
 *   no hyphen) or is in GROUP_WORDS, or a first word in GROUP_PREFIXES; as unnamed when it starts with a word in
 *   UNNAMED_FIRST_WORDS ("Unknown Buyer", "Late Wife") or names someone through someone else ("Helgi's Mother");
 *   and as a god when it is in DEITY_NAMES ("Talos", "Azura"). Every other name outside the catalog names one
 *   person and is kept ("Gallus", "Mjoll", "Captain Kjar", "Jarl Balgruuf", "Night Mother", a named pet such as
 *   "Lucky"); the run lists them all. So "Thieves Guild", "Citizens of Whiterun", "Gadba and Mul" and "Windhelm"
 *   are dropped too.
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
    'undead', 'wildlife', 'cattle', 'faithful', 'force', 'camp', 'line', 'tribunal', 'redoubt', 'fishermen',
    'ferrymen', 'nobility', 'navy', 'retinue', 'pair', 'dunmer', 'bosmer', 'spawn', 'elk', 'poor', 'enforcement',
    'afflicted', 'betrayed', 'tong', 'group', 'vigil', 'non-believers', 'battle-borns', 'blood-kin'];
// First words that make a name a group: "House Telvanni", "Clan Shatter-Shield", "Temple of Mara".
const GROUP_PREFIXES = ['house', 'clan', 'temple', 'college', 'cult', 'order', 'tribe', 'bandits', 'citizens'];
const GROUP_NAMES = ['empire', 'the skaal', 'the circle', 'family in hammerfell'];
// Towns, buildings, realms and other places or things named as targets.
const PLACE_NAMES = ['windhelm', 'solitude', 'raven rock', 'tel mithryn', 'sovngarde', 'redwater den', 'riften fishery',
    'dushnikh yal', 'mor khazgur', 'thirsk mead hall', 'left hand mine', 'eldergleam'];
// Catalog rows for a kind of NPC, not one NPC: as a target they name a faction, a people or a hold's guards.
const CATALOG_KIND_NAMES = ['thalmor', 'forsworn', 'afflicted', 'dog', 'slaughterfish', 'falkreath guard',
    'markarth city guard', 'morthal guard', 'redoran guard', 'riften guard', 'solitude guard', 'whiterun guard',
    'windhelm guard'];
// Targets that name a role or a relative but no one by name. Several stand for the player ("Thane of Solitude"
// for a housecarl, "The Listener", "Arch-Mage", "The Gourmet").
const UNNAMED_NAMES = ['father', 'mother', 'grandfather', 'unborn child', 'captain', 'guard', 'bodyguard', 'handler',
    'jarl', 'arch-mage', 'contract target', 'journal buyer', 'ship captain', 'pirate captain', 'pirate mage',
    'bandit chief', 'farm owner', 'master vampire', 'solitude vampire', 'hagraven matriarch', 'city watch captain',
    'master electromancer', 'spectral steed', 'spirit wolf familiar', 'whiterun jarl', 'the listener', 'the gourmet',
    'the torturer', 'the stumbling sabrecat innkeeper', 'bravil collector', 'heljarchen hall steward',
    'lakeview manor steward', 'windstad manor steward', 'arch-mage of winterhold', 'captain of the guard',
    'captain of the red wave', 'high king of skyrim', 'jarl of dawnstar', 'jarl of falkreath', 'jarl of morthal',
    'jarl of riften', 'jarl of winterhold', 'jarl of the rift', 'the jarl of riften', 'king of black marsh',
    'master armorer of silvenar', 'milk maid of dawnstar', 'thane of falkreath', 'thane of markarth',
    'thane of solitude', 'thane of windhelm', 'thane of the pale', 'thane of the rift'];
// First words of an unnamed target: "Unknown Buyer", "Late Wife", "Former Crew Member", "His Father".
const UNNAMED_FIRST_WORDS = ['unknown', 'unnamed', 'deceased', 'late', 'former', 'previous', 'fellow', 'local',
    'missing', 'intended', 'personal', 'adoptive', 'his'];
// Gods and Daedric Princes without a catalog row; feelings toward them are faith, not a relationship with an NPC.
const DEITY_NAMES = ['akatosh', 'arkay', 'auri-el', 'azura', 'boethiah', 'clavicus vile', 'dibella', 'hermaeus mora',
    'hircine', 'jyggalag', 'kynareth', 'kyne', 'lady mara', 'malacath', 'mara', 'mehrunes dagon', 'meridia',
    'molag bal', 'namira', 'peryite', 'shor', 'sithis', 'talos', 'the all-maker', 'vaermina', 'whispering lady'];
// People whose names read as plurals or group words.
const PERSON_NAMES = ['inge six-fingers', 'lars', 'varona nelas', 'roots', 'fathoms'];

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
$counts = ['rows' => 0, 'entries' => 0, 'kept' => 0, 'dropped' => 0, 'rows_without_targets' => 0, 'evidence' => 0,
    'invalid' => 0];
$types = [];
$outsideCatalog = [];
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
        $counts['entries']++;
        $person = personMatch($name, $catalogNames);
        if ($person === null) {
            $counts['dropped']++;
            continue;
        }
        if ($person === 'outside') {
            $outsideCatalog[$name] = true;
        }
        $type = $entry['type'];
        $aff = $entry['aff'];
        [$positive, $negative, $label] = RULES[$type] ?? throw new RuntimeException("No rule for type '{$type}' ({$row['npc_name']} -> {$name}).");
        $vector = SentimentClassifier::zeroVector();
        foreach ($aff < 0 ? $negative : $positive as $dimension => $weight) {
            $vector[$dimension] = min(100, roundToFive($weight * abs($aff)));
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
                $record['strength'] = roundToFive(STRENGTH_LABELS[$label] === 'positive' ? max(0, $aff) : abs($aff));
            }
            $evidence[] = $record;
        }
        $targets[$name] = ['kind' => 'npc', 'vector' => $vector, 'evidence' => $evidence] + $texts;
        $types[$type] = ($types[$type] ?? 0) + 1;
        $counts['kept']++;
        $counts['evidence'] += count($evidence);
    }
    if ($targets === []) {
        $counts['rows_without_targets']++;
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
ksort($outsideCatalog);
$counts['kept_outside_catalog'] = count($outsideCatalog);
echo json_encode(['counts' => $counts, 'types' => $types, 'kept_outside_catalog' => array_keys($outsideCatalog)],
    JSON_PRETTY_PRINT | JSON_UNESCAPED_UNICODE), "\n";
if ($counts['invalid'] > 0) {
    fwrite(STDERR, "Nothing written: {$counts['invalid']} rows are invalid.\n");
    exit(1);
}
$output = implode("\n", $lines);
file_put_contents($target, $output);
echo 'sha256 ', hash('sha256', $output), "\n";

// A value rounded to the nearest multiple of 5, halves up; the inner round() drops float noise such as 17.4999999.
function roundToFive(float|int $value): int
{
    return (int) (round(round($value, 6) / 5, 0, PHP_ROUND_HALF_UP) * 5);
}

/**
 * Returns catalog for a catalog NPC, outside for a named person the catalog lacks, and null for a group, faction,
 * institution, people, creature kind, place, unnamed role or relative, or a god.
 *
 * @param array<string, true> $catalogNames
 */
function personMatch(string $name, array $catalogNames): ?string
{
    $lower = mb_strtolower(trim($name));
    if (in_array($lower, PERSON_NAMES, true)) {
        return isset($catalogNames[preg_replace('/\s+/', '_', $lower)]) ? 'catalog' : 'outside';
    }
    if (in_array($lower, CATALOG_KIND_NAMES, true) || in_array($lower, UNNAMED_NAMES, true)) {
        return null;
    }
    if (isset($catalogNames[preg_replace('/\s+/', '_', $lower)])) {
        return 'catalog';
    }
    // "Citizens of Whiterun" is read by its head, "Citizens"; "House Redoran" by its first word.
    $words = preg_split('/\s+/', explode(' of ', $lower)[0]);
    $last = end($words);
    if (in_array($lower, GROUP_NAMES, true) || in_array($lower, PLACE_NAMES, true) || str_contains($lower, ' and ')
        || str_ends_with($lower, 'faction') || in_array($last, GROUP_WORDS, true) || in_array($words[0], GROUP_PREFIXES, true)
        || (str_ends_with($last, 's') && !str_contains($last, '-') && !preg_match('/(ss|us|is|as)$/', $last))) {
        return null;
    }
    // "Helgi's Mother" and "Ship's Captain" name someone only through someone else.
    if (in_array($words[0], UNNAMED_FIRST_WORDS, true) || str_contains($lower, "'s ") || in_array($lower, DEITY_NAMES, true)) {
        return null;
    }

    return 'outside';
}
