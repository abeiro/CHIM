<?php

/**
 * Moves the six retired context.include prompt-part switches into the Prompt sections list, their one control now.
 *
 * Each part used to need both its switch on and the list not naming it. Every saved level (Global, the NPC defaults
 * profile, a named profile, an NPC) that holds its own list or its own switch is checked against that old rule, and
 * its list gets the part added or removed so the part is shown or left out exactly as before. A level without its own
 * list gets one only when the inherited list would now say otherwise. An NPC without a profile reads the configured
 * default profile until the settings migration is applied, as ConfigManager does, and the NPC defaults profile after.
 * A switch saved as an on or off word counts as that word, as the runtime read it; at Global only true was on. The
 * NPC power awareness switch was Global only, so only its Global value counts. The retired switches stay stored and unread (ConfigManager::RETIRED_SETTING_KEYS).
 * Fresh installs store none of them, and running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Chim\Managers\ConfigManager\ConfigManager;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270201090000 extends AbstractMigration
{
    private const LIST_KEY = 'context.prompt_excluded_sections';
    // The list's built-in default, as ConfigManager declares it.
    private const DEFAULT_LIST = ['nearby_actors.equipment_descriptions', 'nearby_actors.power_awareness', 'nearby_actors.factions'];
    private const DEFAULTS_ROLE = 'npc_defaults';

    // Each retired switch, the Prompt sections part that now controls it, and whether a profile or NPC could set it.
    private const PARTS = [
        'context.include.first_meeting' => ['first_meeting', true],
        'context.include.nearby_items' => ['ground_items', true],
        'context.include.power_awareness' => ['nearby_actors.power_awareness', false],
        'context.include.player_identity' => ['player_identity', true],
        'context.include.listener_factions' => ['character.groups', true],
        'context.include.nearby_actor_factions' => ['nearby_actors.factions', true],
    ];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Move six retired prompt-part switches into the Prompt sections list';
    }

    /**
     * Rewrites the saved lists that must change so each part keeps showing or staying out as it did.
     */
    public function up(Schema $schema): void
    {
        $decode = static fn (mixed $value): mixed => is_string($value) ? json_decode($value, true) : $value;
        $global = [];
        foreach ($this->connection->fetchAllAssociative("SELECT config_key, config_value FROM core_config_setting WHERE config_key LIKE 'context.%'") as $row) {
            $global[$row['config_key']] = $decode($row['config_value']);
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

        // The level chain an NPC reads: its own, its profile's, the NPC defaults profile's, then Global.
        $globalList = is_array($global[self::LIST_KEY] ?? null) && array_is_list($global[self::LIST_KEY]) ? $global[self::LIST_KEY] : null;
        $newGlobal = $globalList;
        $newProfiles = [];
        $newNpcs = [];
        $listOf = static fn (array $settings): ?array => is_array($settings[self::LIST_KEY] ?? null) && array_is_list($settings[self::LIST_KEY])
            ? $settings[self::LIST_KEY] : null;
        // A profile or NPC value is a boolean or an on/off word or number; anything else was ignored, as if unset.
        $switchOf = static function (array $settings, string $switch): ?bool {
            $value = $settings[$switch] ?? null;
            if (is_bool($value) || $value === null) {
                return $value;
            }
            if (!is_string($value) && !is_int($value)) {
                return null;
            }
            $word = strtolower(trim((string) $value));

            return in_array($word, ConfigManager::TRUE_WORDS, true) ? true : (in_array($word, ConfigManager::FALSE_WORDS, true) ? false : null);
        };
        // Before the settings migration an NPC without a profile reads the configured default profile.
        $fallbackProfileId = $this->connection->fetchOne('SELECT 1 FROM core_config_setting WHERE config_key = :key', ['key' => ConfigManager::SETTINGS_MIGRATION_KEY]) === false
            ? ConfigManager::defaultProfileId() : null;

        foreach (self::PARTS as $switch => [$section, $scoped]) {
            // Global: the part was left out when its switch was off or the list named it.
            $oldGlobalList = $newGlobal ?? self::DEFAULT_LIST;
            $globalSwitch = is_bool($global[$switch] ?? null) ? $global[$switch] : true;
            $newGlobal = self::settle($newGlobal, self::DEFAULT_LIST, !$globalSwitch || in_array($section, $oldGlobalList, true), $section);
            $globalOld = [$oldGlobalList, $globalSwitch];
            $globalNew = $newGlobal ?? self::DEFAULT_LIST;

            // The NPC defaults profile reads Global after itself.
            $defaultsOld = $globalOld;
            $defaultsNew = $globalNew;
            if ($defaultsId !== null) {
                [$defaultsOld, $defaultsNew] = $this->level($profiles[$defaultsId], $newProfiles[$defaultsId] ?? $listOf($profiles[$defaultsId]),
                    $globalOld, $globalNew, $switch, $section, $scoped, $newProfiles, $defaultsId, $listOf, $switchOf);
            }
            // A named profile reads the NPC defaults profile after itself.
            $profileChains = [];
            foreach ($profiles as $id => $settings) {
                if ($id === $defaultsId) {
                    continue;
                }
                $profileChains[$id] = $this->level($settings, $newProfiles[$id] ?? $listOf($settings), $defaultsOld, $defaultsNew,
                    $switch, $section, $scoped, $newProfiles, $id, $listOf, $switchOf);
            }
            // An NPC reads its profile (or, without one, the fallback profile), else the NPC defaults profile.
            foreach ($npcs as $id => [$profileId, $settings]) {
                $profileId ??= $fallbackProfileId;
                [$parentOld, $parentNew] = $profileId !== null && isset($profileChains[$profileId]) ? $profileChains[$profileId] : [$defaultsOld, $defaultsNew];
                $this->level($settings, $newNpcs[$id] ?? $listOf($settings), $parentOld, $parentNew,
                    $switch, $section, $scoped, $newNpcs, $id, $listOf, $switchOf);
            }
        }

        if ($newGlobal !== $globalList) {
            $this->addSql(
                'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, CAST(:value AS jsonb), now()) '
                . 'ON CONFLICT (config_key) DO UPDATE SET config_value = EXCLUDED.config_value, updated_at = now()',
                ['key' => self::LIST_KEY, 'value' => json_encode($newGlobal, JSON_THROW_ON_ERROR)]
            );
        }
        foreach ([['core_profiles', 'id', $newProfiles, $profiles], ['core_npc', 'character_id', $newNpcs, array_map(static fn (array $npc): array => $npc[1], $npcs)]]
            as [$table, $column, $changed, $saved]) {
            foreach ($changed as $id => $list) {
                if ($list === $listOf($saved[$id] ?? [])) {
                    continue;
                }
                $this->addSql(
                    "UPDATE {$table} SET metadata = jsonb_set(COALESCE(metadata, '{}'::jsonb), '{settings}', "
                    . "COALESCE(metadata -> 'settings', '{}'::jsonb) || jsonb_build_object(CAST(:key AS text), CAST(:value AS jsonb))) WHERE {$column} = :id",
                    ['key' => self::LIST_KEY, 'value' => json_encode($list, JSON_THROW_ON_ERROR), 'id' => $id]
                );
            }
        }
    }

    /**
     * Settles one level for one part and returns its [old list and switch, new list] for the levels that read it next.
     *
     * The part was left out when the level's switch (its own, else inherited) was off or its old list named it. A level
     * with its own list or its own switch keeps that outcome: its list is written when the inherited one would differ.
     *
     * @param array<string, mixed> $settings The level's saved settings.
     * @param list<string>|null $currentList The level's own list so far in this run, or null.
     * @param array{0: list<string>, 1: bool} $parentOld The parent's old effective list and switch.
     * @param list<string> $parentNew The parent's new effective list.
     * @param array<int, list<string>> $written The lists this run writes for this table, by ID.
     * @return array{0: array{0: list<string>, 1: bool}, 1: list<string>}
     */
    private function level(array $settings, ?array $currentList, array $parentOld, array $parentNew, string $switch, string $section, bool $scoped,
        array &$written, int $id, callable $listOf, callable $switchOf): array
    {
        $ownList = $listOf($settings);
        $ownSwitch = $scoped ? $switchOf($settings, $switch) : null;
        $oldList = $ownList ?? $parentOld[0];
        $oldSwitch = $ownSwitch ?? $parentOld[1];
        if ($ownList === null && $ownSwitch === null && $currentList === null) {
            return [[$oldList, $oldSwitch], $parentNew];
        }
        $settled = self::settle($currentList, $parentNew, !$oldSwitch || in_array($section, $oldList, true), $section);
        if ($settled !== null) {
            $written[$id] = $settled;
        }

        return [[$oldList, $oldSwitch], $settled ?? $parentNew];
    }

    /**
     * Returns the level's own list after making it leave the part out or keep it, as $excluded says.
     *
     * A level without its own list keeps none while the inherited list already agrees; otherwise it gets a copy of the
     * inherited list with the part added or removed.
     *
     * @param list<string>|null $own
     * @param list<string> $inherited
     * @return list<string>|null
     */
    private static function settle(?array $own, array $inherited, bool $excluded, string $section): ?array
    {
        $list = $own ?? $inherited;
        if (in_array($section, $list, true) === $excluded) {
            return $own;
        }

        return $excluded ? [...$list, $section] : array_values(array_diff($list, [$section]));
    }

    /**
     * Leaves the lists as they are: the moved parts are ordinary list entries a user can tick again.
     */
    public function down(Schema $schema): void
    {
    }
}
