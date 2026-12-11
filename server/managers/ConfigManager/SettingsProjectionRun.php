<?php

/**
 * One projection of a settings snapshot; see SettingsProjection. Pure: it reads only the snapshot and the setting registry.
 */

declare(strict_types=1);

namespace Chevo\Managers\ConfigManager;

use Chevo\Managers\CharacterManager\NpcDialogueModel;
use Chevo\Managers\CharacterManager\NpcVision;
use Chevo\Managers\CharacterManager\NpcVoice;

final class SettingsProjectionRun
{
    /** @var array<string, list<string>> Scopes of the settings a profile or an NPC may override. */
    private array $layered = [];
    /** @var array<string, mixed> */
    private array $legacyGlobal = [];
    /** @var array<string, string> */
    private array $globalSource = [];
    /**
     * What a character inherits below its profile level, by layered key: the NPC defaults profile's valid value, else Global.
     *
     * @var array<string, array{0: mixed, 1: string}>
     */
    private array $baseline = [];
    /** The NPC defaults profile's metadata, or null while it is empty (the snapshot has no npc_defaults then). */
    private ?array $npcDefaults;
    /** @var array<string, mixed> Valid default-profile values that differ from Global. */
    private array $defaultValues = [];
    private array $differences = [];
    /** @var array<int, array<string, mixed>> Character pins of live NPCs, by character ID. */
    private array $characterPins = [];
    /** @var array<int, array<string, mixed>> Profile-only values kept in COMPAT_PROFILE_FIELD of live NPCs, by character ID. */
    private array $profileCompat = [];
    private array $translations = [];
    private array $equalPins = [];
    private array $anomalies = [];
    private array $blockers = [];
    private array $mismatches = [];
    private array $readerMismatches = [];
    private array $sqlMiddleTerm = [];
    private array $references = [];
    /** @var array<string, mixed> Global connector settings as the applied resolver reads them: stored, else seeded, else absent (null). */
    private array $connectorGlobals = [];
    /** @var array<string, int|true> Global connector settings the apply adds, seeded from the default profile row. */
    private array $connectorSeeds = [];
    private int $settingChecks = 0;
    private int $connectorChecks = 0;
    private ?array $defaultProfile;

    public function __construct(private readonly array $snapshot, private readonly ConfigManager $manager, private readonly int $defaultId)
    {
        $this->defaultProfile = $snapshot['profiles'][$defaultId] ?? null;
        $this->npcDefaults = $snapshot['npc_defaults']['metadata'] ?? null;
    }

    /** @return array<string, mixed> */
    public function report(): array
    {
        $this->readGlobals();
        $this->planGlobalConnectors();
        $this->compareDefaultProfile();
        $this->checkProfiles();
        $this->planCharacters();

        $npcs = [];
        foreach ($this->snapshot['npcs'] as $characterId => $npc) {
            $npcs[$characterId] = $this->npcReport((int) $characterId, $npc);
        }
        $snapshots = $this->snapshotReport();
        $narrators = $this->narratorReport();
        // What a read without a character (health, the editor's defaults) resolves.
        $global = $this->compareConnectors('global', null);
        foreach ($this->snapshot['rules'] as $rule) {
            $this->reference($rule['profile_id'], 'rules', "rule #{$rule['id']}");
        }
        foreach ($this->references as $profileId => &$counts) {
            $counts['exists'] = isset($this->snapshot['profiles'][$profileId]);
        }
        unset($counts);
        ksort($this->references);
        $applied = $this->snapshot['applied'] ?? false;

        return [
            'version' => SettingsProjection::versionOf($this->snapshot),
            // An apply refuses a preview whose digest no longer matches the stored rows.
            'preview_digest' => SettingsProjection::digest($this->snapshot, $this->defaultId),
            'default_profile_id' => $this->defaultId,
            'conversation_mode' => $this->conversationMode(),
            'evidence' => SettingsProjection::EVIDENCE,
            'migration' => ['version' => SettingsMigration::VERSION, 'applied' => $applied],
            'proposed' => [
                // Global is not written; these are what unassigned characters inherit before the migration instead of Global.
                'default_profile_differences' => $this->differences,
                // The NPC defaults profile's values, which every character inherits below its profile level in both models.
                'npc_defaults' => array_map(static fn (array $level): mixed => $level[0],
                    array_filter($this->baseline, static fn (array $level): bool => $level[1] === ConfigManager::SOURCE_NPC_DEFAULTS)),
                // The Global connector settings the apply adds, from the default profile row; a stored one is kept and never added.
                'global_connectors' => $this->connectorSeeds,
                'character_pins' => $this->characterPins,
                'profile_compat' => $this->profileCompat,
                'snapshot_translations' => $this->translations,
                'retained_profile_fields' => SettingsProjection::RETAINED_PROFILE_FIELDS,
                'unchanged' => 'Every stored Global value and row, ID, profile assignment, voice, unknown or invalid value, the default profile row and its columns.',
            ],
            'global' => $global,
            'npcs' => $npcs,
            'snapshots' => $snapshots,
            'narrators' => $narrators,
            'retained_profile_refs' => $this->references,
            'equal_pins' => $this->equalPins,
            'anomalies' => $this->anomalies,
            'parity' => [
                'npcs' => count($npcs),
                'setting_checks' => $this->settingChecks,
                'connector_checks' => $this->connectorChecks,
                'mismatches' => $this->mismatches,
                'scope' => 'Modeled per-character resolution only; not full runtime parity. Global is unchanged, so reads without a character are too.',
                // The PHP resolver before the apply (default-profile fallback) on the projected data.
                'legacy_php_reader_mismatches' => $this->readerMismatches,
            ],
            'legacy_sql' => [
                // Where the old middle-term SQL test disagreed with PHP; the SQL now gives the PHP value, applied or not.
                'middle_term_differences' => $this->sqlMiddleTerm,
            ],
            'blockers' => $this->blockers,
            'activation' => [
                // The plan is complete and SettingsMigration can apply it.
                'allowed' => !$applied && $this->blockers === [] && $this->mismatches === [] && $this->readerMismatches === [],
                'limitations' => SettingsProjection::LIMITATIONS,
            ],
        ];
    }

    private function readGlobals(): void
    {
        foreach ($this->manager->definitions() as $definition) {
            $key = $definition['key'];
            $stored = array_key_exists($key, $this->snapshot['global']);
            // Exact layered flag: the projection still does not compare, pin or keep it as compatibility,
            // so a migration cannot copy it onto Global, NPC Defaults or the fallback profile.
            if (ConfigManager::isExactLayeredFlag($key)) {
                continue;
            }
            if (array_intersect([ConfigManager::SCOPE_PROFILE, ConfigManager::SCOPE_NPC], $definition['scopes']) !== []) {
                $this->layered[$key] = $definition['scopes'];
                // explain() returns a stored global value as it is.
                $this->legacyGlobal[$key] = $stored ? $this->snapshot['global'][$key] : $definition['default'];
                $this->globalSource[$key] = $stored ? ConfigManager::SCOPE_GLOBAL : ConfigManager::SOURCE_DEFAULT;
                $defaults = in_array(ConfigManager::SCOPE_PROFILE, $definition['scopes'], true)
                    ? $this->manager->appliedOverride($key, $this->npcDefaults) : null;
                $this->baseline[$key] = $defaults !== null ? [$defaults, ConfigManager::SOURCE_NPC_DEFAULTS]
                    : [$this->legacyGlobal[$key], $this->globalSource[$key]];
            }
        }
        if ($this->npcDefaults !== null) {
            $this->checkMetadata(ConfigManager::SCOPE_PROFILE, ConfigManager::SOURCE_NPC_DEFAULTS, $this->npcDefaults);
        }
        $connectorKeys = ConfigManager::connectorSettings();
        foreach ($this->snapshot['global'] as $name => $value) {
            // Exact retired keys stay stored and unused. A different spelling is still unknown.
            if (in_array((string) $name, ConfigManager::RETIRED_SETTING_KEYS, true)) {
                continue;
            }
            // Internal dialogue flags are runtime-owned and are never imported as settings.
            $mode = substr((string) $name, strlen(ConfigManager::DIALOGUE_GLOBAL_SELECTION_PREFIX));
            if ((string) $name === ConfigManager::DIALOGUE_GLOBAL_ONLY
                || (str_starts_with((string) $name, ConfigManager::DIALOGUE_GLOBAL_SELECTION_PREFIX)
                    && array_key_exists($mode, ConfigManager::DIALOGUE_CONNECTORS))) {
                continue;
            }
            try {
                $key = ConfigManager::normalizeKey((string) $name);
            } catch (\InvalidArgumentException) {
                $this->anomaly('unknown_global_key', ['key' => self::label((string) $name)]);
                continue;
            }
            if ($key !== $name) {
                $this->anomaly('unused_global_alias', ['key' => self::label((string) $name), 'setting' => $key]);
            } elseif ($value !== null && $this->manager->appliedOverride($key, [ConfigManager::OVERRIDES_FIELD => [$key => $value]]) === null) {
                $this->anomaly('invalid_global_value', ['key' => $key]);
            } elseif (isset($connectorKeys[$key]) && is_int($value) && $value > 0 && !$this->connectorExists($connectorKeys[$key], $value)) {
                $this->anomaly('missing_connector', ['owner' => 'global', 'field' => $key, 'connector_id' => $value]);
            }
        }
    }

    /**
     * Plans the Global connector settings: each takes the default profile row's explicit choice, which runtime reads as Global until the apply.
     *
     * An empty column is not filled in. A setting already stored is kept and
     * never added; one that would resolve otherwise than the row blocks the
     * apply. Once applied nothing is planned. Retired compatibility keys are
     * not seeded and are not read.
     */
    private function planGlobalConnectors(): void
    {
        $row = $this->defaultProfile;
        $globalOnly = $this->dialogueGlobalOnly();
        // Fresh voice and vision already read Global. The default profile columns are not copied over those rows.
        $planned = [
            ConfigManager::NPC_TTS_CONNECTOR_ID => $globalOnly ? null : ($row['tts'] ?? null),
            ConfigManager::VISION_CONNECTOR_ID => $globalOnly ? null : ($row['itt'] ?? null),
        ];
        $ownedChatKeys = [];
        foreach (ConfigManager::DIALOGUE_CONNECTORS as $mode => $key) {
            if ($this->globalOwnsDialogueMode($mode)) {
                $ownedChatKeys[$key] = true;
            }
            $planned[$key] = isset($ownedChatKeys[$key]) ? null : ($row['dialogue'][$mode] ?? null);
        }
        $applied = $this->snapshot['applied'] ?? false;
        foreach ($planned as $key => $value) {
            if (array_key_exists($key, $this->snapshot['global'])) {
                $stored = $this->snapshot['global'][$key];
                $this->connectorGlobals[$key] = $stored;
                // A stored connector that is not the row's explicit choice would resolve differently.
                // A route that already reads Global keeps the saved choice without a conflict.
                $readsGlobal = isset($ownedChatKeys[$key])
                    || ($globalOnly && ($key === ConfigManager::NPC_TTS_CONNECTOR_ID || $key === ConfigManager::VISION_CONNECTOR_ID));
                if (!$applied && !$readsGlobal && ConfigManager::connectorIdOf($stored) !== $value) {
                    $this->blocker('global_connector_conflict', ['key' => $key, 'stored' => $stored, 'default_profile' => $value]);
                }
                continue;
            }
            $this->connectorGlobals[$key] = $applied ? null : $value;
            if (!$applied && $value !== null) {
                $this->connectorSeeds[$key] = $value;
            }
        }
        ksort($this->connectorSeeds);
    }

    /**
     * Records the default profile's valid values that differ from the baseline: the NPC defaults profile's value, else Global.
     *
     * Global keeps its value, so reads without a character do not change.
     * Only an unassigned character inherits these before the migration;
     * planCharacters() keeps them for it. A value equal to the baseline needs
     * no pin: the character inherits it from that level either way.
     */
    private function compareDefaultProfile(): void
    {
        if ($this->defaultProfile === null) {
            $this->anomaly('missing_default_profile', ['profile_id' => $this->defaultId]);
            return;
        }
        foreach ($this->layered as $key => $scopes) {
            $value = in_array(ConfigManager::SCOPE_PROFILE, $scopes, true)
                ? $this->manager->appliedOverride($key, $this->defaultProfile['metadata']) : null;
            // Strict, so false, 0 and blank differ from true, a number and text.
            if ($value === null || $value === $this->baseline[$key][0]) {
                continue;
            }
            $this->defaultValues[$key] = $value;
            $this->differences[$key] = [
                'value' => $value,
                'global' => $this->legacyGlobal[$key],
                'global_source' => $this->globalSource[$key],
                'character_pin' => in_array(ConfigManager::SCOPE_NPC, $scopes, true),
            ] + ($this->baseline[$key][1] === ConfigManager::SOURCE_NPC_DEFAULTS ? ['npc_defaults' => $this->baseline[$key][0]] : []);
        }
    }

    /** Reports invalid data, missing connectors and explicit values equal to Global. Profiles need no pins: Global is unchanged. */
    private function checkProfiles(): void
    {
        foreach ($this->snapshot['profiles'] as $profileId => $profile) {
            $owner = "profile #{$profileId}";
            $this->checkMetadata(ConfigManager::SCOPE_PROFILE, $owner, $profile['metadata']);
            foreach (['dialogue' => $profile['dialogue'], 'tts' => ['tts' => $profile['tts']], 'itt' => ['itt' => $profile['itt']]] as $type => $fields) {
                foreach ($fields as $field => $id) {
                    if ($id !== null && !$this->connectorExists($type === 'dialogue' ? 'llm' : $type, $id)) {
                        $this->anomaly('missing_connector', ['owner' => $owner, 'field' => $field, 'connector_id' => $id]);
                    }
                }
            }
            foreach ($this->layered as $key => $scopes) {
                if (!in_array(ConfigManager::SCOPE_PROFILE, $scopes, true)) {
                    continue;
                }
                $value = $this->manager->appliedOverride($key, $profile['metadata']);
                if ($value !== null && $value === $this->baseline[$key][0] && (int) $profileId !== $this->defaultId) {
                    $this->equalPins[] = ['owner' => $owner, 'key' => $key];
                }
            }
        }
    }

    /**
     * Models the enabled test of the middle-term SQL before it read the PHP value, and records where it disagreed.
     *
     * That SQL read only the exact key, compared LOWER() without trimming,
     * then fell back to the global switch. The active flag and actor link are
     * not modeled. The new SQL gives the PHP value, so each NPC listed here
     * changes when the new code runs; this is intended.
     */
    private function checkSqlMiddleTerm(string $owner, ?int $profileId, ?array $metadata, mixed $php): void
    {
        $profile = $this->snapshot['profiles'][$profileId ?? $this->defaultId] ?? null;
        $word = self::sqlBoolWord($metadata) ?? self::sqlBoolWord($profile['metadata'] ?? null) ?? self::sqlBoolWord($this->npcDefaults)
            ?? ($this->legacyGlobal[ConfigManager::MIDDLE_TERM_ENABLED] === true ? 'true' : 'false');
        $sql = in_array($word, ConfigManager::TRUE_WORDS, true);
        if ($sql !== ($php === true)) {
            $this->sqlMiddleTerm[] = ['owner' => $owner, 'php' => $php === true, 'sql' => $sql];
            $this->anomaly('worker_normalization', ['owner' => $owner, 'key' => ConfigManager::MIDDLE_TERM_ENABLED], 'info');
        }
    }

    private static function sqlBoolWord(?array $metadata): ?string
    {
        $settings = $metadata[ConfigManager::OVERRIDES_FIELD] ?? null;
        if (!is_array($settings) || ($settings !== [] && array_is_list($settings)) || !array_key_exists(ConfigManager::MIDDLE_TERM_ENABLED, $settings)) {
            return null;
        }
        $value = $settings[ConfigManager::MIDDLE_TERM_ENABLED];
        $text = match (true) {
            is_bool($value) => $value ? 'true' : 'false',
            is_int($value), is_string($value) => strtolower((string) $value),
            default => null,
        };

        return in_array($text, [...ConfigManager::TRUE_WORDS, ...ConfigManager::FALSE_WORDS], true) ? $text : null;
    }

    /**
     * An unassigned NPC inherits the default profile before the migration; it keeps each differing value.
     *
     * An NPC with an assigned or missing profile resolves the same way in
     * both models, because Global is unchanged. An explicit NPC value, equal
     * or not, stays as it is.
     */
    private function planCharacters(): void
    {
        foreach ($this->snapshot['npcs'] as $characterId => $npc) {
            $owner = "npc #{$characterId}";
            $this->checkMetadata(ConfigManager::SCOPE_NPC, $owner, $npc['metadata']);
            $this->reference($npc['profile_id'], 'npcs', $owner);
            // Once applied, an NPC without a profile already inherits Global: there is nothing left to keep.
            if ($npc['profile_id'] !== null || ($this->snapshot['applied'] ?? false)) {
                continue;
            }
            [$pins, $compat] = $this->plan($owner, $npc['metadata'], $npc['metadata_shape']);
            if ($pins !== []) {
                $this->characterPins[(int) $characterId] = $pins;
            }
            if ($compat !== []) {
                $this->profileCompat[(int) $characterId] = $compat;
            }
        }
    }

    /**
     * Returns the pins and the profile-only values that keep the default profile's values for metadata resolved without a profile.
     *
     * A value the metadata already sets validly stays. An invalid stored
     * value or a non-object "settings" value would have to be replaced to
     * hold a pin, and metadata that is not an object or null cannot take
     * either; those are blockers, as is an existing compatibility field.
     *
     * @return array{0: array<string, mixed>, 1: array<string, mixed>}
     */
    private function plan(string $owner, ?array $metadata, string $shape): array
    {
        $pins = [];
        $compat = [];
        foreach ($this->defaultValues as $key => $value) {
            if (!in_array(ConfigManager::SCOPE_NPC, $this->layered[$key], true)) {
                $compat[$key] = $value;
            } elseif ($this->manager->appliedOverride($key, $metadata) !== null) {
                continue;
            } elseif ($this->manager->overrideStatus($key, $metadata)['present'] || self::malformed($metadata)) {
                $this->blocker('invalid_override_blocks_pin', ['owner' => $owner, 'key' => $key]);
            } else {
                $pins[$key] = $value;
            }
        }
        if (($pins !== [] || $compat !== []) && $shape === 'other') {
            $this->blocker('malformed_metadata', ['owner' => $owner]);
        }
        if ($compat !== [] && array_key_exists(ConfigManager::COMPAT_PROFILE_FIELD, $metadata ?? [])) {
            $this->blocker('compat_field_present', ['owner' => $owner]);
        }

        return [$pins, $compat];
    }

    /** Returns metadata as the migration writes it: pins added to "settings", profile-only values in the compatibility field. */
    private function projectedMetadata(?array $metadata, array $pins, array $compat): ?array
    {
        if ($pins === [] && $compat === []) {
            return $metadata;
        }
        $projected = $metadata ?? [];
        if ($pins !== []) {
            $settings = $projected[ConfigManager::OVERRIDES_FIELD] ?? [];
            $projected[ConfigManager::OVERRIDES_FIELD] = (is_array($settings) ? $settings : []) + $pins;
        }
        if ($compat !== []) {
            $projected[ConfigManager::COMPAT_PROFILE_FIELD] = ['profile_id' => $this->defaultId, ConfigManager::OVERRIDES_FIELD => $compat];
        }

        return $projected;
    }

    private function npcReport(int $characterId, array $npc): array
    {
        $owner = "npc #{$characterId}";
        $profileId = $npc['profile_id'];
        $state = $profileId === null ? 'unassigned'
            : ($profileId === $this->defaultId ? 'default_profile' : (isset($this->snapshot['profiles'][$profileId]) ? 'assigned' : 'missing_profile'));
        if ($state === 'missing_profile') {
            $this->anomaly('missing_profile', ['owner' => $owner, 'profile_id' => $profileId]);
        }
        $pins = $this->characterPins[$characterId] ?? [];
        $projected = $this->projectedMetadata($npc['metadata'], $pins, $this->profileCompat[$characterId] ?? []);
        $settings = $this->compareSettings($owner, $profileId, $npc['metadata'], $projected, $pins, true);
        $this->checkSqlMiddleTerm($owner, $profileId, $npc['metadata'], $settings[ConfigManager::MIDDLE_TERM_ENABLED]['value'] ?? null);
        $connectors = $this->compareConnectors($owner, $profileId);
        $voice = is_string($npc['voice']) && trim($npc['voice']) !== '' ? $npc['voice'] : null;
        if ($voice === null) {
            $this->anomaly('no_stored_voice', ['owner' => $owner], 'info');
        }

        return ['name' => $npc['name'], 'profile_id' => $profileId, 'profile_state' => $state, 'stored_voice_id' => $voice,
            'settings' => $settings, 'connectors' => $connectors];
    }

    /**
     * Resolves every layered setting three ways and records any difference from the legacy outcome.
     *
     * Legacy: the resolver with the default-profile fallback on the stored
     * metadata. Proposed: the migrated resolver on the projected metadata.
     * Reader: the resolver with the fallback on the projected metadata, as a
     * read that saw the migration row missing but the migrated NPC row would.
     */
    private function compareSettings(string $owner, ?int $profileId, ?array $metadata, ?array $projected, array $pins, bool $live): array
    {
        $ownerProfile = $this->snapshot['profiles'][$profileId ?? $this->defaultId]['metadata'] ?? null;
        $proposedProfile = $profileId === null
            ? [ConfigManager::OVERRIDES_FIELD => ConfigManager::compatProfileOf($projected)[0]]
            : ($this->snapshot['profiles'][$profileId]['metadata'] ?? null);
        $settings = [];
        foreach ($this->layered as $key => $scopes) {
            // Below the profile level: the NPC defaults profile, else Global, in every model.
            $global = $this->baseline[$key];
            $legacy = $this->resolve($key, $scopes, $metadata, $ownerProfile, ...$global);
            $proposed = $this->resolve($key, $scopes, $projected, $proposedProfile, ...$global);
            $reader = $this->resolve($key, $scopes, $projected, $ownerProfile, ...$global);
            if ($proposed[1] === ConfigManager::SCOPE_NPC && array_key_exists($key, $pins)) {
                $proposed[1] = 'npc_pin';
            } elseif ($proposed[1] === ConfigManager::SCOPE_PROFILE && $profileId === null) {
                $proposed[1] = 'profile_compat';
            }
            $this->settingChecks++;
            if ($legacy[0] !== $proposed[0]) {
                $this->mismatches[] = ['owner' => $owner, 'key' => $key, 'legacy_source' => $legacy[1], 'proposed_source' => $proposed[1]];
            }
            if ($legacy[0] !== $reader[0]) {
                $this->readerMismatches[] = ['owner' => $owner, 'key' => $key];
            }
            // An explicit NPC value equal to what it would inherit stays explicit.
            if ($live && $legacy[1] === ConfigManager::SCOPE_NPC
                && $legacy[0] === $this->resolve($key, $scopes, null, $ownerProfile, ...$global)[0]) {
                $this->equalPins[] = ['owner' => $owner, 'key' => $key];
            }
            $settings[$key] = ['value' => $legacy[0], 'legacy_source' => $legacy[1], 'proposed_source' => $proposed[1]];
        }

        return $settings;
    }

    /** @return array{0: mixed, 1: string} */
    private function resolve(string $key, array $scopes, ?array $npc, ?array $profile, mixed $global, string $globalSource): array
    {
        // The NPC text replaces shared guidance only when it is valid. A blank does. A missing or invalid one does not.
        if ($key === ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE) {
            $own = $this->manager->appliedOverride($key, $npc);
            if ($own !== null) {
                return [$own, ConfigManager::SCOPE_NPC];
            }
            $shared = ConfigManager::DIALOGUE_ROLEPLAY_GUIDANCE;

            return $this->resolve($shared, $this->layered[$shared], $npc, $profile, ...$this->baseline[$shared]);
        }
        $value = in_array(ConfigManager::SCOPE_NPC, $scopes, true) ? $this->manager->appliedOverride($key, $npc) : null;
        if ($value !== null) {
            return [$value, ConfigManager::SCOPE_NPC];
        }
        $value = in_array(ConfigManager::SCOPE_PROFILE, $scopes, true) ? $this->manager->appliedOverride($key, $profile) : null;
        if ($value !== null) {
            return [$value, ConfigManager::SCOPE_PROFILE];
        }

        return [$global, $globalSource];
    }

    /** Compares the four dialogue modes, the voice connector and vision for one profile assignment. */
    private function compareConnectors(string $owner, ?int $profileId, bool $vision = true): array
    {
        $result = [];
        foreach (array_keys(NpcDialogueModel::SLOTS) as $mode) {
            $result['dialogue'][$mode] = $this->compareChoice($owner, "dialogue.{$mode}", $this->dialogue($profileId, $mode, true), $this->dialogue($profileId, $mode, false), 'llm');
        }
        $result['tts'] = $this->compareChoice($owner, 'tts', $this->single($profileId, 'tts', true), $this->single($profileId, 'tts', false), 'tts');
        if ($vision) {
            $result['vision'] = $this->compareChoice($owner, 'vision', $this->single($profileId, 'itt', true), $this->single($profileId, 'itt', false), 'itt');
        }

        return $result;
    }

    private function compareChoice(string $owner, string $what, array $legacy, array $proposed, string $type): array
    {
        $this->connectorChecks++;
        $same = static fn (array $choice): array => [$choice['connector_id'], $choice['effective_mode'] ?? null, $choice['fallback']];
        if ($same($legacy) !== $same($proposed)) {
            $this->mismatches[] = ['owner' => $owner, 'key' => $what, 'legacy_source' => $legacy['source'], 'proposed_source' => $proposed['source']];
        }
        if ($legacy['connector_id'] !== null && !$this->connectorExists($type, $legacy['connector_id'])) {
            $this->anomaly('resolved_connector_missing', ['owner' => $owner, 'use' => $what, 'connector_id' => $legacy['connector_id'], 'fallback' => $legacy['fallback']]);
        }

        return $legacy + ['proposed_source' => $proposed['source']];
    }

    /**
     * NpcDialogueModel::forProfile() before (legacy) and after the apply (proposed), with the same mode order.
     *
     * Order for a non-Standard mode: profile mode, Global mode, profile
     * Standard, Global Standard. Legacy: the default profile's columns are
     * Global, and an NPC assigned to it reads them as Global. Proposed: the
     * planned Global settings, and the default profile is an assigned profile
     * like any other. An empty route is unset on both sides, including when
     * the explicit column is absent. An explicit connector ID, including 1,
     * is kept.
     */
    private function dialogue(?int $profileId, string $mode, bool $legacy): array
    {
        $globalOnly = $this->dialogueGlobalOnly();
        $useDefaultProfile = $legacy && !$globalOnly;
        $profile = $globalOnly || $profileId === null || ($useDefaultProfile && $profileId === $this->defaultId)
            ? null : ($this->snapshot['profiles'][$profileId] ?? null);
        foreach ($mode === NpcDialogueModel::STANDARD ? [$mode] : [$mode, NpcDialogueModel::STANDARD] as $slot) {
            $owned = $this->globalOwnsDialogueMode($slot);
            $id = $owned ? null : ($profile['dialogue'][$slot] ?? null);
            if ($id !== null) {
                return ['connector_id' => $id, 'effective_mode' => $slot, 'source' => NpcVoice::SOURCE_NPC_PROFILE, 'fallback' => false];
            }
            $readDefaultSlot = $useDefaultProfile && !$owned;
            $id = $readDefaultSlot ? ($this->defaultProfile['dialogue'][$slot] ?? null)
                : ConfigManager::connectorIdOf($this->connectorGlobals[ConfigManager::DIALOGUE_CONNECTORS[$slot]]);
            if ($id !== null) {
                return ['connector_id' => $id, 'effective_mode' => $slot,
                    'source' => $readDefaultSlot ? NpcVoice::SOURCE_DEFAULT_PROFILE : ConfigManager::SCOPE_GLOBAL, 'fallback' => false];
            }
        }
        return ['connector_id' => null, 'effective_mode' => NpcDialogueModel::STANDARD, 'source' => NpcVoice::SOURCE_UNSET, 'fallback' => false];
    }

    /** True only for the fresh boolean marker. Absent and every other stored value stay on the default-profile route. */
    private function dialogueGlobalOnly(): bool
    {
        return ($this->snapshot['global'][ConfigManager::DIALOGUE_GLOBAL_ONLY] ?? null) === true;
    }

    private function globalOwnsDialogueMode(string $mode): bool
    {
        return $this->dialogueGlobalOnly()
            || ($this->snapshot['global'][ConfigManager::DIALOGUE_GLOBAL_SELECTION_PREFIX . $mode] ?? null) === true;
    }

    /**
     * NpcVoice (tts) or NpcVision (itt) before (legacy) and after the apply (proposed): the profile, then Global.
     *
     * Legacy: the default profile's column is Global, except while the fresh
     * marker is stored: then the stored Global row is the only route and a
     * profile column is not an override. Proposed: the planned Global setting.
     * An empty voice or vision choice stays empty on both sides. An explicit
     * voice connector, including 4, is kept outside that fresh route.
     */
    private function single(?int $profileId, string $field, bool $legacy): array
    {
        $globalOnly = $this->dialogueGlobalOnly();
        $useDefaultProfile = $legacy && !$globalOnly;
        $own = $globalOnly || $profileId === null ? null : ($this->snapshot['profiles'][$profileId][$field] ?? null);
        if ($own !== null) {
            return ['connector_id' => $own, 'source' => NpcVoice::SOURCE_NPC_PROFILE, 'fallback' => false];
        }
        $inherited = $useDefaultProfile ? ($this->defaultProfile[$field] ?? null)
            : ConfigManager::connectorIdOf($this->connectorGlobals[$field === 'tts' ? ConfigManager::NPC_TTS_CONNECTOR_ID : ConfigManager::VISION_CONNECTOR_ID]);
        if ($inherited !== null) {
            return ['connector_id' => $inherited, 'source' => $useDefaultProfile ? NpcVoice::SOURCE_DEFAULT_PROFILE : ConfigManager::SCOPE_GLOBAL, 'fallback' => false];
        }

        return ['connector_id' => null, 'source' => $field === 'tts' ? NpcVoice::SOURCE_UNSET : NpcVision::SOURCE_DISABLED, 'fallback' => false];
    }

    /**
     * Checks what a load would restore from each save copy, and plans the translation of copies that restore unassigned.
     *
     * A copy with both a profile_id and a metadata field restores exactly
     * those; one restored without a profile gets its own pins and
     * compatibility field. A copy that lacks a field keeps the live column
     * as it is at the load, which no apply can know: a later assignment, a
     * later load or an edit can change it. Such a sparse copy is a blocker
     * (sparseKeys()) whenever its outcome would depend on that column, and is
     * never rewritten. A copy without either field restores the live row.
     */
    private function snapshotReport(): array
    {
        $checked = 0;
        $orphans = 0;
        $copies = [];
        // Pins a load may bring into live metadata: the live row's, and those of translated copies.
        $pinned = $this->characterPins;
        foreach ($this->snapshot['history'] as $copy) {
            $characterId = $copy['character_id'];
            $live = $this->snapshot['npcs'][$characterId] ?? null;
            $owner = "npc #{$characterId} save copy {$copy['saved_gamets']}";
            if ($live === null) {
                // A restore does not recreate a hard-deleted owner, so the copy is not resolved; its profile reference is still reported.
                $orphans++;
                $this->reference($copy['has_profile_id'] ? $copy['profile_id'] : null, 'orphan_snapshots', $owner);
                continue;
            }
            $checked++;
            $pins = [];
            $compat = [];
            if ($copy['has_profile_id'] && $copy['has_metadata'] && $copy['profile_id'] === null && !($this->snapshot['applied'] ?? false)) {
                [$pins, $compat] = $this->plan($owner, $copy['metadata'], $copy['metadata_shape']);
            }
            if ($pins !== [] || $compat !== []) {
                $this->translations[] = ['character_id' => $characterId, 'saved_gamets' => $copy['saved_gamets'], 'pins' => $pins, 'compat' => $compat];
                $pinned[$characterId] = ($pinned[$characterId] ?? []) + $pins;
            }
            $copies[] = [$copy, $live, $owner, $pins, $compat];
        }
        foreach ($copies as [$copy, $live, $owner, $pins, $compat]) {
            $characterId = $copy['character_id'];
            $profileId = $copy['has_profile_id'] ? $copy['profile_id'] : $live['profile_id'];
            $this->reference($profileId, 'snapshots', $owner);
            if ($profileId !== null && !isset($this->snapshot['profiles'][$profileId])) {
                $this->anomaly('missing_profile', ['owner' => $owner, 'profile_id' => $profileId]);
            }
            $this->compareConnectors($owner, $profileId);
            $sparse = $this->sparseKeys($copy, array_keys($pinned[$characterId] ?? []));
            if ($sparse !== null) {
                $this->blocker('snapshot_sparse_ambiguous', ['owner' => $owner] + $sparse);
                continue;
            }
            if ($copy['has_metadata']) {
                $metadata = $copy['metadata'];
                $projected = $this->projectedMetadata($metadata, $pins, $compat);
            } else {
                $metadata = $live['metadata'];
                $projected = $this->projectedMetadata($metadata, $this->characterPins[$characterId] ?? [], $this->profileCompat[$characterId] ?? []);
            }
            $before = count($this->mismatches);
            $this->compareSettings($owner, $profileId, $metadata, $projected, $pins, false);
            $keys = array_column(array_slice($this->mismatches, $before), 'key');
            if ($keys !== []) {
                $this->blocker('snapshot_unpreservable', ['owner' => $owner, 'profile_id' => $profileId, 'keys' => $keys]);
            }
        }

        return ['checked' => $checked, 'orphans' => $orphans, 'translated' => count($this->translations)];
    }

    /**
     * Returns what makes a sparse copy's restored outcome depend on the live row at the load, or null when it does not.
     *
     * Without a profile_id, its own metadata restores with whatever profile
     * the NPC then has: a pin would override an assigned profile, and without
     * one an unassigned NPC would lose the default profile's values. Without
     * metadata, an unassigned copy restores whatever metadata is live, which
     * need not hold pins, and an assigned one may restore pins (from the live
     * row or a loaded translated copy) over its profile.
     *
     * @param list<string> $pinnedKeys Keys that may be pinned in this character's live metadata after a load.
     * @return array{missing: string, keys: list<string>}|null
     */
    private function sparseKeys(array $copy, array $pinnedKeys): ?array
    {
        if ($this->snapshot['applied'] ?? false) {
            return null;
        }
        if (!$copy['has_profile_id'] && $copy['has_metadata']) {
            $keys = $this->inheritedKeys($copy['metadata']);
        } elseif ($copy['has_profile_id'] && !$copy['has_metadata']) {
            $keys = $copy['profile_id'] === null ? array_keys($this->defaultValues) : $pinnedKeys;
        } else {
            return null;
        }

        return $keys === [] ? null : ['missing' => $copy['has_profile_id'] ? 'metadata' : 'profile_id', 'keys' => $keys];
    }

    /**
     * Returns the keys whose default-profile value metadata resolved without a profile would inherit: those plan() would translate.
     *
     * @return list<string>
     */
    private function inheritedKeys(?array $metadata): array
    {
        $keys = [];
        foreach ($this->defaultValues as $key => $value) {
            if (!in_array(ConfigManager::SCOPE_NPC, $this->layered[$key], true) || $this->manager->appliedOverride($key, $metadata) === null) {
                $keys[] = $key;
            }
        }

        return $keys;
    }

    /** Narrator definitions name a profile directly and use only its dialogue and voice connectors. */
    private function narratorReport(): array
    {
        $narrators = [];
        foreach ($this->snapshot['narrators'] as $definition) {
            $owner = "narrator {$definition['narrator_id']} definition {$definition['definition_id']}";
            $profileId = $definition['profile_id'];
            $this->reference($profileId, 'narrators', $owner);
            if ($profileId !== null && !isset($this->snapshot['profiles'][$profileId])) {
                // NarratorCheckpoints refuses a reply for such a definition, before and after.
                $this->anomaly('missing_profile', ['owner' => $owner, 'profile_id' => $profileId]);
            }
            $narrators[] = $definition + ['connectors' => $this->compareConnectors($owner, $profileId, false)];
        }

        return $narrators;
    }

    private function checkMetadata(string $scope, string $owner, ?array $metadata): void
    {
        foreach ($this->manager->metadataWarnings($scope, $metadata) as $warning) {
            // An unknown stored name is free text; it is reported as a bounded label.
            $warning = preg_replace_callback('/^Unknown stored setting (.*) is ignored\.$/s', static fn (array $m): string => 'Unknown stored setting ' . self::label($m[1]) . ' is ignored.', $warning);
            $this->anomaly('stored_settings_ignored', ['owner' => $owner, 'warning' => $warning]);
        }
        foreach ($this->layered as $key => $scopes) {
            $status = $this->manager->overrideStatus($key, $metadata);
            if ($status['present'] && !$status['valid'] && in_array($scope, $scopes, true)) {
                $this->anomaly('invalid_override', ['owner' => $owner, 'key' => $key]);
            }
        }
    }

    private function reference(?int $profileId, string $kind, string $owner): void
    {
        if ($profileId === null) {
            return;
        }
        $this->references[$profileId] ??= ['npcs' => 0, 'snapshots' => 0, 'orphan_snapshots' => 0, 'rules' => 0, 'narrators' => 0];
        $this->references[$profileId][$kind]++;
        if ($kind === 'rules' && !isset($this->snapshot['profiles'][$profileId])) {
            $this->anomaly('missing_profile', ['owner' => $owner, 'profile_id' => $profileId]);
        }
    }

    private function conversationMode(): string
    {
        // Rotate is a saved mode. The four connector slots compared above are unchanged.
        $mode = $this->snapshot['global'][ConfigManager::CONVERSATION_MODE] ?? NpcDialogueModel::STANDARD;

        return in_array($mode, ConfigManager::CONVERSATION_MODES, true) ? $mode : 'invalid';
    }

    /** A stored name as a bounded label: kept when it looks like a setting key, otherwise a short hash. */
    private static function label(string $name): string
    {
        return preg_match('/^[A-Za-z0-9_.]{1,64}$/', $name) === 1 ? $name : 'sha256:' . substr(hash('sha256', $name), 0, 12);
    }

    /** A pin cannot be added to a stored "settings" value that is not an object without replacing it. */
    private static function malformed(?array $metadata): bool
    {
        if (!array_key_exists(ConfigManager::OVERRIDES_FIELD, $metadata ?? [])) {
            return false;
        }
        $settings = $metadata[ConfigManager::OVERRIDES_FIELD];

        return !is_array($settings) || ($settings !== [] && array_is_list($settings));
    }

    private function connectorExists(string $type, int $id): bool
    {
        return in_array($id, $this->snapshot['connectors'][$type] ?? [], true);
    }

    private function anomaly(string $code, array $details, string $level = 'error'): void
    {
        $this->anomalies[] = ['code' => $code, 'level' => $level] + $details;
    }

    private function blocker(string $code, array $details): void
    {
        $this->blockers[] = ['code' => $code] + $details;
    }
}
