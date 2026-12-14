<?php

/**
 * Describes the active playthrough's world state for the World State panel of Dynamic Oghma: who holds each Civil War hold,
 * how the war, the main quest, the DLC stories and the guilds stand, and which notable people are dead.
 *
 * Read only, and built from what Quest Oghma already records: the playthrough's milestones (core_game_milestone)
 * matched against the dynamic Oghma rules that apply now. A state is reached when its rule's trigger is held and
 * every stage the rule requires is held too, the same test the rules use to append. Milestones only record what
 * has happened, so a state that is not reached reads "not yet", never "false". A hold with no recorded change
 * is held by the side the rules say held it when the war began.
 *
 * Each state shows its rule's own text (what NPCs learn from it), so the view and the articles never disagree.
 * A state whose rule was deleted is left out.
 */
declare(strict_types=1);

namespace Chim\Managers\OghmaManager;

use Chim\Core\DbManager\Dao\OghmaUpdateRuleDAO;
use Chim\Core\DbManager\Dao\QuestMilestoneDAO;

final class OghmaWorldState
{
    // The sections and their states, in story order: a state names the rule that marks it.
    private const SECTIONS = [
        ['id' => 'civil_war', 'title' => 'Civil War', 'states' => [
            'cw03.whiterun-sides-with-empire' => 'Whiterun sided with the Empire',
            'cwpostwhiterun.whiterun-held' => 'Stormcloak assault on Whiterun beaten back',
            'cw02a.jagged-crown-legion' => 'Jagged Crown taken for the Legion',
            'cw02b.jagged-crown-stormcloaks' => 'Jagged Crown taken for Ulfric',
            'mq302.peace-council' => 'Peace council at High Hrothgar',
            'cwobj.imperial-victory' => 'Imperial victory: Windhelm fell',
            'cwobj.stormcloak-victory' => 'Stormcloak victory: Solitude fell',
        ]],
        ['id' => 'main_quest', 'title' => 'Main Quest', 'states' => [
            'mq101.helgen-destroyed' => 'Dragons return: Helgen destroyed',
            'mq103.dragonstone' => 'Dragonstone recovered',
            'mq104.western-watchtower' => 'First dragon slain at the Western Watchtower',
            'mq105.greybeards-recognize' => 'Greybeards recognize the Dragonborn',
            'mq106.dragons-rising' => 'Dragons are being raised from their tombs',
            'mq201.thalmor-embassy' => 'Thalmor Embassy infiltrated',
            'mq202.esbern-found' => 'Esbern found in the Ratway',
            'mq203.sky-haven-temple' => 'Blades reclaim Sky Haven Temple',
            'mq204.summit' => 'Paarthurnax met on the Throat of the World',
            'mq206.dragonrend' => 'Dragonrend learned',
            'mq301.alduin-fled' => 'Alduin struck down and fled',
            'mq304.sovngarde' => 'Dragonborn entered Sovngarde',
            'mq305.alduin-defeated' => 'Alduin destroyed',
        ]],
        ['id' => 'dawnguard', 'title' => 'Dawnguard', 'states' => [
            'dlc1hunter.fort-dawnguard' => 'Fort Dawnguard manned again',
            'dlc1vq01.serana-awakened' => 'Serana awakened in Dimhollow Crypt',
            'dlc1vq02.serana-home' => 'Accepted Harkon\'s gift (Volkihar)',
            'dlc1vq02.serana-home-refused' => 'Refused Harkon\'s gift (Dawnguard)',
            'dlc1vq08.harkon-destroyed' => 'Harkon destroyed',
        ]],
        ['id' => 'dragonborn', 'title' => 'Dragonborn (Solstheim)', 'states' => [
            'dlc2mq01.solstheim-compelled' => 'Solstheim\'s people compelled in their sleep',
            'dlc2mq03.skaal-freed' => 'The Skaal freed',
            'dlc2mq03b.stones-cleansed' => 'All-Maker Stones cleansed',
            'dlc2mq06.miraak-defeated' => 'Miraak defeated',
        ]],
        ['id' => 'guilds', 'title' => 'Guilds', 'states' => [
            'c06.new-harbinger' => 'Companions have a new Harbinger',
            'mg08.eye-of-magnus' => 'College crisis over: Eye of Magnus',
            'tgleadership.new-guild-master' => 'Thieves Guild has a new Guild Master',
            'tg09.key-returned' => 'Skeleton Key returned to Nocturnal',
            'db11.emperor-assassinated' => 'Emperor Titus Mede II assassinated',
            'dbdestroy.sanctuary-destroyed' => 'Dark Brotherhood wiped out',
        ]],
        ['id' => 'deaths', 'title' => 'Notable Deaths', 'states' => [
            'cwobj.imperial-victory' => 'Ulfric Stormcloak',
            'cwobj.stormcloak-victory' => 'General Tullius',
            'mqpaarthurnax.slain' => 'Paarthurnax',
            'c04.kodlak-killed' => 'Kodlak Whitemane',
            'mg05.savos-aren-killed' => 'Savos Aren',
            'tg08b.mercer-dead' => 'Mercer Frey',
            'ms02.madanach-killed' => 'Madanach',
            'dlc1vq08.harkon-destroyed' => 'Lord Harkon',
            'dlc2mq06.storn-dies' => 'Storn Crag-Strider',
            'death.silus-vesuius' => 'Silus Vesuius',
            'death.brother-verulus' => 'Brother Verulus',
            'death.erandur' => 'Erandur',
        ]],
    ];
    // Hold names as players read them; any other hold shows its editor ID without "HoldLocation".
    private const HOLD_NAMES = ['PaleHoldLocation' => 'The Pale', 'RiftHoldLocation' => 'The Rift', 'ReachHoldLocation' => 'The Reach',
        'FalkreathHoldLocation' => 'Falkreath'];

    /**
     * Returns the world state of the active playthrough; with none, every state reads not yet and holds their starting side.
     *
     * @return array{playthrough_active: bool, rules_version: string, summary: array<string, mixed>,
     *     holds: list<array<string, mixed>>, sections: list<array{id: string, title: string, states: list<array<string, mixed>>}>}
     */
    public static function describe(): array
    {
        $rules = OghmaUpdateRules::effective(OghmaUpdateRuleDAO::all());
        $listing = $rules->listing();
        $world = QuestMilestoneDAO::activeWorldState();
        $held = $world['held'] ?? [];
        $sides = array_flip(OghmaUpdateRules::HOLD_OWNERS);

        $holds = [];
        foreach ($listing as $entry) {
            $trigger = is_array($entry['raw']['trigger'] ?? null) ? $entry['raw']['trigger'] : [];
            if (($trigger['kind'] ?? '') !== OghmaUpdateRules::KIND_HOLD_OWNER) {
                continue;
            }
            $form = strtolower((string) $trigger['plugin']) . '|' . $trigger['form_id'];
            $editorId = (string) ($trigger['editor_id'] ?? $trigger['form_id']);
            $holds[$form] ??= [
                'name' => self::HOLD_NAMES[$editorId] ?? (preg_replace('/HoldLocation$/', '', $editorId) ?: $editorId),
                'editor_id' => $editorId,
                'initial' => (string) ($trigger['initial'] ?? ''),
                'texts' => [],
            ];
            $holds[$form]['texts'][(string) ($trigger['owner'] ?? '')] = self::text($entry['raw']);
        }
        $holdRows = [];
        $sideCounts = ['imperial' => 0, 'sons' => 0];
        foreach ($holds as $form => $hold) {
            $change = $world['hold_owners'][$form] ?? null;
            $side = $change === null ? $hold['initial'] : ($sides[$change['side']] ?? $hold['initial']);
            $changed = $change !== null && $side !== $hold['initial'];
            if (isset($sideCounts[$side])) {
                $sideCounts[$side]++;
            }
            $holdRows[] = [
                'name' => $hold['name'],
                'editor_id' => $hold['editor_id'],
                'side' => $side,
                'initial' => $hold['initial'],
                'changed' => $changed,
                'gamets' => $change['gamets'] ?? null,
                'text' => $change === null ? null : ($hold['texts'][$side] ?? null),
            ];
        }

        $sections = [];
        $reached = [];
        foreach (self::SECTIONS as $section) {
            $states = [];
            foreach ($section['states'] as $ruleId => $label) {
                $raw = $listing[$ruleId]['raw'] ?? null;
                if (!is_array($raw) || !is_array($raw['trigger'] ?? null)) {
                    continue;
                }
                $gamets = self::reachedAt($raw['trigger'], $held);
                $reached[$ruleId] = $gamets !== null;
                $states[] = ['rule_id' => $ruleId, 'label' => $label, 'reached' => $gamets !== null, 'gamets' => $gamets, 'text' => self::text($raw)];
            }
            $sections[] = ['id' => $section['id'], 'title' => $section['title'], 'states' => $states];
        }

        $war = 'war';
        if ($reached['cwobj.imperial-victory'] ?? false) {
            $war = 'imperial';
        } elseif ($reached['cwobj.stormcloak-victory'] ?? false) {
            $war = 'sons';
        } elseif ($reached['mq302.peace-council'] ?? false) {
            $war = 'truce';
        }
        $mainQuest = array_values(array_filter($sections, static fn (array $section): bool => $section['id'] === 'main_quest'))[0]['states'] ?? [];
        $mainReached = array_values(array_filter($mainQuest, static fn (array $state): bool => $state['reached']));

        return [
            'playthrough_active' => $world !== null,
            'rules_version' => $rules->version,
            'summary' => [
                'civil_war' => $war,
                'holds' => $sideCounts,
                'main_quest' => ['reached' => count($mainReached), 'total' => count($mainQuest), 'latest' => $mainReached === [] ? null : end($mainReached)['label']],
                'reached' => count(array_filter($reached)),
                'total' => count($reached),
            ],
            'holds' => $holdRows,
            'sections' => $sections,
        ];
    }

    /**
     * Returns the game time a rule's trigger was reached with all its required stages, or null when it is not.
     *
     * @param array<string, mixed> $trigger A rule's trigger as written.
     * @param array<string, int> $held Held milestone keys with their game time.
     */
    private static function reachedAt(array $trigger, array $held): ?int
    {
        $gamets = $held[OghmaUpdateRules::triggerKey($trigger)] ?? null;
        if ($gamets === null) {
            return null;
        }
        foreach (is_array($trigger['requires'] ?? null) ? $trigger['requires'] : [] as $required) {
            $requiredAt = is_array($required) ? ($held[OghmaUpdateRules::triggerKey(['kind' => OghmaUpdateRules::KIND_QUEST_STAGE] + $required)] ?? null) : null;
            if ($requiredAt === null) {
                return null;
            }
            $gamets = max($gamets, $requiredAt);
        }

        return $gamets;
    }

    /**
     * Returns a rule's first appended text, basic level first: what NPCs learn when it fires.
     *
     * @param array<string, mixed> $rule A rule as written.
     */
    private static function text(array $rule): ?string
    {
        foreach (is_array($rule['appends'] ?? null) ? $rule['appends'] : [] as $append) {
            foreach (['basic_text', 'advanced_text'] as $field) {
                if (is_string($append[$field] ?? null) && trim($append[$field]) !== '') {
                    return $append[$field];
                }
            }
        }

        return null;
    }
}
