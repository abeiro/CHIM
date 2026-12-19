<?php

/**
 * Applies and rolls back the settings migration on a disposable PostgreSQL schema, and checks every runtime reader keeps its outcome.
 */
declare(strict_types=1);

namespace Chim\Tests\ConfigManager;

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\Memory;
use Chim\Core\Entities\System\Npc;
use Chim\Managers\CharacterManager\NpcDialogueModel;
use Chim\Managers\CharacterManager\NpcVision;
use Chim\Managers\CharacterManager\NpcVoice;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\ConfigManager\SettingsMigration;
use Chim\Managers\ConfigManager\SettingsProjection;
use Chim\Tests\Workers\Support\FakeTextCompletion;
use Chim\Tests\Workers\Support\WorkerDatabase;
use Chim\Workers\MiddleTerm\MiddleTermMemoryWorker;
use Chim\Workers\WorkerLimits;
use PHPUnit\Framework\TestCase;

final class SettingsMigrationTest extends TestCase
{
    private const MIDDLE_TERM = ConfigManager::MIDDLE_TERM_ENABLED;
    private const WORDS = ConfigManager::DIALOGUE_REPLY_WORD_TARGET;
    private const GUIDANCE = ConfigManager::DIALOGUE_ROLEPLAY_GUIDANCE;
    // What the apply adds to Global from the default profile row of the fixture.
    private const SEEDS = ['tts.npc_connector_id' => 7, 'vision.connector_id' => 9];

    private ?WorkerDatabase $db = null;
    /** @var array<string, int> */
    private array $npcs = [];

    /**
     * Global, a default profile that differs from it (false, blank and an untrimmed word included), an empty profile and four NPCs.
     */
    protected function setUp(): void
    {
        $this->db = WorkerDatabase::create();
        if ($this->db === null) {
            $this->markTestSkipped('PostgreSQL test database (CHIM_TEST_DATABASE_URL) is not available.');
        }
        $connection = $this->db->connection;
        foreach ([1, 2, 3, 5] as $id) {
            $connection->insert('core_llm_connector', ['id' => $id, 'enforce_json' => 1, 'prefill_json' => 0]);
        }
        foreach ([4, 7] as $id) {
            $connection->insert('core_tts_connector', ['id' => $id]);
        }
        $connection->insert('core_itt_connector', ['id' => 9]);
        $config = new ConfigManager();
        $config->set(self::WORDS, 50);
        $config->set(self::GUIDANCE, 'Speak plainly.');
        // The legacy fallback profile, as its migration records it.
        $connection->insert('core_config_setting', ['config_key' => ConfigManager::LEGACY_FALLBACK_KEY,
            'config_value' => json_encode(['profile_id' => 1]), 'updated_at' => '2026-11-14 00:00:00.000000']);
        $connection->insert('core_profiles', ['id' => 1, 'label' => 'Default', 'llm_primary_id' => 2, 'llm_secondary_id' => 3, 'tts_connector_id' => 7,
            'itt_connector_id' => 9, 'metadata' => json_encode(['settings' => [self::WORDS => 120, self::GUIDANCE => '', self::MIDDLE_TERM => ' on ',
                ConfigManager::CONTEXT_INCLUDE_TIME_SKIP => false, ConfigManager::CONTEXT_INCLUDE_BOOK_READ => false,
                ConfigManager::DIALOGUE_REPLY_LANGUAGE => 'de']])]);
        $connection->insert('core_profiles', ['id' => 2, 'label' => 'Scholars', 'llm_tertiary_id' => 5, 'metadata' => '{}']);
        $connection->insert('core_profiles', ['id' => 3, 'label' => 'Unused', 'tts_connector_id' => 4, 'metadata' => json_encode(['settings' => [self::WORDS => 50]])]);

        // An explicit zero and an explicit false equal to the inherited value stay as they are.
        $this->npcs['lydia'] = $this->npc('Lydia', null, [self::WORDS => 0, ConfigManager::CONTEXT_INCLUDE_BOOK_READ => false]);
        $this->npcs['hulda'] = $this->npc('Hulda', null, null);
        $this->npcs['faendal'] = $this->npc('Faendal', 2, null);
        $this->npcs['ralof'] = $this->npc('Ralof', 1, null);
        foreach ($this->npcs as $characterId) {
            $this->addMemories($characterId, 1000);
        }
    }

    protected function tearDown(): void
    {
        $this->db?->drop();
    }

    /** Apply keeps every reader's outcome; rollback restores the exact rows; both are safe to repeat. */
    public function testApplyKeepsOutcomesAndRollbackRestoresExactRows(): void
    {
        $this->db->save(100);
        // Exercise the offline compatibility translation against legacy full-row snapshots.
        $this->db->connection->executeStatement(
            'INSERT INTO core_npc_history (character_id, saved_gamets, state_hash, state) '
            . 'SELECT n.character_id, 100, md5(to_jsonb(n)::text), to_jsonb(n) FROM core_npc n'
        );
        $rows = $this->rows();
        $runtime = $this->runtime();
        $migration = $this->migration();
        $preview = SettingsProjection::preview($this->db->connection, new ConfigManager(), 1);
        self::assertTrue($preview['activation']['allowed'], json_encode($preview['blockers']));
        self::assertSame([self::GUIDANCE => ''], $preview['proposed']['profile_compat'][$this->npcs['hulda']]);

        self::assertSame(self::SEEDS, $preview['proposed']['global_connectors']);

        $applied = $migration->apply($preview['preview_digest']);
        self::assertSame(SettingsMigration::APPLIED, $applied['outcome']);
        self::assertSame(['npcs' => 2, 'snapshots' => 2, 'globals' => 2], array_intersect_key($applied, ['npcs' => 1, 'snapshots' => 1, 'globals' => 1]));
        self::assertSame($this->migrated($runtime), $this->runtime());
        self::assertSame([true, 2], [$migration->status()['applied'], $migration->status()['globals']]);
        // Profiles, the default profile row and stored Global values are untouched; the connector settings are added.
        $after = $this->rows();
        self::assertSame($rows['profiles'], $after['profiles']);
        self::assertSame($rows['config'], array_values(array_filter($after['config'], static fn (array $row): bool
            => $row['config_key'] !== ConfigManager::SETTINGS_MIGRATION_KEY && !isset(self::SEEDS[$row['config_key']]))));
        self::assertSame(self::SEEDS, $this->globals(array_keys(self::SEEDS)));
        // An authored settings migration should not create new runtime snapshots for unchanged NPCs.
        $copies = $this->db->count('core_npc_runtime_history');
        $this->db->save(200);
        self::assertSame($copies, $this->db->count('core_npc_runtime_history'));
        self::assertSame(0, $this->db->count('core_npc_history', 'state_hash <> md5(state::text)'));
        // A character without a profile created now inherits Global.
        $aela = $this->npc('Aela', null, null);
        self::assertSame([50, 'Speak plainly.', true], [(new ConfigManager())->explain(self::WORDS, $aela)['value'],
            (new ConfigManager())->explain(self::GUIDANCE, $aela)['value'], (new ConfigManager())->isOn(self::MIDDLE_TERM, $aela)]);
        $this->db->connection->executeStatement('DELETE FROM core_npc_actor WHERE character_id = ?', [$aela]);
        $this->db->connection->executeStatement('DELETE FROM core_npc WHERE character_id = ?', [$aela]);

        self::assertSame(['outcome' => SettingsMigration::UNCHANGED, 'reason' => 'already_applied'], $migration->apply($preview['preview_digest']));
        self::assertSame(['outcome' => SettingsMigration::ROLLED_BACK, 'globals' => 2], array_intersect_key($migration->rollback(), ['outcome' => 1, 'globals' => 1]));
        self::assertSame($rows, $this->rows());
        self::assertSame($runtime, $this->runtime());
        self::assertSame(['outcome' => SettingsMigration::UNCHANGED, 'reason' => 'not_applied'], $migration->rollback());
        // The same reviewed preview applies again after a rollback, and rolls back again.
        self::assertSame(SettingsMigration::APPLIED, $migration->apply($preview['preview_digest'])['outcome']);
        self::assertSame($this->migrated($runtime), $this->runtime());
        self::assertSame(SettingsMigration::ROLLED_BACK, $migration->rollback()['outcome']);
        self::assertSame($rows, $this->rows());
    }

    /**
     * Without a default Standard connector or voice, both the current readers and the apply leave that route empty.
     *
     * The explicit vision column is still copied. Rollback restores the rows. Connector 4 on another profile stays.
     */
    public function testEmptyNpcRoutesStayUnsetThroughMigration(): void
    {
        $this->db->connection->executeStatement('UPDATE core_profiles SET llm_primary_id = NULL, tts_connector_id = NULL WHERE id = 1');
        $rows = $this->rows();
        $runtime = $this->runtime();
        self::assertSame([[null, 'standard', false, 'unset'], [null, 'unset']], [$runtime[$this->npcs['hulda']]['dialogue']['standard'], $runtime[$this->npcs['hulda']]['voice']]);
        $preview = SettingsProjection::preview($this->db->connection, new ConfigManager(), 1);
        self::assertSame(['vision.connector_id' => 9], $preview['proposed']['global_connectors']);
        self::assertSame([], $preview['parity']['mismatches']);

        self::assertSame(SettingsMigration::APPLIED, $this->migration()->apply($preview['preview_digest'])['outcome']);
        self::assertSame($this->migrated($runtime), $this->runtime());
        self::assertSame(['connector_id' => null, 'source' => 'unset', 'profile_id' => null, 'effective_mode' => 'standard'], NpcDialogueModel::connectorFor(null, 'powerful'));
        self::assertSame([], $this->globals(ConfigManager::RETIRED_SETTING_KEYS));

        self::assertSame(SettingsMigration::ROLLED_BACK, $this->migration()->rollback()['outcome']);
        self::assertSame($rows, $this->rows());
        self::assertSame($runtime, $this->runtime());
    }

    /** Fresh data gets no invented connector setting, so an empty route is not turned into connector 1 or 4. */
    public function testFreshDataGetsNoCompatibilitySettings(): void
    {
        $connection = $this->db->connection;
        $connection->executeStatement('DELETE FROM core_npc');
        $connection->executeStatement('DELETE FROM core_profiles');
        $preview = SettingsProjection::preview($connection, new ConfigManager(), 1);
        self::assertSame([], array_intersect_key($preview['proposed']['global_connectors'], array_flip(ConfigManager::RETIRED_SETTING_KEYS)));
        self::assertSame([], $preview['npcs']);
        self::assertSame([], $preview['parity']['mismatches']);

        self::assertSame(SettingsMigration::APPLIED, $this->migration()->apply($preview['preview_digest'])['outcome']);
        self::assertSame([], $this->globals(ConfigManager::RETIRED_SETTING_KEYS));
    }

    /** A connector setting stored before the apply is kept, not owned, and left by the rollback; one that would change an outcome blocks the apply. */
    public function testStoredGlobalConnectorIsKeptOrBlocks(): void
    {
        $config = new ConfigManager();
        $config->set(ConfigManager::NPC_TTS_CONNECTOR_ID, 7);
        $rows = $this->rows();
        $preview = SettingsProjection::preview($this->db->connection, new ConfigManager(), 1);
        self::assertArrayNotHasKey(ConfigManager::NPC_TTS_CONNECTOR_ID, $preview['proposed']['global_connectors']);
        self::assertSame(['outcome' => SettingsMigration::APPLIED, 'globals' => 1],
            array_intersect_key($this->migration()->apply($preview['preview_digest']), ['outcome' => 1, 'globals' => 1]));
        self::assertSame(SettingsMigration::ROLLED_BACK, $this->migration()->rollback()['outcome']);
        self::assertSame($rows, $this->rows());

        $config->set(ConfigManager::NPC_TTS_CONNECTOR_ID, 4);
        $rows = $this->rows();
        $preview = SettingsProjection::preview($this->db->connection, new ConfigManager(), 1);
        self::assertContains(['code' => 'global_connector_conflict', 'key' => ConfigManager::NPC_TTS_CONNECTOR_ID, 'stored' => 4, 'default_profile' => 7], $preview['blockers']);
        self::assertContains(['owner' => 'global', 'key' => 'tts', 'legacy_source' => 'default_profile', 'proposed_source' => 'global'], $preview['parity']['mismatches']);
        $refused = $this->migration()->apply($preview['preview_digest']);
        self::assertSame([SettingsMigration::REFUSED, 'blocked'], [$refused['outcome'], $refused['reason']]);
        self::assertSame($rows, $this->rows());
    }

    /** After the apply runtime follows Global edits; a rollback that would undo one, or restore a deleted setting, is refused. */
    public function testRollbackIsRefusedAfterAGlobalConnectorEdit(): void
    {
        $migration = $this->migration();
        $migration->apply(SettingsProjection::preview($this->db->connection, new ConfigManager(), 1)['preview_digest']);
        $config = new ConfigManager();
        $config->set(ConfigManager::NPC_TTS_CONNECTOR_ID, 4);
        Database::getEntityManager()->clear();
        self::assertSame(['connector_id' => 4, 'source' => 'global', 'profile_id' => null], NpcVoice::connectorFor($this->npcs['hulda']));
        // Ralof is assigned to the default profile and keeps its row's voice.
        self::assertSame(['connector_id' => 7, 'source' => 'npc_profile', 'profile_id' => 1], NpcVoice::connectorFor($this->npcs['ralof']));
        $rows = $this->rows();
        self::assertSame(['outcome' => SettingsMigration::REFUSED, 'reason' => 'changed_since_apply'], $migration->rollback());
        self::assertSame($rows, $this->rows());

        $config->set(ConfigManager::NPC_TTS_CONNECTOR_ID, null, present: false);
        self::assertSame(['outcome' => SettingsMigration::REFUSED, 'reason' => 'changed_since_apply'], $migration->rollback());
        $config->set(ConfigManager::NPC_TTS_CONNECTOR_ID, 7);
        self::assertSame(SettingsMigration::ROLLED_BACK, $migration->rollback()['outcome']);
        self::assertSame([], $this->globals(array_keys(self::SEEDS)));
    }

    /** A stale preview and a blocked plan are refused in the locked transaction, and nothing is written. */
    public function testStalePreviewAndBlockedPlanWriteNothing(): void
    {
        $migration = $this->migration();
        $digest = SettingsProjection::preview($this->db->connection, new ConfigManager(), 1)['preview_digest'];
        $this->db->connection->executeStatement("UPDATE core_profiles SET metadata = jsonb_set(metadata, '{settings,dialogue.reply_word_target}', '110') WHERE id = 1");
        $rows = $this->rows();
        self::assertSame(['outcome' => SettingsMigration::REFUSED, 'reason' => 'stale_preview'], array_intersect_key($migration->apply($digest), ['outcome' => 1, 'reason' => 1]));
        self::assertSame($rows, $this->rows());

        // An unassigned NPC whose invalid stored value would have to be replaced by a pin.
        $this->npc('Erandur', null, [self::WORDS => 'lots']);
        $rows = $this->rows();
        $preview = SettingsProjection::preview($this->db->connection, new ConfigManager(), 1);
        self::assertFalse($preview['activation']['allowed']);
        $refused = $migration->apply($preview['preview_digest']);
        self::assertSame([SettingsMigration::REFUSED, 'blocked'], [$refused['outcome'], $refused['reason']]);
        self::assertSame('invalid_override_blocks_pin', $refused['blockers'][0]['code']);
        self::assertSame($rows, $this->rows());
        self::assertFalse($migration->status()['applied']);
        self::assertSame(1, ConfigManager::settingsFallbackProfileId());
    }

    /** A rollback that would undo a later edit, save or load is refused. */
    public function testRollbackIsRefusedAfterLaterChanges(): void
    {
        $migration = $this->migration();
        $migration->apply(SettingsProjection::preview($this->db->connection, new ConfigManager(), 1)['preview_digest']);
        $this->db->setNpcMiddleTerm($this->npcs['faendal'], true);
        $rows = $this->rows();

        self::assertSame(['outcome' => SettingsMigration::REFUSED, 'reason' => 'changed_since_apply'], $migration->rollback());
        self::assertSame($rows, $this->rows());
        self::assertNull(ConfigManager::settingsFallbackProfileId());
    }

    /** A rollback after default_profile_id changed would resolve the restored rows through another profile: it is refused. */
    public function testRollbackIsRefusedAfterTheDefaultProfileChanged(): void
    {
        $migration = $this->migration();
        $migration->apply(SettingsProjection::preview($this->db->connection, new ConfigManager(), 1)['preview_digest']);
        $rows = $this->rows();

        $moved = new SettingsMigration($this->db->connection, new ConfigManager(), 3);
        self::assertSame(['outcome' => SettingsMigration::REFUSED, 'reason' => 'default_profile_changed',
            'applied_default_profile_id' => 1, 'configured_default_profile_id' => 3], $moved->rollback());
        self::assertSame($rows, $this->rows());
        self::assertTrue($migration->status()['applied']);
        self::assertSame(SettingsMigration::ROLLED_BACK, $migration->rollback()['outcome']);
    }

    /**
     * A save copy without profile_id restores with whatever profile the NPC has at the load: it is never translated, and it blocks.
     *
     * Hulda is unassigned and inherits the default profile's word target
     * (120, Global 50). A pin of 120 in the copy would override a profile
     * assigned later, which the unmigrated copy would inherit; without the
     * pin an unassigned load would get Global. Neither keeps the copy's
     * meaning, so the apply is refused and nothing is written.
     */
    public function testSparseCopyWithoutProfileIdBlocksTheApply(): void
    {
        $hulda = $this->npcs['hulda'];
        $this->db->connection->insert('core_npc_history', ['character_id' => $hulda, 'saved_gamets' => 50,
            'state_hash' => md5('{"metadata": {}}'), 'state' => '{"metadata": {}}']);
        $rows = $this->rows();

        $preview = SettingsProjection::preview($this->db->connection, new ConfigManager(), 1);
        self::assertFalse($preview['activation']['allowed']);
        self::assertSame([], $preview['proposed']['snapshot_translations']);
        $blocker = $preview['blockers'][0];
        self::assertSame(['snapshot_sparse_ambiguous', "npc #{$hulda} save copy 50", 'profile_id'], [$blocker['code'], $blocker['owner'], $blocker['missing']]);
        self::assertContains(self::WORDS, $blocker['keys']);
        $refused = $this->migration()->apply($preview['preview_digest']);
        self::assertSame([SettingsMigration::REFUSED, 'blocked'], [$refused['outcome'], $refused['reason']]);
        self::assertSame($rows, $this->rows());
        self::assertSame(1, ConfigManager::settingsFallbackProfileId());
    }

    /** Loading NPC runtime preserves the current authored settings and profile assignment. */
    public function testLoadKeepsTheCurrentSettingsOutcome(): void
    {
        $hulda = $this->npcs['hulda'];
        $this->db->save(100);
        $saved = $this->runtime()[$hulda];
        $this->db->connection->executeStatement('UPDATE core_npc SET profile_id = 2 WHERE character_id = ?', [$hulda]);
        $preview = SettingsProjection::preview($this->db->connection, new ConfigManager(), 1);
        self::assertArrayNotHasKey($hulda, $preview['proposed']['character_pins']);
        self::assertSame([], $preview['proposed']['snapshot_translations']);

        self::assertSame(SettingsMigration::APPLIED, $this->migration()->apply($preview['preview_digest'])['outcome']);
        $current = $this->runtime()[$hulda];
        self::assertNotSame($saved['settings'], $current['settings']);
        $this->db->load(100);

        self::assertSame($current, $this->runtime()[$hulda]);
        self::assertSame(2, (int) $this->db->connection->fetchOne('SELECT profile_id FROM core_npc WHERE character_id = ?', [$hulda]));
    }

    /**
     * The middle-term SQL gives the PHP value for every spelling, and reads the migration's fallback.
     *
     * ' on ' and alias spellings now count as PHP reads them (the intended
     * normalization); an invalid exact key wins over a valid alias and is
     * skipped, so profile #2's "0" decides.
     */
    public function testWorkerSqlMatchesPhpBeforeAndAfterApply(): void
    {
        $connection = $this->db->connection;
        $connection->executeStatement("UPDATE core_profiles SET metadata = '{\"settings\": {\"memory.middle_term.enabled\": \"0\"}}' WHERE id = 2");
        $odd = [
            'alias' => [' MEMORY.middle_term.enabled ' => 'Yes'],
            'exact_wins' => [self::MIDDLE_TERM => 'maybe', ' memory.middle_term.enabled' => true],
            'integer' => [self::MIDDLE_TERM => 1],
            'fraction' => [self::MIDDLE_TERM => 1.5],
            'tabbed' => [self::MIDDLE_TERM => "\tON\n"],
        ];
        foreach ($odd as $name => $settings) {
            $this->npcs[$name] = $this->npc(ucfirst($name), 2, $settings);
            $this->addMemories($this->npcs[$name], 1000);
        }
        $this->assertSqlMatchesPhp();
        $candidates = $this->candidates();
        foreach (['hulda', 'alias', 'integer', 'tabbed'] as $name) {
            self::assertContains($this->npcs[$name], $candidates, $name);
        }
        foreach (['faendal', 'exact_wins', 'fraction'] as $name) {
            self::assertNotContains($this->npcs[$name], $candidates, $name);
        }

        $this->migration()->apply(SettingsProjection::preview($connection, new ConfigManager(), 1)['preview_digest']);
        $aela = $this->npc('Aela', null, null);
        $this->addMemories($aela, 1000);
        $this->assertSqlMatchesPhp();
        self::assertContains($this->npcs['hulda'], $this->candidates());
        // Aela stores no override, so she follows the default on.
        self::assertContains($aela, $this->candidates());
    }

    /** A summary computed before an apply is not published after it: the captured fallback no longer holds. */
    public function testWorkerPublicationAfterApplyWritesNothing(): void
    {
        $hulda = $this->npcs['hulda'];
        foreach ($this->npcs as $name => $characterId) {
            if ($name !== 'hulda') {
                $this->db->setNpcMiddleTerm($characterId, false);
            }
        }
        $connection = $this->db->connection;
        $completion = new FakeTextCompletion(function () use ($connection): string {
            $outcome = $this->migration()->apply(SettingsProjection::preview($connection, new ConfigManager(), 1)['preview_digest']);
            self::assertSame(SettingsMigration::APPLIED, $outcome['outcome']);

            return 'Summary';
        });

        $report = (new MiddleTermMemoryWorker(new ConfigManager(), $completion))->run(new WorkerLimits(1));

        self::assertSame([0, 1], [$report->unitsDone, $report->unitsSkipped]);
        self::assertSame([], Npc::findMiddleTermMemory($hulda));
        // The next run captures under the applied model, where Hulda's pin keeps her eligible.
        $report = (new MiddleTermMemoryWorker(new ConfigManager(), FakeTextCompletion::always('Summary')))->run(new WorkerLimits(1));
        self::assertSame(1, $report->unitsDone);
        self::assertCount(1, Npc::findMiddleTermMemory($hulda));
    }

    private function assertSqlMatchesPhp(): void
    {
        Database::getEntityManager()->clear();
        $manager = new ConfigManager();
        $expected = [];
        foreach ($this->db->connection->fetchFirstColumn('SELECT character_id FROM core_npc ORDER BY character_id') as $characterId) {
            if ($manager->isOn(self::MIDDLE_TERM, (int) $characterId)) {
                $expected[] = (int) $characterId;
            }
        }
        $actual = $this->candidates();
        sort($actual);
        self::assertSame($expected, $actual);
    }

    /** @return list<int> */
    private function candidates(): array
    {
        $global = (new ConfigManager())->get(self::MIDDLE_TERM) === true;

        return array_column(Memory::findMiddleTermCandidates(WorkerDatabase::PLAYTHROUGH, ConfigManager::settingsFallbackProfileId(), $global, 1, 1, 200), 'character_id');
    }

    /**
     * Every reader's outcome for each NPC: layered settings, the four dialogue modes, voice, vision and the live observation reads; and the scene values.
     *
     * A connector is [ID, effective mode, fallback, source]; the stored voice
     * ID and the profile assignment are kept beside it. The scene leaves out
     * the Global connector settings, which only the apply adds.
     */
    private function runtime(): array
    {
        Database::getEntityManager()->clear();
        $manager = new ConfigManager();
        $layered = array_filter($manager->definitions(), static fn (array $d): bool => $d['scopes'] !== [ConfigManager::SCOPE_GLOBAL]);
        $values = [];
        foreach ($this->npcs as $characterId) {
            $profileId = Npc::findByCharacterId($characterId)?->getProfileId();
            $values[$characterId]['profile_id'] = $profileId;
            foreach ($layered as $definition) {
                $values[$characterId]['settings'][$definition['key']] = $manager->explain($definition['key'], $characterId)['value'];
            }
            foreach (array_keys(NpcDialogueModel::modes()) as $mode) {
                $choice = NpcDialogueModel::connectorFor($characterId, $mode);
                $values[$characterId]['dialogue'][$mode] = [$choice['connector_id'], $choice['effective_mode'], $choice['source'] === NpcVoice::SOURCE_FALLBACK, $choice['source']];
            }
            $voice = NpcVoice::connectorFor($characterId);
            $values[$characterId]['voice'] = [$voice['connector_id'], $voice['source']];
            $values[$characterId]['stored_voice'] = Npc::findVoiceId($characterId);
            $vision = NpcVision::connectorFor($profileId);
            $values[$characterId]['vision'] = [$vision['connector_id'], $vision['source']];
            $values[$characterId]['observation'] = [$manager->nearbyItemsEnabled($characterId), $manager->listenerFactionsEnabled($characterId)];
        }
        $connectorKeys = [ConfigManager::NPC_TTS_CONNECTOR_ID, ConfigManager::VISION_CONNECTOR_ID];
        foreach ($manager->definitions() as $definition) {
            if (!in_array($definition['key'], $connectorKeys, true)) {
                $values['scene'][$definition['key']] = $manager->explain($definition['key'])['value'];
            }
        }

        return $values;
    }

    /**
     * Returns the outcomes runtime() must give once applied: the same connectors, with the sources of the Global model.
     *
     * A connector the default profile row chose is Global's for an NPC
     * without a profile or whose profile chooses none, and the profile's own
     * for an NPC assigned to the default profile (dialogue read it as the
     * default profile's before).
     */
    private function migrated(array $runtime): array
    {
        foreach ($runtime as $characterId => &$npc) {
            if ($characterId === 'scene') {
                continue;
            }
            $inherited = static fn (string $source): string => $source === NpcVoice::SOURCE_DEFAULT_PROFILE ? ConfigManager::SCOPE_GLOBAL : $source;
            foreach ($npc['dialogue'] as &$choice) {
                $choice[3] = $choice[3] === NpcVoice::SOURCE_DEFAULT_PROFILE && $npc['profile_id'] === 1 ? NpcVoice::SOURCE_NPC_PROFILE : $inherited($choice[3]);
            }
            unset($choice);
            $npc['voice'][1] = $inherited($npc['voice'][1]);
            $npc['vision'][1] = $inherited($npc['vision'][1]);
        }
        unset($npc);

        return $runtime;
    }

    /** @return array<string, mixed> The stored values of $keys, by key; missing ones are left out. */
    private function globals(array $keys): array
    {
        $values = [];
        foreach ($this->db->connection->fetchAllAssociative('SELECT config_key, config_value::text AS v FROM core_config_setting ORDER BY config_key') as $row) {
            if (in_array($row['config_key'], $keys, true)) {
                $values[$row['config_key']] = json_decode($row['v'], true);
            }
        }

        return $values;
    }

    /** @return array<string, list<array<string, mixed>>> The stored rows the migration may touch, as text. */
    private function rows(): array
    {
        $connection = $this->db->connection;

        return [
            'npcs' => $connection->fetchAllAssociative('SELECT character_id, profile_id, voiceid, metadata::text AS metadata FROM core_npc ORDER BY character_id'),
            'history' => $connection->fetchAllAssociative('SELECT character_id, saved_gamets, state_hash, state::text AS state FROM core_npc_history ORDER BY character_id, saved_gamets'),
            'profiles' => $connection->fetchAllAssociative('SELECT * FROM core_profiles ORDER BY id'),
            'config' => $connection->fetchAllAssociative('SELECT config_key, config_value::text AS config_value FROM core_config_setting ORDER BY config_key'),
        ];
    }

    private function migration(): SettingsMigration
    {
        return new SettingsMigration($this->db->connection, new ConfigManager(), 1);
    }

    private function npc(string $name, ?int $profileId, ?array $settings): int
    {
        $characterId = $this->db->addNpc($name, $profileId);
        $this->db->connection->executeStatement(
            "UPDATE core_npc SET voiceid = ?, metadata = metadata || jsonb_build_object('settings', CAST(? AS jsonb)) WHERE character_id = ?",
            [strtolower($name) . 'voice', json_encode($settings ?? new \stdClass()), $characterId]
        );
        if ($settings === null) {
            $this->db->connection->executeStatement("UPDATE core_npc SET metadata = metadata - 'settings' WHERE character_id = ?", [$characterId]);
        }

        return $characterId;
    }

    private function addMemories(int $characterId, int $fromGamets): void
    {
        for ($index = 0; $index < 5; $index++) {
            $this->db->addMemory($fromGamets + $index, "Memory {$index} of {$characterId}", [$characterId]);
        }
    }
}
