<?php

/**
 * Turns the on/off switches of three occasional NPC comments into their chance sliders, 0 being off.
 *
 * After-fight comments (dialogue.companion_comments.enabled), overheard conversation remarks
 * (dialogue.interjections.enabled) and quest comments (quest.npc_comments.enabled) each had a switch and a chance.
 * Every saved level (Global, the NPC defaults profile, a named profile, an NPC) that holds its own switch or its own
 * chance gets the chance it used to apply: 0 where the switch that applied there was saved as off, else the chance
 * that applied (its own, else inherited, else the old built-in default). A level that holds neither keeps inheriting,
 * which gives the same result. Where no level ever saved a switch, the new low default applies.
 *
 * The overheard remark's chance was the Global overheard_conversation row of dialogue.event_comments.rules; it moves to
 * dialogue.interjections.chance and leaves that row with only its wait. An NPC without a profile reads the configured
 * default profile until the settings migration is applied, as ConfigManager does, and the NPC defaults profile after.
 * The switches are then removed from Global, every profile and every NPC, and a starred switch becomes its starred
 * chance. Older exports and presets that still carry a switch are mapped on import
 * (ConfigManager::withRetiredCommentSwitches). Fresh installs store none of them, and running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Chim\Managers\ConfigManager\ConfigManager;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270220090000 extends AbstractMigration
{
    private const DEFAULTS_ROLE = 'npc_defaults';
    private const RULES_KEY = 'dialogue.event_comments.rules';
    private const OVERHEARD = 'overheard_conversation';
    private const FAVORITES_KEY = 'ui.favorite_settings';

    // Each retired switch, the chance it becomes, and the chance that applied when no level saved one.
    private const SWITCHES = [
        'dialogue.companion_comments.enabled' => ['dialogue.companion_comments.chance', 50],
        'dialogue.interjections.enabled' => ['dialogue.interjections.chance', 10],
        'quest.npc_comments.enabled' => ['quest.npc_comments.chance', 10],
    ];

    /** Describes the migration in the status list. */
    public function getDescription(): string
    {
        return 'Turn the after-fight, overheard and quest comment switches into their chance sliders';
    }

    /** Writes each level's chance, then removes the switches. */
    public function up(Schema $schema): void
    {
        $decode = static fn (mixed $value): mixed => is_string($value) ? json_decode($value, true) : $value;
        $global = [];
        $keys = [...array_keys(self::SWITCHES), ...array_column(self::SWITCHES, 0), self::RULES_KEY, self::FAVORITES_KEY];
        foreach ($this->connection->fetchAllAssociative('SELECT config_key, config_value FROM core_config_setting') as $row) {
            if (in_array($row['config_key'], $keys, true)) {
                $global[$row['config_key']] = $decode($row['config_value']);
            }
        }
        $profiles = [];
        $defaultsId = null;
        foreach ($this->connection->fetchAllAssociative("SELECT id, settings_role, metadata -> 'settings' AS settings FROM core_profiles") as $row) {
            $profiles[(int) $row['id']] = is_array($settings = $decode($row['settings'])) ? $settings : [];
            if ($row['settings_role'] === self::DEFAULTS_ROLE) {
                $defaultsId = (int) $row['id'];
            }
        }
        $npcs = [];
        foreach ($this->connection->fetchAllAssociative("SELECT character_id, profile_id, metadata -> 'settings' AS settings FROM core_npc") as $row) {
            $settings = $decode($row['settings']);
            if (is_array($settings) && $settings !== []) {
                $npcs[(int) $row['character_id']] = [$row['profile_id'] === null ? null : (int) $row['profile_id'], $settings];
            }
        }
        // Before the settings migration an NPC without a profile reads the configured default profile.
        $fallbackProfileId = $this->connection->fetchOne('SELECT 1 FROM core_config_setting WHERE config_key = :key', ['key' => ConfigManager::SETTINGS_MIGRATION_KEY]) === false
            ? ConfigManager::defaultProfileId() : null;
        $rules = is_array($global[self::RULES_KEY] ?? null) ? $global[self::RULES_KEY] : null;
        $ruleChance = $rules[self::OVERHEARD]['chance'] ?? null;

        // A level's [switch, chance]: a boolean or on/off word or number counts as the switch, a whole 0-100 as the chance.
        $own = static function (array $settings, string $switch, string $chance): array {
            $value = $settings[$switch] ?? null;
            if (is_string($value) || is_int($value)) {
                $word = strtolower(trim((string) $value));
                $value = in_array($word, ConfigManager::TRUE_WORDS, true) ? true : (in_array($word, ConfigManager::FALSE_WORDS, true) ? false : null);
            }
            $percent = $settings[$chance] ?? null;

            return [is_bool($value) ? $value : null, is_int($percent) && $percent >= 0 && $percent <= 100 ? $percent : null];
        };
        // Settles one level from its parent's old [switch, chance] and returns its own old [switch, chance].
        $settle = static function (array $settings, array $parent, string $switch, string $chance, ?int $ownChance = null) use ($own): array {
            [$ownSwitch, $stored] = $own($settings, $switch, $chance);
            $stored ??= $ownChance;
            $old = [$ownSwitch ?? $parent[0], $stored ?? $parent[1]];
            if ($ownSwitch === null && $stored === null) {
                return [$old, null];
            }

            return [$old, $old[0] === false ? 0 : $old[1]];
        };

        $newGlobal = [];
        $newProfiles = [];
        $newNpcs = [];
        foreach (self::SWITCHES as $switch => [$chance, $default]) {
            $overheard = $chance === 'dialogue.interjections.chance' && is_int($ruleChance) ? $ruleChance : null;
            [$globalOld, $value] = $settle($global, [null, $default], $switch, $chance, $overheard);
            if ($value !== null) {
                $newGlobal[$chance] = $value;
            }
            // The NPC defaults profile reads Global after itself; a named profile reads the NPC defaults profile.
            $defaultsOld = $globalOld;
            if ($defaultsId !== null) {
                [$defaultsOld, $value] = $settle($profiles[$defaultsId], $globalOld, $switch, $chance);
                if ($value !== null) {
                    $newProfiles[$defaultsId][$chance] = $value;
                }
            }
            $profileOld = [];
            foreach ($profiles as $id => $settings) {
                if ($id === $defaultsId) {
                    continue;
                }
                [$profileOld[$id], $value] = $settle($settings, $defaultsOld, $switch, $chance);
                if ($value !== null) {
                    $newProfiles[$id][$chance] = $value;
                }
            }
            // An NPC reads its profile (or, without one, the fallback profile), else the NPC defaults profile.
            foreach ($npcs as $id => [$profileId, $settings]) {
                $profileId ??= $fallbackProfileId;
                $parent = $profileId !== null && isset($profileOld[$profileId]) ? $profileOld[$profileId] : $defaultsOld;
                [, $value] = $settle($settings, $parent, $switch, $chance);
                if ($value !== null) {
                    $newNpcs[$id][$chance] = $value;
                }
            }
        }

        $upsert = 'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, CAST(:value AS jsonb), now()) '
            . 'ON CONFLICT (config_key) DO UPDATE SET config_value = EXCLUDED.config_value, updated_at = now()';
        foreach ($newGlobal as $key => $value) {
            if (($global[$key] ?? null) !== $value) {
                $this->addSql($upsert, ['key' => $key, 'value' => json_encode($value, JSON_THROW_ON_ERROR)]);
            }
        }
        foreach ([['core_profiles', 'id', $newProfiles, $profiles], ['core_npc', 'character_id', $newNpcs, array_map(static fn (array $npc): array => $npc[1], $npcs)]]
            as [$table, $column, $changed, $saved]) {
            foreach ($changed as $id => $values) {
                foreach ($values as $key => $value) {
                    if (($saved[$id][$key] ?? null) === $value) {
                        continue;
                    }
                    $this->addSql(
                        "UPDATE {$table} SET metadata = jsonb_set(COALESCE(metadata, '{}'::jsonb), '{settings}', "
                        . "COALESCE(metadata -> 'settings', '{}'::jsonb) || jsonb_build_object(CAST(:key AS text), CAST(:value AS jsonb))) WHERE {$column} = :id",
                        ['key' => $key, 'value' => json_encode($value, JSON_THROW_ON_ERROR), 'id' => $id]
                    );
                }
            }
        }

        // The overheard row keeps only its wait; an empty row is dropped.
        if (is_array($rules) && is_array($rules[self::OVERHEARD] ?? null) && array_key_exists('chance', $rules[self::OVERHEARD])) {
            unset($rules[self::OVERHEARD]['chance']);
            if ($rules[self::OVERHEARD] === []) {
                unset($rules[self::OVERHEARD]);
            }
            $this->addSql($upsert, ['key' => self::RULES_KEY, 'value' => json_encode((object) $rules, JSON_THROW_ON_ERROR)]);
        }
        // A starred switch becomes its starred chance, in the same place, unless the chance is starred already.
        $favorites = $global[self::FAVORITES_KEY] ?? null;
        if (is_string($favorites)) {
            $list = array_map('trim', explode(',', $favorites));
            $starred = [];
            foreach ($list as $key) {
                $key = isset(self::SWITCHES[$key]) ? self::SWITCHES[$key][0] : $key;
                if (!in_array($key, $starred, true)) {
                    $starred[] = $key;
                }
            }
            if ($starred !== $list) {
                $this->addSql($upsert, ['key' => self::FAVORITES_KEY, 'value' => json_encode(implode(',', $starred), JSON_THROW_ON_ERROR)]);
            }
        }
        foreach (array_keys(self::SWITCHES) as $switch) {
            $this->addSql('DELETE FROM core_config_setting WHERE config_key = :key', ['key' => $switch]);
            foreach (['core_profiles', 'core_npc'] as $table) {
                $this->addSql(
                    "UPDATE {$table} SET metadata = jsonb_set(metadata, ARRAY['settings'], (metadata -> 'settings') - CAST(:key AS text)) "
                    . "WHERE jsonb_typeof(metadata -> 'settings') = 'object' AND jsonb_exists(metadata -> 'settings', :key)",
                    ['key' => $switch]
                );
            }
        }
    }

    /** Leaves the chances as they are: a chance of 0 is the off state, and the removed switches are not rebuilt. */
    public function down(Schema $schema): void
    {
    }
}
