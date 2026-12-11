<?php

declare(strict_types=1);

namespace Chevo\Tests\ConfigManager;

use Chevo\Core\DbManager\Database;
use Chevo\Core\Entities\Base\AbstractConfigSetting;
use Chevo\Core\Entities\Base\AbstractIttConnector;
use Chevo\Core\Entities\Base\AbstractLlmConnector;
use Chevo\Core\Entities\Base\AbstractNpc;
use Chevo\Core\Entities\Base\AbstractNpcHistory;
use Chevo\Core\Entities\Base\AbstractNpcProfileRule;
use Chevo\Core\Entities\Base\AbstractProfile;
use Chevo\Core\Entities\Base\AbstractSttConnector;
use Chevo\Core\Entities\Base\AbstractTtsConnector;
use Chevo\Core\Entities\System\Npc;
use Chevo\Managers\ActionsManager\CompanionOrders;
use Chevo\Managers\CharacterManager\NpcDialogueModel;
use Chevo\Managers\CharacterManager\NpcVision;
use Chevo\Managers\CharacterManager\NpcVoice;
use Chevo\Managers\ConfigManager\ConfigManager;
use Chevo\Managers\ConfigManager\SettingsMigration;
use Chevo\Managers\ConfigManager\SettingsProjection;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\DriverManager;
use Doctrine\ORM\EntityManager;
use Doctrine\ORM\ORMSetup;
use Doctrine\ORM\Tools\SchemaTool;
use PHPUnit\Framework\TestCase;

/** Checks the settings projection on a disposable SQLite fixture against the runtime resolvers, before and after the migration's writes. */
final class SettingsProjectionTest extends TestCase
{
    private const WORDS = ConfigManager::DIALOGUE_REPLY_WORD_TARGET;
    private const BOOKS = ConfigManager::CONTEXT_INCLUDE_BOOK_READ;
    private const GUIDANCE = ConfigManager::DIALOGUE_ROLEPLAY_GUIDANCE;
    private const LANGUAGE = ConfigManager::DIALOGUE_REPLY_LANGUAGE;

    private EntityManager $entityManager;
    private Connection $db;

    protected function setUp(): void
    {
        Database::registerTypes();
        $configuration = ORMSetup::createAttributeMetadataConfiguration([__DIR__ . '/../../core/entities/base'], true);
        $configuration->enableNativeLazyObjects(true);
        $this->entityManager = new EntityManager(
            DriverManager::getConnection(['driver' => 'pdo_sqlite', 'memory' => true], $configuration),
            $configuration
        );
        (new SchemaTool($this->entityManager))->createSchema(array_map($this->entityManager->getClassMetadata(...), [
            AbstractConfigSetting::class, AbstractProfile::class, AbstractNpc::class, AbstractNpcHistory::class,
            AbstractNpcProfileRule::class, AbstractLlmConnector::class, AbstractTtsConnector::class, AbstractIttConnector::class,
            AbstractSttConnector::class,
        ]));
        Database::bootWith($this->entityManager);
        $this->db = $this->entityManager->getConnection();
        $this->db->executeStatement('CREATE TABLE core_narrator_definition (playthrough_id TEXT, narrator_id TEXT, definition_id TEXT, settings TEXT)');

        foreach ([1, 2, 3, 4, 5] as $id) {
            $this->db->insert('core_llm_connector', ['id' => $id, 'enforce_json' => 1, 'prefill_json' => 0]);
        }
        foreach ([4, 7] as $id) {
            $this->db->insert('core_tts_connector', ['id' => $id]);
        }
        $this->db->insert('core_itt_connector', ['id' => 9]);
        $this->db->insert('core_stt_connector', ['id' => 6]);
        $this->global(ConfigManager::STT_CONNECTOR_ID, 6);
        $this->global(self::WORDS, 50);
        $this->global(self::GUIDANCE, 'Speak plainly.');
        $this->global(ConfigManager::CONVERSATION_MODE, 'fast');
        // The default profile: an intentional false, an explicit blank and a legacy key spelling.
        $this->profile(1, 'Default', ['llm_primary_id' => 2, 'llm_secondary_id' => 3, 'tts_connector_id' => 7],
            [self::WORDS => 120, self::BOOKS => false, self::GUIDANCE => '', self::LANGUAGE => 'de', 'CONTEXT_MAX_EVENTS' => 40]);
        $this->profile(2, 'Scholars', ['llm_primary_id' => 4, 'itt_connector_id' => 9], []);
        $this->profile(3, 'Pinned', ['llm_tertiary_id' => 5, 'tts_connector_id' => 4],
            [self::WORDS => 50, self::LANGUAGE => 'de', ConfigManager::COMPANION_COMMENTS_CHANCE => 0]);
        $this->profile(4, 'Empty', [], null);
        $this->npc(10, 'Lydia', null, 'femalenord', [self::WORDS => 0, self::BOOKS => false]);
        $this->npc(11, 'Faendal', 1, '', null);
        $this->npc(12, 'Camilla', 2, 'femaleeventoned', [self::BOOKS => 'off']);
        $this->npc(13, 'Sven', 3, 'malenord', [self::WORDS => 50]);
        $this->npc(14, 'Brelyna', 4, null, null);
        $this->copy(12, 100, ['profile_id' => 4, 'metadata' => ['settings' => []]]);
        $this->copy(99, 100, ['profile_id' => 2]);
        $this->db->insert('core_npc_profile_rule', ['id' => 1, 'label' => 'Mages', 'enabled' => 1, 'priority' => 0, 'profile_id' => 2]);
        $this->narrator('n1', null);
        $this->narrator('n2', 3);
    }

    public function testProjectionKeepsGlobalAndPlansUnassignedCharacters(): void
    {
        $report = $this->preview();
        $this->assertRuntimeParity($report);
        self::assertSame([], $report['parity']['mismatches']);
        self::assertSame([], $report['blockers']);
        self::assertSame([], $report['parity']['legacy_php_reader_mismatches']);
        self::assertSame([], $report['legacy_sql']['middle_term_differences']);
        // The stored STT connector exists.
        self::assertNotContains('missing_connector', array_column($report['anomalies'], 'code'));
        self::assertSame(['version' => SettingsMigration::VERSION, 'applied' => false], $report['migration']);
        self::assertTrue($report['activation']['allowed']);
        self::assertSame(5, $report['parity']['npcs']);
        self::assertSame(['checked' => 1, 'orphans' => 1, 'translated' => 0], $report['snapshots']);

        // Global is not written; the default profile's differing values, false and blank included, are reported.
        $differences = $report['proposed']['default_profile_differences'];
        self::assertArrayNotHasKey('global', $report['proposed']);
        self::assertSame(['value' => 120, 'global' => 50, 'global_source' => 'global', 'character_pin' => true], $differences[self::WORDS]);
        self::assertSame(['value' => 40, 'global' => 30, 'global_source' => 'default', 'character_pin' => true], $differences[ConfigManager::CONTEXT_MAX_EVENTS]);
        self::assertFalse($differences[self::BOOKS]['value']);
        self::assertSame(['value' => '', 'global' => 'Speak plainly.', 'global_source' => 'global', 'character_pin' => false], $differences[self::GUIDANCE]);

        // Only the unassigned NPC is planned, where it has no explicit value; an assigned empty profile keeps Global.
        $npcs = $report['npcs'];
        self::assertSame([10 => [self::LANGUAGE => 'de', ConfigManager::CONTEXT_MAX_EVENTS => 40]], $report['proposed']['character_pins']);
        // The profile-only guidance, an explicit blank, is kept in the compatibility field instead of a pin.
        self::assertSame([10 => [self::GUIDANCE => '']], $report['proposed']['profile_compat']);
        self::assertSame(['', 'profile', 'profile_compat'], array_values($npcs[10]['settings'][self::GUIDANCE]));
        // No NPC value yet: Lydia keeps the default profile's blank, and Brelyna keeps the global text.
        $guidance = new ConfigManager();
        self::assertSame(
            ['key' => ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 'value' => '', 'source' => 'profile', 'profile_id' => 1],
            $guidance->explain(ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 10)
        );
        self::assertSame(
            ['key' => ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 'value' => 'Speak plainly.', 'source' => 'global', 'profile_id' => 4],
            $guidance->explain(ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 14)
        );
        self::assertSame(['de', 'profile', 'npc_pin'], array_values($npcs[10]['settings'][self::LANGUAGE]));
        self::assertSame([50, 'global', 'global'], array_values($npcs[14]['settings'][self::WORDS]));
        // Explicit values stay explicit, false and zero included.
        self::assertSame([0, 'npc'], [$npcs[10]['settings'][self::WORDS]['value'], $npcs[10]['settings'][self::WORDS]['proposed_source']]);
        self::assertFalse($npcs[12]['settings'][self::BOOKS]['value']);
        self::assertSame(0, $npcs[13]['settings'][ConfigManager::COMPANION_COMMENTS_CHANCE]['value']);
        self::assertContains(['owner' => 'profile #3', 'key' => self::WORDS], $report['equal_pins']);
        self::assertContains(['owner' => 'npc #13', 'key' => self::WORDS], $report['equal_pins']);
        // An unassigned NPC's value equal to the default profile's is kept and reported.
        self::assertContains(['owner' => 'npc #10', 'key' => self::BOOKS], $report['equal_pins']);

        // Mode order: profile mode, default mode, profile Standard, default Standard.
        $modes = static fn (int $id): array => array_map(static fn (array $c): array => [$c['connector_id'], $c['effective_mode']], $npcs[$id]['connectors']['dialogue']);
        self::assertSame(['standard' => [4, 'standard'], 'fast' => [3, 'fast'], 'powerful' => [4, 'standard'], 'experimental' => [4, 'standard']], $modes(12));
        self::assertSame(['standard' => [2, 'standard'], 'fast' => [3, 'fast'], 'powerful' => [5, 'powerful'], 'experimental' => [2, 'standard']], $modes(13));
        self::assertSame([4, 7, 7], [$npcs[13]['connectors']['tts']['connector_id'], $npcs[12]['connectors']['tts']['connector_id'], $npcs[10]['connectors']['tts']['connector_id']]);
        self::assertSame([9, null], [$npcs[12]['connectors']['vision']['connector_id'], $npcs[13]['connectors']['vision']['connector_id']]);
        self::assertSame(['femalenord', null, 'malenord'], [$npcs[10]['stored_voice_id'], $npcs[11]['stored_voice_id'], $npcs[13]['stored_voice_id']]);
        self::assertSame(5, $report['narrators'][1]['connectors']['dialogue']['powerful']['connector_id']);
        // Global gets the default profile row's explicit connectors. Empty columns are not filled in.
        self::assertSame([ConfigManager::DIALOGUE_CONNECTORS['fast'] => 3, ConfigManager::DIALOGUE_CONNECTORS['standard'] => 2,
            ConfigManager::NPC_TTS_CONNECTOR_ID => 7], $report['proposed']['global_connectors']);
        self::assertSame([2, 'standard', 'default_profile', 'global'], array_values(array_intersect_key($report['global']['dialogue']['experimental'],
            ['connector_id' => 1, 'effective_mode' => 1, 'source' => 1, 'proposed_source' => 1])));
        // An NPC assigned to the default profile reads that profile once applied.
        self::assertSame(['default_profile', 'npc_profile'], [$npcs[11]['connectors']['dialogue']['fast']['source'], $npcs[11]['connectors']['dialogue']['fast']['proposed_source']]);
        // A copy of a deleted NPC is never restored or resolved, but its reference is still reported.
        self::assertSame(['npcs' => 1, 'snapshots' => 0, 'orphan_snapshots' => 1, 'rules' => 1, 'narrators' => 0, 'exists' => true], $report['retained_profile_refs'][2]);
        self::assertSame(['npcs' => 1, 'snapshots' => 1, 'orphan_snapshots' => 0, 'rules' => 0, 'narrators' => 0, 'exists' => true], $report['retained_profile_refs'][4]);
        self::assertSame('fast', $report['conversation_mode']);

        // A preview is stable until the data or the default profile ID changes.
        self::assertSame($report['preview_digest'], $this->preview()['preview_digest']);
        self::assertNotSame($report['preview_digest'], SettingsProjection::preview($this->db, new ConfigManager(), 2)['preview_digest']);
        $this->db->update('core_npc', ['voiceid' => 'malenord'], ['character_id' => 11]);
        self::assertNotSame($report['preview_digest'], $this->preview()['preview_digest']);
    }

    /** Writes the planned values and the migration row to the disposable fixture, as an apply does, and checks the runtime readers keep every outcome. */
    public function testMigratedDataKeepsRuntimeOutcomes(): void
    {
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => [self::WORDS => 120, self::BOOKS => false, self::GUIDANCE => '',
            self::LANGUAGE => 'de', 'CONTEXT_MAX_EVENTS' => 40, ConfigManager::CONTEXT_INCLUDE_NEARBY_ITEMS => false]])], ['id' => 1]);
        $before = $this->preview();
        self::assertTrue($before['activation']['allowed']);
        self::assertArrayNotHasKey('pending', $before['activation']);
        $globalRows = $this->globalRows();
        $unscoped = $this->unscopedValues();
        self::assertFalse((new ConfigManager())->nearbyItemsEnabled(10));
        foreach ($before['npcs'] as $characterId => $npc) {
            $pins = $before['proposed']['character_pins'][$characterId] ?? [];
            $compat = $before['proposed']['profile_compat'][$characterId] ?? [];
            if ($pins === [] && $compat === []) {
                continue;
            }
            $metadata = json_decode((string) $this->db->fetchOne('SELECT metadata FROM core_npc WHERE character_id = ?', [$characterId]), true) ?? [];
            $metadata['settings'] = (is_array($metadata['settings'] ?? null) ? $metadata['settings'] : []) + $pins;
            $metadata[ConfigManager::COMPAT_PROFILE_FIELD] = ['profile_id' => 1, 'settings' => $compat];
            $this->db->update('core_npc', ['metadata' => json_encode($metadata)], ['character_id' => $characterId]);
        }
        $seeds = $before['proposed']['global_connectors'];
        foreach ($seeds as $key => $value) {
            $this->global($key, $value);
        }
        $this->global(ConfigManager::SETTINGS_MIGRATION_KEY, ['version' => SettingsMigration::VERSION]);
        $this->entityManager->clear();

        // Every NPC resolves as before the migration, connectors included, now with the sources the preview proposed.
        $this->assertRuntimeParity($before, true);
        self::assertSame(['connector_id' => 2, 'source' => 'global', 'profile_id' => null, 'effective_mode' => 'standard'], NpcDialogueModel::connectorFor(null, 'powerful'));
        $manager = new ConfigManager();
        // The editor still sees each source as before: the pin as an NPC override, the kept guidance as the default profile's.
        self::assertSame(['key' => self::GUIDANCE, 'value' => '', 'source' => 'profile', 'profile_id' => 1], $manager->explain(self::GUIDANCE, 10));
        self::assertSame(
            ['key' => ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 'value' => '', 'source' => 'profile', 'profile_id' => 1],
            $manager->explain(ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 10)
        );
        self::assertSame(['key' => self::LANGUAGE, 'value' => 'de', 'source' => 'npc', 'profile_id' => 1], $manager->explain(self::LANGUAGE, 10));
        self::assertFalse($manager->nearbyItemsEnabled(10));
        // Reads without a character see the same Global values; only the added connector settings are new.
        self::assertSame($globalRows, array_values(array_filter($this->globalRows(), static fn (array $row): bool => !isset($seeds[$row['config_key']]))));
        self::assertSame(array_diff_key($unscoped, $seeds), array_diff_key($this->unscopedValues(), $seeds));

        // A character without a profile created now inherits Global, not the default profile.
        $this->npc(16, 'Aela', null, 'femalehuntress', null);
        self::assertSame(['key' => self::WORDS, 'value' => 50, 'source' => 'global', 'profile_id' => null], $manager->explain(self::WORDS, 16));
        self::assertSame('Speak plainly.', $manager->explain(self::GUIDANCE, 16)['value']);
        self::assertSame('Speak plainly.', $manager->explain(ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 16)['value']);
        self::assertTrue($manager->nearbyItemsEnabled(16));
        // An explicit blank suppresses only this NPC. A value that is not text falls back, and prompt_head stays untouched.
        $head = $this->db->fetchOne('SELECT prompt_head FROM core_npc WHERE character_id = 12');
        $this->replaceNpcSettings(12, [self::BOOKS => 'off', ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE => '']);
        $this->entityManager->clear();
        $blank = (new ConfigManager())->explain(ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 12);
        self::assertSame('', $blank['value']);
        self::assertSame('npc', $blank['source']);
        self::assertSame('Speak plainly.', (new ConfigManager())->explain(self::GUIDANCE, 12)['value']);
        self::assertSame($head, $this->db->fetchOne('SELECT prompt_head FROM core_npc WHERE character_id = 12'));
        $this->replaceNpcSettings(12, [self::BOOKS => 'off', ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE => 4]);
        $this->entityManager->clear();
        $invalid = (new ConfigManager())->explain(ConfigManager::DIALOGUE_NPC_ROLEPLAY_GUIDANCE, 12);
        self::assertSame('Speak plainly.', $invalid['value']);
        self::assertSame('global', $invalid['source']);
        self::assertContains('npc', $invalid['ignored'] ?? []);
        // Its connectors come from Global too.
        self::assertSame(['connector_id' => 2, 'source' => 'global'], array_intersect_key(NpcDialogueModel::connectorFor(16), ['connector_id' => 1, 'source' => 1]));

        // A later Global edit reaches NPCs without a profile, not those assigned to the default profile, whose row is kept.
        $this->db->update('core_config_setting', ['config_value' => '5'], ['config_key' => ConfigManager::DIALOGUE_CONNECTORS['fast']]);
        $this->entityManager->clear();
        self::assertSame([5, 'global'], array_values(array_intersect_key(NpcDialogueModel::connectorFor(10, 'fast'), ['connector_id' => 1, 'source' => 1])));
        self::assertSame([3, 'npc_profile'], array_values(array_intersect_key(NpcDialogueModel::connectorFor(11, 'fast'), ['connector_id' => 1, 'source' => 1])));

        // Once applied, the preview offers nothing more.
        $after = $this->preview();
        self::assertTrue($after['migration']['applied']);
        self::assertFalse($after['activation']['allowed']);
        self::assertSame([], $after['proposed']['character_pins']);
    }

    public function testInvalidReferencesAndDataAreReportedAndBlockActivation(): void
    {
        $this->db->update('core_profiles', ['llm_primary_id' => null, 'tts_connector_id' => null], ['id' => 1]);
        $this->db->update('core_profiles', ['llm_quaternary_id' => 98], ['id' => 3]);
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => [ConfigManager::CONTEXT_MAX_EVENTS => 'lots']])], ['id' => 2]);
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => ['not', 'an', 'object']])], ['id' => 4]);
        $this->npc(20, 'Ghost', 77, 'maleguard', ['unknown.setting' => 1]);
        // Unassigned NPCs whose stored settings conflict with a pin.
        $this->npc(21, 'Erandur', null, 'maledunmer', [self::WORDS => 'lots']);
        $this->npc(22, 'Ysolda', null, 'femaleyoungeager', ['not', 'an', 'object']);
        $this->copy(13, 200, ['profile_id' => 88, 'metadata' => []]);
        $this->db->insert('core_npc_profile_rule', ['id' => 2, 'label' => 'Gone', 'enabled' => 1, 'priority' => 1, 'profile_id' => 55]);
        $this->narrator('n3', 66);

        $report = $this->preview();
        $this->assertRuntimeParity($report);
        $codes = array_count_values(array_column(array_filter($report['anomalies'], static fn (array $a): bool => $a['level'] === 'error'), 'code'));
        self::assertSame(2, $codes['invalid_override']);
        self::assertSame(3, $codes['stored_settings_ignored']);
        self::assertSame(4, $codes['missing_profile']);
        self::assertSame(1, $codes['missing_connector']);
        self::assertContains(['code' => 'invalid_override_blocks_pin', 'owner' => 'npc #21', 'key' => self::WORDS], $report['blockers']);
        self::assertContains(['code' => 'invalid_override_blocks_pin', 'owner' => 'npc #22', 'key' => self::BOOKS], $report['blockers']);
        // Global is unchanged, so invalid profile data and missing profiles resolve the same way in both models.
        $blocked = array_column($report['blockers'], 'owner');
        foreach (['profile #2', 'profile #4', 'npc #20', 'npc #13 save copy 200'] as $owner) {
            self::assertNotContains($owner, $blocked);
        }
        self::assertSame([50, 'global', 'global'], array_values($report['npcs'][20]['settings'][self::WORDS]));
        // npc #21 keeps its other inherited values with pins, an explicit false among them, and the guidance in the compatibility field.
        self::assertArrayNotHasKey(self::WORDS, $report['proposed']['character_pins'][21]);
        self::assertFalse($report['proposed']['character_pins'][21][self::BOOKS]);
        self::assertSame([self::GUIDANCE => ''], $report['proposed']['profile_compat'][22]);
        self::assertArrayNotHasKey(22, $report['proposed']['character_pins']);
        // Only blocked values change, and the report names them.
        $changed = array_map(static fn (array $m): string => "{$m['owner']}|{$m['key']}", $report['parity']['mismatches']);
        self::assertContains('npc #21|' . self::WORDS, $changed);
        self::assertContains('npc #22|' . self::BOOKS, $changed);
        foreach (['npc #21|' . self::BOOKS, 'npc #22|' . self::GUIDANCE, 'npc #12|' . ConfigManager::CONTEXT_MAX_EVENTS, 'npc #14|' . self::WORDS, 'npc #20|' . self::GUIDANCE] as $kept) {
            self::assertNotContains($kept, $changed);
        }
        // Profile #4 names connectors 1 and 4 explicitly, so npc #14 keeps them. The emptied default profile does not invent any.
        $this->db->update('core_profiles', ['llm_primary_id' => 1, 'tts_connector_id' => 4], ['id' => 4]);
        $this->entityManager->clear();
        $report = $this->preview();
        $this->assertRuntimeParity($report);
        $standard = $report['npcs'][14]['connectors']['dialogue']['standard'];
        self::assertSame([1, false, 'npc_profile', 'npc_profile'], [$standard['connector_id'], $standard['fallback'], $standard['source'], $standard['proposed_source']]);
        self::assertSame([4, false, 'npc_profile'], [$report['npcs'][14]['connectors']['tts']['connector_id'], $report['npcs'][14]['connectors']['tts']['fallback'], $report['npcs'][14]['connectors']['tts']['source']]);
        $empty = $report['npcs'][10]['connectors']['dialogue']['standard'];
        self::assertSame([null, false, 'unset', 'unset'], [$empty['connector_id'], $empty['fallback'], $empty['source'], $empty['proposed_source']]);
        self::assertSame([null, false], [$report['npcs'][10]['connectors']['tts']['connector_id'], $report['npcs'][10]['connectors']['tts']['fallback']]);
        self::assertArrayNotHasKey('legacy_fallbacks', $report['proposed']);
        self::assertSame([], array_intersect_key($report['proposed']['global_connectors'], array_flip(ConfigManager::RETIRED_SETTING_KEYS)));
        $connectorUses = ['dialogue.standard', 'dialogue.fast', 'dialogue.powerful', 'dialogue.experimental', 'tts', 'vision'];
        self::assertSame([], array_intersect(array_column($report['parity']['mismatches'], 'key'), $connectorUses));
        self::assertFalse($report['retained_profile_refs'][88]['exists']);
        self::assertFalse($report['activation']['allowed']);
    }

    public function testEditedGlobalChatModeSurvivesProjection(): void
    {
        $this->global(ConfigManager::DIALOGUE_CONNECTORS['standard'], 5);
        $this->global(ConfigManager::DIALOGUE_GLOBAL_SELECTION_PREFIX . 'standard', true);
        $this->entityManager->clear();
        $report = $this->preview();
        $this->assertRuntimeParity($report);
        foreach ([10, 12] as $id) {
            $route = $report['npcs'][$id]['connectors']['dialogue']['standard'];
            self::assertSame([5, 'global', 'global'], [$route['connector_id'], $route['source'], $route['proposed_source']]);
        }
        self::assertArrayNotHasKey(ConfigManager::DIALOGUE_CONNECTORS['standard'], $report['proposed']['global_connectors']);
    }

    /**
     * A fresh marker makes dialogue, voice and vision follow the stored Global connectors.
     *
     * Profile columns, including the default profile, stay stored and are not
     * copied over those rows. They are not overrides while the marker is true,
     * and they do not block the settings migration. Removing the marker restores
     * the default-profile route.
     */
    public function testGlobalOnlyUsesStoredGlobalsForDialogueVoiceAndVision(): void
    {
        $this->global(ConfigManager::DIALOGUE_GLOBAL_ONLY, true);
        $this->global(ConfigManager::DIALOGUE_CONNECTORS['standard'], 5);
        $this->global(ConfigManager::DIALOGUE_CONNECTORS['fast'], 1);
        $this->global(ConfigManager::NPC_TTS_CONNECTOR_ID, 4);
        $this->global(ConfigManager::VISION_CONNECTOR_ID, 9);
        $this->entityManager->clear();

        self::assertTrue(NpcDialogueModel::globalOnly());
        self::assertSame(
            ['connector_id' => 5, 'source' => 'global', 'profile_id' => null, 'effective_mode' => 'standard'],
            NpcDialogueModel::connectorFor(10)
        );
        self::assertSame(
            [5, 'global'],
            array_values(array_intersect_key(NpcDialogueModel::connectorFor(12), ['connector_id' => 1, 'source' => 1]))
        );
        // The default profile's voice 7 and profile 3's voice 4 are not the fresh route. The stored Global row is.
        self::assertSame(
            ['connector_id' => 4, 'source' => 'global', 'profile_id' => null],
            NpcVoice::connectorFor(10, 1)
        );
        self::assertSame(
            ['connector_id' => 4, 'source' => 'global', 'profile_id' => null],
            NpcVoice::connectorFor(13, 1)
        );
        self::assertSame(
            ['connector_id' => 9, 'source' => 'global', 'profile_id' => null],
            NpcVision::connectorFor(2, 1)
        );

        $report = $this->preview();
        $this->assertRuntimeParity($report);
        self::assertSame([], array_values(array_filter(
            $report['blockers'],
            static fn (array $blocker): bool => $blocker['code'] === 'global_connector_conflict'
                && (in_array($blocker['key'], ConfigManager::DIALOGUE_CONNECTORS, true)
                    || $blocker['key'] === ConfigManager::NPC_TTS_CONNECTOR_ID
                    || $blocker['key'] === ConfigManager::VISION_CONNECTOR_ID)
        )));
        self::assertArrayNotHasKey(ConfigManager::DIALOGUE_CONNECTORS['standard'], $report['proposed']['global_connectors']);
        self::assertArrayNotHasKey(ConfigManager::DIALOGUE_CONNECTORS['fast'], $report['proposed']['global_connectors']);
        self::assertArrayNotHasKey(ConfigManager::NPC_TTS_CONNECTOR_ID, $report['proposed']['global_connectors']);
        self::assertArrayNotHasKey(ConfigManager::VISION_CONNECTOR_ID, $report['proposed']['global_connectors']);
        self::assertNotContains(
            ConfigManager::DIALOGUE_GLOBAL_ONLY,
            array_column(array_filter($report['anomalies'], static fn (array $anomaly): bool => $anomaly['code'] === 'unknown_global_key'), 'key')
        );
        // The fresh marker also uses Global for an NPC assigned to the default profile.
        self::assertSame(
            [5, 'global'],
            array_values(array_intersect_key(NpcDialogueModel::connectorFor(11), ['connector_id' => 1, 'source' => 1]))
        );
        $this->db->delete('core_config_setting', ['config_key' => ConfigManager::DIALOGUE_GLOBAL_ONLY]);
        $this->entityManager->clear();
        self::assertFalse(NpcDialogueModel::globalOnly());
        self::assertSame([2, 'default_profile'], [
            NpcDialogueModel::connectorFor(10)['connector_id'],
            NpcDialogueModel::connectorFor(10)['source'],
        ]);
        // Outside the fresh route the default profile and an explicit profile column choose again.
        self::assertSame(7, NpcVoice::connectorFor(10, 1)['connector_id']);
        self::assertSame(
            ['connector_id' => 4, 'source' => 'npc_profile', 'profile_id' => 3],
            NpcVoice::connectorFor(13, 1)
        );
        self::assertSame(
            ['connector_id' => 9, 'source' => 'npc_profile', 'profile_id' => 2],
            NpcVision::connectorFor(2, 1)
        );
    }

    /** The PHP resolver trims and normalizes key spellings; the old middle-term SQL did neither, and the preview lists the NPCs whose eligibility the new SQL changes. */
    public function testLegacySqlMiddleTermDifferencesAndBoundedNamesAreReported(): void
    {
        $this->npc(15, 'Onmund', 4, 'maleyoungeager', [ConfigManager::MIDDLE_TERM_ENABLED => ' off ']);
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => ['Memory.Middle_Term.Enabled' => true]])], ['id' => 2]);
        $this->global('https://user:secret@example.invalid/' . str_repeat('x', 200), 1);

        $report = $this->preview();
        $this->assertRuntimeParity($report);
        self::assertFalse($report['npcs'][15]['settings'][ConfigManager::MIDDLE_TERM_ENABLED]['value']);
        // A spaced off is false for PHP. The old SQL skipped it and fell back to the default, which is now on.
        self::assertSame([
            ['owner' => 'npc #15', 'php' => false, 'sql' => true],
        ], $report['legacy_sql']['middle_term_differences']);
        self::assertSame(1, count(array_filter($report['anomalies'], static fn (array $a): bool => $a['code'] === 'worker_normalization')));
        $unknown = array_values(array_filter($report['anomalies'], static fn (array $a): bool => $a['code'] === 'unknown_global_key'));
        self::assertMatchesRegularExpression('/^sha256:[0-9a-f]{12}$/', $unknown[0]['key']);
        self::assertStringNotContainsString('secret', json_encode($report, JSON_THROW_ON_ERROR));
    }

    /** The SQL readers now share the PHP resolver's fallback and words, so one pin keeps both and nothing blocks. */
    public function testWorkerAndObservationKeysArePinnedWithThePhpValue(): void
    {
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => [
            ConfigManager::MIDDLE_TERM_ENABLED => ' off ', ConfigManager::CONTEXT_INCLUDE_NEARBY_ITEMS => false,
        ]])], ['id' => 1]);

        $report = $this->preview();
        $this->assertRuntimeParity($report);
        self::assertSame([ConfigManager::CONTEXT_INCLUDE_NEARBY_ITEMS => false, ConfigManager::MIDDLE_TERM_ENABLED => false], $report['proposed']['character_pins'][10]);
        self::assertSame([], $report['parity']['mismatches']);
        // The old SQL skipped ' off ' and fell back to the default on. PHP and the pin keep the explicit off.
        self::assertSame([
            ['owner' => 'npc #10', 'php' => false, 'sql' => true],
            ['owner' => 'npc #11', 'php' => false, 'sql' => true],
        ], $report['legacy_sql']['middle_term_differences']);
        self::assertSame([], $report['blockers']);
        self::assertTrue($report['activation']['allowed']);
    }

    /**
     * A restore writes a copy's profile and metadata back, or keeps the live column as it is at the load when the copy lacks the field.
     *
     * Only a copy with both fields that restores unassigned is translated. A
     * sparse copy whose outcome depends on the live column is never
     * rewritten: it blocks, whatever the live assignment is at the apply.
     */
    public function testRetainedCopiesAreTranslatedOrBlock(): void
    {
        $this->npc(30, 'Brynjolf', null, 'malenord', null);
        // No profile_id: a pin would outlive a profile assigned before the load, and no pin would lose the default profile.
        $this->copy(30, 300, ['metadata' => ['settings' => []]]);
        // No metadata: the live metadata at the load may hold pins over profile #2.
        $this->copy(30, 301, ['profile_id' => 2]);
        $this->copy(30, 302, []);
        $this->copy(12, 303, ['profile_id' => null, 'metadata' => ['settings' => [self::WORDS => 0]]]);

        $report = $this->preview();
        $this->assertRuntimeParity($report);
        $pinned = [self::LANGUAGE, self::WORDS, ConfigManager::CONTEXT_MAX_EVENTS, self::BOOKS];
        self::assertSame([self::LANGUAGE => 'de', self::WORDS => 120, ConfigManager::CONTEXT_MAX_EVENTS => 40, self::BOOKS => false], $report['proposed']['character_pins'][30]);
        // Unassigned with an explicit zero, which stays.
        self::assertSame([
            ['character_id' => 12, 'saved_gamets' => 303, 'pins' => [self::LANGUAGE => 'de', ConfigManager::CONTEXT_MAX_EVENTS => 40, self::BOOKS => false], 'compat' => [self::GUIDANCE => '']],
        ], $report['proposed']['snapshot_translations']);
        self::assertSame(['checked' => 5, 'orphans' => 1, 'translated' => 1], $report['snapshots']);
        $inherited = array_keys($report['proposed']['default_profile_differences']);
        self::assertSame([
            ['code' => 'snapshot_sparse_ambiguous', 'owner' => 'npc #30 save copy 300', 'missing' => 'profile_id', 'keys' => $inherited],
            ['code' => 'snapshot_sparse_ambiguous', 'owner' => 'npc #30 save copy 301', 'missing' => 'metadata', 'keys' => $pinned],
        ], $report['blockers']);
        self::assertFalse($report['activation']['allowed']);

        // The live assignment at the apply changes nothing: assigned, the same sparse copies still block.
        $this->db->update('core_npc', ['profile_id' => 2], ['character_id' => 30]);
        $assigned = $this->preview();
        self::assertSame(['npc #30 save copy 300'], array_column($assigned['blockers'], 'owner'));
        self::assertArrayNotHasKey(30, $assigned['proposed']['character_pins']);

        // A full copy restored unassigned is translated, so an assigned copy without metadata may restore its pins over profile #2.
        $this->copy(30, 304, ['profile_id' => null, 'metadata' => null]);
        $this->copy(30, 305, ['profile_id' => null]);
        $owners = array_column($this->preview()['blockers'], 'owner');
        self::assertSame(['npc #30 save copy 300', 'npc #30 save copy 301', 'npc #30 save copy 305'], $owners);

        // Without the sparse copies the plan is complete.
        foreach ([300, 301, 305] as $gamets) {
            $this->db->delete('core_npc_history', ['character_id' => 30, 'saved_gamets' => $gamets]);
        }
        self::assertTrue($this->preview()['activation']['allowed']);
    }

    /**
     * With no Global connector, nothing is chosen for an NPC whose profile chooses none, before and after the migration.
     *
     * No connector ID is made up: dialogue and voice resolve to null (unset)
     * and vision is disabled. A profile's own choices, including connector 4,
     * still apply. Stored retired keys and a misspelling do not select one.
     */
    public function testAppliedWithoutGlobalConnectorsChoosesNothing(): void
    {
        $unset = ['connector_id' => null, 'source' => 'unset', 'profile_id' => null];
        // Before the migration, profile #4's empty slots use the default profile's explicit columns. Connector 4 on profile #3 stays.
        self::assertSame(['connector_id' => 2, 'source' => 'default_profile', 'profile_id' => 1, 'effective_mode' => 'standard'], NpcDialogueModel::connectorFor(14));
        self::assertSame(7, NpcVoice::connectorId(14));
        self::assertSame(4, NpcDialogueModel::connectorFor(12)['connector_id']);
        self::assertSame(4, NpcVoice::connectorId(13));

        $this->global(ConfigManager::SETTINGS_MIGRATION_KEY, ['version' => SettingsMigration::VERSION]);
        $this->entityManager->clear();

        foreach (array_keys(NpcDialogueModel::SLOTS) as $mode) {
            self::assertSame($unset + ['effective_mode' => 'standard'], NpcDialogueModel::connectorFor(10, $mode), $mode);
            self::assertSame($unset + ['effective_mode' => 'standard'], NpcDialogueModel::connectorFor(null, $mode), $mode);
        }
        self::assertSame($unset, NpcVoice::connectorFor(10));
        self::assertNull(NpcVoice::connectorId(14));
        self::assertSame(['connector_id' => null, 'source' => 'disabled', 'profile_id' => null], NpcVision::connectorFor(null));
        // Profile #3 chooses only Powerful and a voice.
        self::assertSame([5, 'npc_profile', 'powerful'], array_values(array_intersect_key(NpcDialogueModel::connectorFor(13, 'powerful'),
            ['connector_id' => 1, 'source' => 1, 'effective_mode' => 1])));
        self::assertNull(NpcDialogueModel::connectorFor(13, 'fast')['connector_id']);
        self::assertSame(4, NpcVoice::connectorId(13));
        self::assertSame(['connector_id' => 9, 'source' => 'npc_profile', 'profile_id' => 2], NpcVision::connectorFor(2));

        foreach (ConfigManager::RETIRED_SETTING_KEYS as $key) {
            $this->global($key, true);
        }
        $this->global('dialogue.connector.compatability', true);
        $this->entityManager->clear();
        self::assertSame($unset + ['effective_mode' => 'standard'], NpcDialogueModel::connectorFor(10, 'fast'));
        self::assertSame($unset, NpcVoice::connectorFor(14));
        $unknown = array_column(array_filter($this->preview()['anomalies'], static fn (array $anomaly): bool => $anomaly['code'] === 'unknown_global_key'), 'key');
        self::assertContains('dialogue.connector.compatability', $unknown);
        self::assertSame([], array_intersect(ConfigManager::RETIRED_SETTING_KEYS, $unknown));
        self::assertSame(4, (new ConfigManager())->get(ConfigManager::PLAYER_TTS_CONNECTOR_ID));
    }

    /**
     * Rechat action permission follows the saved profile chain and ignores a request cache.
     *
     * NPC metadata and a global row cannot grant it. Before the migration an
     * unassigned NPC uses the fallback profile; after it, the compatibility
     * values, then NPC defaults. Observation reads keep their own scopes.
     */
    public function testRechatActionPermissionFollowsTheLiveProfileChain(): void
    {
        $key = ConfigManager::RECHAT_ALLOW_ACTIONS;
        $this->db->insert('core_profiles', [
            'id' => 9, 'label' => 'NPC defaults', 'settings_role' => ConfigManager::NPC_DEFAULTS_ROLE,
            'metadata' => json_encode(['settings' => [$key => false]]),
        ]);
        $this->global($key, true);
        $this->replaceProfileSettings(2, [$key => true]);
        $this->replaceNpcSettings(12, [self::BOOKS => 'off', $key => true]);
        $this->entityManager->clear();

        $manager = new ConfigManager();
        self::assertTrue($manager->isOn($key, 12));
        self::assertTrue($manager->rechatActionsEnabled(12));
        self::assertTrue(CompanionOrders::rechatActionsPermitted(12));
        self::assertFalse($manager->rechatActionsEnabled(0));
        self::assertFalse($manager->rechatActionsEnabled(999));
        self::assertFalse(CompanionOrders::rechatActionsPermitted(0));

        // The profile row changes while this request still holds the NPC and profile entities.
        $this->replaceProfileSettings(2, [$key => false]);
        self::assertTrue((new ConfigManager())->isOn($key, 12));
        self::assertFalse((new ConfigManager())->rechatActionsEnabled(12));
        self::assertFalse(CompanionOrders::rechatActionsPermitted(12));
        $this->entityManager->clear();
        self::assertFalse((new ConfigManager())->isOn($key, 12));

        // A word and an integer use the same boolean rules as explain(). An invalid value does not block NPC defaults.
        $this->replaceProfileSettings(2, [$key => 'off']);
        $this->entityManager->clear();
        self::assertFalse((new ConfigManager())->isOn($key, 12));
        self::assertFalse((new ConfigManager())->rechatActionsEnabled(12));
        $this->replaceProfileSettings(2, [$key => 1]);
        $this->entityManager->clear();
        self::assertTrue((new ConfigManager())->rechatActionsEnabled(12));
        $this->replaceProfileSettings(2, [$key => 'maybe']);
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => [$key => true]])], ['id' => 9]);
        $this->entityManager->clear();
        self::assertTrue((new ConfigManager())->isOn($key, 12));
        self::assertTrue((new ConfigManager())->rechatActionsEnabled(12));

        // Before the migration the fallback profile wins, including over a compatibility value and NPC defaults.
        $this->replaceProfileSettings(1, [$key => false, self::WORDS => 120, self::BOOKS => false, self::GUIDANCE => '', self::LANGUAGE => 'de', 'CONTEXT_MAX_EVENTS' => 40]);
        $metadata = $this->npcMetadata(10);
        $metadata['settings'][$key] = true;
        $metadata[ConfigManager::COMPAT_PROFILE_FIELD] = ['profile_id' => 1, 'settings' => [$key => true]];
        $this->db->update('core_npc', ['metadata' => json_encode($metadata)], ['character_id' => 10]);
        $this->entityManager->clear();
        self::assertFalse((new ConfigManager())->isOn($key, 10));
        self::assertFalse((new ConfigManager())->rechatActionsEnabled(10));
        $this->replaceProfileSettings(1, [self::WORDS => 120, self::BOOKS => false, self::GUIDANCE => '', self::LANGUAGE => 'de', 'CONTEXT_MAX_EVENTS' => 40]);
        $this->entityManager->clear();
        self::assertTrue((new ConfigManager())->isOn($key, 10));
        self::assertTrue((new ConfigManager())->rechatActionsEnabled(10));

        // After the migration the fallback profile no longer grants it. Compatibility does, then NPC defaults.
        $this->global(ConfigManager::SETTINGS_MIGRATION_KEY, ['version' => 1]);
        $this->replaceProfileSettings(1, [$key => true, self::WORDS => 120, self::BOOKS => false, self::GUIDANCE => '', self::LANGUAGE => 'de', 'CONTEXT_MAX_EVENTS' => 40]);
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => [$key => false]])], ['id' => 9]);
        unset($metadata['settings'][$key], $metadata[ConfigManager::COMPAT_PROFILE_FIELD]);
        $this->db->update('core_npc', ['metadata' => json_encode($metadata)], ['character_id' => 10]);
        $this->entityManager->clear();
        self::assertFalse((new ConfigManager())->isOn($key, 10));
        self::assertFalse((new ConfigManager())->rechatActionsEnabled(10));

        $metadata[ConfigManager::COMPAT_PROFILE_FIELD] = ['profile_id' => 1, 'settings' => [$key => true]];
        $this->db->update('core_npc', ['metadata' => json_encode($metadata)], ['character_id' => 10]);
        $this->entityManager->clear();
        self::assertTrue((new ConfigManager())->isOn($key, 10));
        self::assertTrue((new ConfigManager())->rechatActionsEnabled(10));

        $metadata[ConfigManager::COMPAT_PROFILE_FIELD] = ['profile_id' => 1, 'settings' => [$key => false]];
        $this->db->update('core_npc', ['metadata' => json_encode($metadata)], ['character_id' => 10]);
        $this->entityManager->clear();
        self::assertFalse((new ConfigManager())->rechatActionsEnabled(10));

        $metadata[ConfigManager::COMPAT_PROFILE_FIELD] = ['profile_id' => 1, 'settings' => [$key => 'maybe']];
        $this->db->update('core_npc', ['metadata' => json_encode($metadata)], ['character_id' => 10]);
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => [$key => true]])], ['id' => 9]);
        $this->entityManager->clear();
        self::assertTrue((new ConfigManager())->isOn($key, 10));
        self::assertTrue((new ConfigManager())->rechatActionsEnabled(10));

        // Assigning the NPC defaults profile still uses that profile, and an NPC value still cannot grant it.
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => [$key => false]])], ['id' => 9]);
        $this->db->update('core_npc', ['profile_id' => 9], ['character_id' => 14]);
        $this->entityManager->clear();
        self::assertFalse((new ConfigManager())->isOn($key, 14));
        self::assertFalse((new ConfigManager())->rechatActionsEnabled(14));

        // Observation keeps NPC, profile and global scope on the same live join.
        $this->global(ConfigManager::CONTEXT_INCLUDE_NEARBY_ITEMS, true);
        $this->replaceNpcSettings(13, [self::WORDS => 50, ConfigManager::CONTEXT_INCLUDE_NEARBY_ITEMS => false]);
        $this->entityManager->clear();
        self::assertFalse((new ConfigManager())->nearbyItemsEnabled(13));
        self::assertTrue((new ConfigManager())->nearbyItemsEnabled(14));
        self::assertTrue((new ConfigManager())->listenerFactionsEnabled(12));
    }

    /** @param array<string, mixed> $settings */
    private function replaceProfileSettings(int $id, array $settings): void
    {
        $this->db->update('core_profiles', ['metadata' => json_encode(['settings' => $settings])], ['id' => $id]);
    }

    /** @param array<string, mixed> $settings */
    private function replaceNpcSettings(int $characterId, array $settings): void
    {
        $metadata = $this->npcMetadata($characterId);
        $metadata['settings'] = $settings;
        $this->db->update('core_npc', ['metadata' => json_encode($metadata)], ['character_id' => $characterId]);
    }

    /** @return array<string, mixed> */
    private function npcMetadata(int $characterId): array
    {
        $raw = $this->db->fetchOne('SELECT metadata FROM core_npc WHERE character_id = ?', [$characterId]);
        $decoded = is_string($raw) ? json_decode($raw, true) : null;

        return is_array($decoded) ? $decoded : [];
    }

    /** @return list<array<string, mixed>> The Global rows, without the migration row. */
    private function globalRows(): array
    {
        return $this->db->fetchAllAssociative('SELECT config_key, config_value FROM core_config_setting WHERE config_key <> ? ORDER BY config_key', [ConfigManager::SETTINGS_MIGRATION_KEY]);
    }

    /** @return array<string, mixed> Every setting as read without a character, by key. */
    private function unscopedValues(): array
    {
        $manager = new ConfigManager();
        $values = [];
        foreach ($manager->definitions() as $definition) {
            $values[$definition['key']] = $manager->explain($definition['key'])['value'];
        }

        return $values;
    }

    /**
     * Compares the projection's legacy result with the runtime resolvers for every NPC and for a read without one.
     *
     * Connector IDs, effective modes and fallbacks must match; sources must be
     * the legacy ones, or the proposed ones once $applied.
     */
    private function assertRuntimeParity(array $report, bool $applied = false): void
    {
        $manager = new ConfigManager();
        $source = static fn (array $choice): string => $applied ? $choice['proposed_source'] : $choice['source'];
        $connectors = $report['npcs'] + [-1 => ['connectors' => $report['global']]];
        foreach ($connectors as $characterId => $npc) {
            $character = $characterId === -1 ? null : $characterId;
            foreach ($npc['settings'] ?? [] as $key => $setting) {
                self::assertSame($manager->explain($key, $characterId)['value'], $setting['value'], "npc {$characterId} {$key}");
            }
            foreach ($npc['connectors']['dialogue'] as $mode => $choice) {
                $runtime = NpcDialogueModel::connectorFor($character, $mode);
                self::assertSame([$runtime['connector_id'], $runtime['effective_mode'], $runtime['source'] === NpcVoice::SOURCE_FALLBACK, $runtime['source']],
                    [$choice['connector_id'], $choice['effective_mode'], $choice['fallback'], $source($choice)], "npc {$characterId} {$mode}");
            }
            $voice = NpcVoice::connectorFor($character, 1);
            self::assertSame([$voice['connector_id'], $voice['source']], [$npc['connectors']['tts']['connector_id'], $source($npc['connectors']['tts'])], "npc {$characterId} voice");
            $vision = NpcVision::connectorFor($character === null ? null : Npc::findByCharacterId($character)?->getProfileId(), 1);
            self::assertSame([$vision['connector_id'], $vision['source']], [$npc['connectors']['vision']['connector_id'], $source($npc['connectors']['vision'])], "npc {$characterId} vision");
            if ($character !== null) {
                self::assertSame(Npc::findVoiceId($character), $npc['stored_voice_id']);
            }
        }
    }

    private function preview(): array
    {
        return SettingsProjection::preview($this->db, new ConfigManager(), 1);
    }

    private function global(string $key, mixed $value): void
    {
        $this->db->insert('core_config_setting', ['config_key' => $key, 'config_value' => json_encode($value), 'updated_at' => '2026-11-14 00:00:00.000000']);
    }

    private function profile(int $id, string $label, array $columns, ?array $settings): void
    {
        $this->db->insert('core_profiles', ['id' => $id, 'label' => $label, 'metadata' => $settings === null ? null : json_encode(['settings' => $settings])] + $columns);
    }

    private function npc(int $id, string $name, ?int $profileId, ?string $voice, ?array $settings): void
    {
        $this->db->insert('core_npc', ['character_id' => $id, 'canonical_name' => $name, 'profile_id' => $profileId, 'voiceid' => $voice,
            'npc_favorite' => 0, 'lock_profile' => 0, 'metadata' => $settings === null ? null : json_encode(['settings' => $settings])]);
    }

    private function copy(int $characterId, int $gamets, array $state): void
    {
        $this->db->insert('core_npc_history', ['character_id' => $characterId, 'saved_gamets' => $gamets, 'state_hash' => md5(json_encode($state)), 'state' => json_encode($state)]);
    }

    private function narrator(string $id, ?int $profileId): void
    {
        $this->db->insert('core_narrator_definition', ['playthrough_id' => 'p1', 'narrator_id' => $id, 'definition_id' => 'd1',
            'settings' => json_encode(['name' => 'Narrator', 'profile_id' => $profileId])]);
    }
}
