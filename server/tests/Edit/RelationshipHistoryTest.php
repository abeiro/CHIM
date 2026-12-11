<?php

/**
 * Checks committed visible relationship changes and the scoped history read.
 *
 * Notes, signals and unchanged or stale edits do not become history. An automatic
 * row is staged with its candidate checkpoint and is read only on the applied lineage.
 * An exposed offer is settled from the baselines current at its first apply or save adoption.
 * A public sentence and its significance ride on that row and are projected only after it settles.
 */
declare(strict_types=1);

namespace Chevo\Tests\Edit;

use Chevo\Core\DbManager\Dao\RelationshipBatchDAO;
use Chevo\Core\DbManager\Dao\RelationshipCheckpointDAO;
use Chevo\Core\DbManager\Database;
use Chevo\Core\DbManager\Editor\EditError;
use Chevo\Core\DbManager\Editor\EntityEditor;
use Chevo\Core\Entities\Relationships\RelationshipCheckpoint;
use Chevo\Core\Entities\Relationships\RelationshipLoadRequest;
use Chevo\Core\Entities\Relationships\RelationshipProposal;
use Chevo\Core\Entities\Relationships\RelationshipState;
use Chevo\Core\Entities\System\ContextEvent;
use Chevo\Core\Entities\System\RelationshipSession;
use Chevo\Core\Entities\System\RelationshipWorkState;
use Chevo\Managers\ConfigManager\ConfigManager;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use DateTimeImmutable;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\ParameterType;
use PHPUnit\Framework\Attributes\DataProvider;
use Chevo\Migrations\Version20261128030500;
use Doctrine\DBAL\Exception;
use Doctrine\DBAL\Schema\Schema;
use Psr\Log\NullLogger;
use PHPUnit\Framework\TestCase;

final class RelationshipHistoryTest extends TestCase
{
    private const ACTIVE = '0f8e6b9a-2c41-4d1e-9b7a-5c3d2e1f0a9b';
    private const OTHER = '1a2b3c4d-5e6f-4a1b-8c2d-3e4f5a6b7c8d';
    private const SESSION = '20000000-0000-4000-8000-000000000011';
    private const GRANT = '20000000-0000-4000-8000-000000000012';
    private const EXCHANGE = '20000000-0000-4000-8000-000000000013';
    private const OFFER = '20000000-0000-4000-8000-000000000015';
    private const BOTH = '20000000-0000-4000-8000-000000000016';

    /** The NPC editor reports only the attitude applied in the loaded playthrough. */
    public function testPlayerAttitudeFollowsAppliedLoadOnPostgres(): void
    {
        $schema = PostgresTestSchema::create();
        if ($schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        try {
            $db = $schema->connection;
            $db->executeStatement(
                'INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) '
                . 'VALUES (?, TRUE, NOW(), NOW()), (?, FALSE, NOW(), NOW())',
                [self::ACTIVE, self::OTHER]
            );
            $source = (int) $db->fetchOne("INSERT INTO core_npc (canonical_name) VALUES ('Lydia') RETURNING character_id");
            $editor = new EntityEditor(Database::getEntityManager());
            $read = static fn (string $scope) => $editor->readRelationshipPlayerAttitude(
                'playthrough',
                [$scope, 'relationships', (string) $source, 'player-attitude'],
                []
            );
            $dao = new RelationshipCheckpointDAO($db);
            $checkpoint = new RelationshipCheckpoint(["{$source}:player:" => new RelationshipState(24, 'grateful', 0, 0)], 0);
            self::assertSame('inserted', $dao->store(self::ACTIVE, self::OFFER, $checkpoint));
            $db->executeStatement(
                'INSERT INTO core_relationship_session (playthrough_id, session_id, grant_id, offered_token, offered_exchange, offered_exposed) '
                . 'VALUES (?, ?, ?, ?, ?, TRUE)',
                [self::ACTIVE, self::SESSION, self::GRANT, self::OFFER, self::EXCHANGE]
            );
            self::assertSame('neutral', $read(self::ACTIVE)['status']);
            self::assertSame('not_loaded', $read(self::OTHER)['status']);
            $db->executeStatement('UPDATE core_relationship_session SET applied_token = ? WHERE playthrough_id = ?', [self::OFFER, self::ACTIVE]);
            self::assertSame([
                'playthrough_id' => self::ACTIVE,
                'source_character_id' => $source,
                'status' => 'applied',
                'affinity' => 24,
                'type' => 'grateful',
            ], $read(self::ACTIVE));
            $db->executeStatement('UPDATE core_relationship_session SET applied_token = NULL WHERE playthrough_id = ?', [self::ACTIVE]);
            self::assertSame('neutral', $read(self::ACTIVE)['status']);
        } finally {
            $schema->drop();
        }
    }

    /**
     * Records add, affinity, type, remove and retarget deltas, and hides notes, no-ops and other scopes.
     */
    public function testCommittedRelationshipHistoryOnPostgres(): void
    {
        $schema = PostgresTestSchema::create();
        if ($schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        try {
            $editor = new EntityEditor(Database::getEntityManager());
            $db = $schema->connection;
            foreach ([self::ACTIVE => 'true', self::OTHER => 'false'] as $id => $active) {
                $db->executeStatement(
                    "INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (:id, {$active}, NOW(), NOW())",
                    ['id' => $id]
                );
            }
            $npc = fn (string $name): int => (int) $db->fetchOne(
                'INSERT INTO core_npc (canonical_name, metadata) VALUES (:name, CAST(:metadata AS jsonb)) RETURNING character_id',
                ['name' => $name, 'metadata' => '{"active": true}']
            );
            $source = $npc('Lydia');
            $target = $npc('Faendal');
            $destination = $npc('Camilla');
            $otherSource = $npc('Sven');
            $secret = 'PRIVATE-HISTORY-NOTE';
            $detail = 'DETAIL-SENTINEL-HISTORY';
            $signal = 'SIGNAL-SENTINEL-HISTORY';
            $fields = [
                'relation_detail' => $detail,
                'custom_info' => 'kept-context',
                'private_notes' => $secret,
                'automatic_updates_locked' => false,
                'baseline_affinity' => -40,
                'baseline_type' => 'rival',
            ];
            $key = [self::ACTIVE, 'relationships', (string) $source, (string) $target];
            $historyKey = [self::ACTIVE, 'relationships', (string) $source, 'history'];

            $created = $editor->updateRelationship('playthrough', $key, $fields + ['expected_revision' => 0]);
            self::assertTrue($created['changed']);
            $page = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame([self::ACTIVE, $source], [$page['playthrough_id'], $page['source_character_id']]);
            self::assertCount(1, $page['items']);
            self::assertSame('add', $page['items'][0]['kind']);
            self::assertSame([$target, 'Faendal', null, -40, null, 'rival', null, null], [
                $page['items'][0]['target_character_id'], $page['items'][0]['target_name'],
                $page['items'][0]['before_affinity'], $page['items'][0]['after_affinity'],
                $page['items'][0]['before_type'], $page['items'][0]['after_type'],
                $page['items'][0]['reason'], $page['items'][0]['game_time'],
            ]);
            self::assertSame(
                ['id', 'kind', 'target_character_id', 'target_name', 'before_affinity', 'after_affinity', 'before_type', 'after_type', 'reason', 'game_time', 'created_at'],
                array_keys($page['items'][0])
            );
            $encoded = json_encode($page, JSON_THROW_ON_ERROR);
            self::assertStringNotContainsString($secret, $encoded);
            self::assertStringNotContainsString($detail, $encoded);
            self::assertStringNotContainsString($signal, $encoded);

            $notes = $editor->updateRelationship('playthrough', $key, ['relation_detail' => 'Sees them still', 'signals' => [
                'last' => $signal, 'best' => '', 'worst' => '', 'best_delta' => null, 'worst_delta' => null,
            ]] + $fields + ['expected_revision' => 1]);
            self::assertTrue($notes['changed']);
            self::assertCount(1, $editor->listRelationshipHistory('playthrough', $historyKey, [])['items']);
            self::assertFalse($editor->updateRelationship('playthrough', $key, ['relation_detail' => 'Sees them still', 'signals' => [
                'last' => $signal, 'best' => '', 'worst' => '', 'best_delta' => null, 'worst_delta' => null,
            ]] + $fields + ['expected_revision' => 2])['changed']);
            self::assertCount(1, $editor->listRelationshipHistory('playthrough', $historyKey, [])['items']);

            $changed = $editor->updateRelationship('playthrough', $key, [
                'baseline_affinity' => -15, 'baseline_type' => 'friend', 'relation_detail' => 'Sees them still',
            ] + $fields + ['expected_revision' => 2]);
            self::assertTrue($changed['changed']);
            $deltas = $editor->listRelationshipHistory('playthrough', $historyKey, [])['items'];
            self::assertSame(['type', 'affinity', 'add'], array_column($deltas, 'kind'));
            self::assertSame([-40, -15, 'rival', 'friend'], [
                $deltas[0]['before_affinity'], $deltas[0]['after_affinity'], $deltas[0]['before_type'], $deltas[0]['after_type'],
            ]);
            self::assertSame([-40, -15, 'rival', 'friend'], [
                $deltas[1]['before_affinity'], $deltas[1]['after_affinity'], $deltas[1]['before_type'], $deltas[1]['after_type'],
            ]);

            try {
                $editor->updateRelationship('playthrough', $key, [
                    'baseline_affinity' => 5, 'baseline_type' => 'friend', 'relation_detail' => 'Sees them still',
                ] + $fields + ['expected_revision' => 2]);
                self::fail('A stale relationship edit must be refused.');
            } catch (EditError $error) {
                self::assertSame(409, $error->getStatus());
            }
            self::assertCount(3, $editor->listRelationshipHistory('playthrough', $historyKey, [])['items']);

            $removed = $editor->removeRelationship('playthrough', $key, ['expected_revision' => 3]);
            self::assertTrue($removed['changed']);
            $afterRemove = $editor->listRelationshipHistory('playthrough', $historyKey, [])['items'];
            self::assertSame('remove', $afterRemove[0]['kind']);
            self::assertSame([-15, null, 'friend', null], [
                $afterRemove[0]['before_affinity'], $afterRemove[0]['after_affinity'],
                $afterRemove[0]['before_type'], $afterRemove[0]['after_type'],
            ]);
            self::assertFalse($editor->removeRelationship('playthrough', $key, ['expected_revision' => 4])['changed']);
            self::assertCount(4, $editor->listRelationshipHistory('playthrough', $historyKey, [])['items']);

            $revived = $editor->updateRelationship('playthrough', $key, $fields + ['expected_revision' => 4]);
            self::assertTrue($revived['changed']);
            self::assertSame('add', $editor->listRelationshipHistory('playthrough', $historyKey, [])['items'][0]['kind']);

            $moved = $editor->retargetRelationship('playthrough', $key, [
                'target_character_id' => $destination, 'expected_revision' => 5,
            ]);
            self::assertTrue($moved['changed']);
            $movePage = $editor->listRelationshipHistory('playthrough', $historyKey, [])['items'];
            self::assertSame(['add', 'remove'], [$movePage[0]['kind'], $movePage[1]['kind']]);
            self::assertSame([$destination, 'Camilla', null, -40], [
                $movePage[0]['target_character_id'], $movePage[0]['target_name'],
                $movePage[0]['before_affinity'], $movePage[0]['after_affinity'],
            ]);
            self::assertSame([$target, -40, null], [
                $movePage[1]['target_character_id'], $movePage[1]['before_affinity'], $movePage[1]['after_affinity'],
            ]);
            self::assertStringNotContainsString($secret, json_encode($movePage, JSON_THROW_ON_ERROR));

            $elsewhere = $editor->updateRelationship('playthrough', [self::OTHER, 'relationships', (string) $source, (string) $target], $fields + ['expected_revision' => 0]);
            self::assertTrue($elsewhere['changed']);
            $otherSourceSaved = $editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, (string) $target], $fields + ['expected_revision' => 0]);
            self::assertTrue($otherSourceSaved['changed']);
            self::assertCount(7, $editor->listRelationshipHistory('playthrough', $historyKey, [])['items']);
            $otherPage = $editor->listRelationshipHistory('playthrough', [self::OTHER, 'relationships', (string) $source, 'history'], []);
            self::assertSame(self::OTHER, $otherPage['playthrough_id']);
            self::assertSame(['add'], array_column($otherPage['items'], 'kind'));
            $otherSourcePage = $editor->listRelationshipHistory('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, 'history'], []);
            self::assertSame($otherSource, $otherSourcePage['source_character_id']);
            self::assertSame(['add'], array_column($otherSourcePage['items'], 'kind'));

            $busy = $npc('Busy');
            for ($affinity = 1; $affinity <= 11; $affinity++) {
                $editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $busy, (string) $target], [
                    'relation_detail' => '', 'custom_info' => '', 'private_notes' => '', 'automatic_updates_locked' => false,
                    'baseline_affinity' => $affinity, 'baseline_type' => 'neutral', 'expected_revision' => $affinity === 1 ? 0 : $affinity - 1,
                ]);
            }
            $recent = $editor->listRelationshipHistory('playthrough', [self::ACTIVE, 'relationships', (string) $busy, 'history'], []);
            self::assertCount(10, $recent['items']);
            self::assertSame(11, $recent['items'][0]['after_affinity']);
            self::assertNotContains('add', array_column($recent['items'], 'kind'));
            self::assertSame(11, (int) $db->fetchOne(
                'SELECT COUNT(*) FROM core_relationship_change WHERE playthrough_id = ? AND source_character_id = ?',
                [self::ACTIVE, $busy]
            ));

            $clearedSource = $npc('Cleared');
            self::assertTrue($editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $clearedSource, (string) $target], [
                'relation_detail' => '', 'custom_info' => '', 'private_notes' => $secret, 'automatic_updates_locked' => false,
                'baseline_affinity' => 3, 'baseline_type' => 'neutral', 'expected_revision' => 0,
            ])['changed']);
            $editor->clearOutgoingRelationships('playthrough', [self::ACTIVE, 'relationships', (string) $clearedSource], ['confirm' => true], []);
            $cleared = $editor->listRelationshipHistory('playthrough', [self::ACTIVE, 'relationships', (string) $clearedSource, 'history'], []);
            self::assertSame(['remove', 'add'], array_column($cleared['items'], 'kind'));
            self::assertStringNotContainsString($secret, json_encode($cleared, JSON_THROW_ON_ERROR));

            try {
                $editor->listRelationshipHistory('playthrough', $historyKey, ['limit' => '10']);
                self::fail('Relationship history must refuse query parameters.');
            } catch (EditError $error) {
                self::assertSame(400, $error->getStatus());
            }
            try {
                $editor->listRelationshipHistory('playthrough', [self::ACTIVE, 'relationships', '999999', 'history'], []);
                self::fail('A missing source must be refused.');
            } catch (EditError $error) {
                self::assertSame(404, $error->getStatus());
                self::assertStringStartsWith('not_found', $error->getMessage());
            }
        } finally {
            $schema->drop();
        }
    }

    /**
     * Stages one automatic row with the candidate and shows it only on the applied lineage.
     *
     * A pending offer is stored and hidden. Promotion reveals it without a second row. Another
     * branch stays hidden, including when a retained pointer names it while the session applies
     * an older checkpoint. Loading the exposed offer directly reveals the staged row. An old
     * checkpoint with no parent adds none. Another playthrough does not see these rows.
     */
    public function testCheckpointLineageHistoryOnPostgres(): void
    {
        $schema = PostgresTestSchema::create();
        if ($schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        try {
            $editor = new EntityEditor(Database::getEntityManager());
            $db = $schema->connection;
            foreach ([self::ACTIVE => 'true', self::OTHER => 'false'] as $id => $active) {
                $db->executeStatement(
                    "INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (:id, {$active}, NOW(), NOW())",
                    ['id' => $id]
                );
            }
            $npc = fn (string $name): int => (int) $db->fetchOne(
                'INSERT INTO core_npc (canonical_name, metadata) VALUES (:name, CAST(:metadata AS jsonb)) RETURNING character_id',
                ['name' => $name, 'metadata' => '{"active": true}']
            );
            $source = $npc('Lydia');
            $target = $npc('Faendal');
            $otherSource = $npc('Sven');
            $secret = 'SECRET-DIALOGUE-HISTORY';
            $db->executeStatement(
                'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, CAST(:value AS jsonb), NOW())',
                ['key' => 'relationship.evaluation.connector_id', 'value' => '7']
            );
            $db->executeStatement(
                'INSERT INTO core_relationship_session (playthrough_id, session_id, grant_id, offered_exposed, retention_requested) '
                . 'VALUES (:playthrough, :session, :grant, FALSE, FALSE)',
                ['playthrough' => self::ACTIVE, 'session' => self::SESSION, 'grant' => self::GRANT]
            );
            self::assertTrue($editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $source, (string) $target], [
                'relation_detail' => '', 'custom_info' => '', 'private_notes' => $secret, 'automatic_updates_locked' => false,
                'baseline_affinity' => 18, 'baseline_type' => 'neutral', 'expected_revision' => 0,
            ])['changed']);
            self::assertTrue($editor->updateRelationship('playthrough', [self::OTHER, 'relationships', (string) $source, (string) $target], [
                'relation_detail' => '', 'custom_info' => '', 'private_notes' => $secret, 'automatic_updates_locked' => false,
                'baseline_affinity' => 1, 'baseline_type' => 'neutral', 'expected_revision' => 0,
            ])['changed']);
            self::assertTrue($editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, (string) $target], [
                'relation_detail' => '', 'custom_info' => '', 'private_notes' => '', 'automatic_updates_locked' => false,
                'baseline_affinity' => 2, 'baseline_type' => 'neutral', 'expected_revision' => 0,
            ])['changed']);
            $historyKey = [self::ACTIVE, 'relationships', (string) $source, 'history'];

            $first = $this->publishOffer($db, $source, $target, self::EXCHANGE, 444, $secret);
            $pending = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame(['add'], array_column($pending['items'], 'kind'));
            self::assertSame(1, $this->automaticCount($db, $source));
            // The pointer alone must not publish a row that never settled.
            $db->executeStatement('UPDATE core_relationship_session SET applied_token = ? WHERE playthrough_id = ?', [$first, self::ACTIVE]);
            self::assertSame(['add'], array_column($editor->listRelationshipHistory('playthrough', $historyKey, [])['items'], 'kind'));
            $db->executeStatement('UPDATE core_relationship_session SET applied_token = NULL WHERE playthrough_id = ?', [self::ACTIVE]);
            self::assertNull($db->fetchOne('SELECT parent_token FROM core_relationship_checkpoint WHERE token = ?', [$first]));
            $payload = json_decode((string) $db->fetchOne('SELECT state::text FROM core_relationship_checkpoint WHERE token = ?', [$first]), true);
            self::assertSame(['pairs', 'closedThrough'], array_keys($payload));

            $dao = new RelationshipBatchDAO($db);
            $dao->expose(self::GRANT, $first);
            $promoted = $dao->promote($dao->lockSession(self::ACTIVE), $first);
            self::assertSame($first, $promoted['applied_token']);
            $visible = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame(['affinity', 'add'], array_column($visible['items'], 'kind'));
            self::assertSame([18, 20, 'neutral', 'grateful', 444, null], [
                $visible['items'][0]['before_affinity'], $visible['items'][0]['after_affinity'],
                $visible['items'][0]['before_type'], $visible['items'][0]['after_type'],
                $visible['items'][0]['game_time'], $visible['items'][0]['reason'],
            ]);
            self::assertSame($target, $visible['items'][0]['target_character_id']);
            self::assertStringNotContainsString($secret, json_encode($visible, JSON_THROW_ON_ERROR));
            self::assertNotContains(99999, array_column($visible['items'], 'game_time'));
            self::assertSame($first, $dao->promote($dao->lockSession(self::ACTIVE), $first)['applied_token']);
            self::assertSame(1, $this->automaticCount($db, $source));

            // Checkpoints for other NPCs must not hide this source's last change.
            $tail = $db->fetchOne(
                'WITH tokens AS MATERIALIZED (SELECT n, gen_random_uuid() AS token FROM generate_series(1, 129) n), '
                . 'inserted AS (INSERT INTO core_relationship_checkpoint (token, parent_token, playthrough_id, version, state) '
                . 'SELECT token, LAG(token, 1, CAST(:first AS uuid)) OVER (ORDER BY n), :playthrough, 1, '
                . 'CAST(:state AS jsonb) FROM tokens RETURNING token) '
                . 'SELECT inserted.token FROM inserted JOIN tokens USING (token) WHERE tokens.n = 129',
                ['first' => $first, 'playthrough' => self::ACTIVE, 'state' => '{"pairs": {}, "closedThrough": 0}']
            );
            self::assertIsString($tail);
            $db->executeStatement('UPDATE core_relationship_session SET applied_token = ? WHERE playthrough_id = ?', [$tail, self::ACTIVE]);
            self::assertSame([444, null], array_column($editor->listRelationshipHistory('playthrough', $historyKey, [])['items'], 'game_time'));
            $migration = new Version20261128030500($db, new NullLogger());
            $migration->down(new Schema());
            try {
                $db->transactional(static function (Connection $db) use ($migration): void {
                    foreach ($migration->getSql() as $query) {
                        $db->executeStatement($query->getStatement(), $query->getParameters(), $query->getTypes());
                    }
                });
                self::fail('Rollback erased populated checkpoint lineage.');
            } catch (Exception $exception) {
                self::assertStringContainsString('relationship checkpoint lineage is stored', $exception->getMessage());
            }
            self::assertSame([444, null], array_column($editor->listRelationshipHistory('playthrough', $historyKey, [])['items'], 'game_time'));
            $db->executeStatement('UPDATE core_relationship_session SET applied_token = ? WHERE playthrough_id = ?', [$first, self::ACTIVE]);

            $branch = $this->publishOffer($db, $source, $target, self::OFFER, 555, $secret);
            self::assertSame($first, $db->fetchOne('SELECT parent_token FROM core_relationship_checkpoint WHERE token = ?', [$branch]));
            self::assertSame(2, $this->automaticCount($db, $source));
            $whilePending = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame([444, null], array_column($whilePending['items'], 'game_time'));
            $db->executeStatement('UPDATE core_playthrough SET relationship_retained_token = ? WHERE playthrough_id = ?', [$branch, self::ACTIVE]);
            self::assertSame([444, null], array_column($editor->listRelationshipHistory('playthrough', $historyKey, [])['items'], 'game_time'));
            $db->executeStatement('UPDATE core_playthrough SET relationship_retained_token = ? WHERE playthrough_id = ?', [$first, self::ACTIVE]);

            (new ConfigManager())->set(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA, true);
            $dao->expose(self::GRANT, $branch);
            $adopted = RelationshipSession::load(
                self::ACTIVE,
                '20000000-0000-4000-8000-000000000021',
                RelationshipLoadRequest::decode(['version' => 1, 'state' => 'present', 'token' => $branch], true, true)
            );
            self::assertSame($branch, $adopted['token']);
            self::assertArrayNotHasKey('retained_token', $adopted);
            self::assertSame($branch, $db->fetchOne('SELECT applied_token FROM core_relationship_session'));
            $adoptedPage = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame([555, 444, null], array_column($adoptedPage['items'], 'game_time'));
            self::assertSame(['affinity', 'affinity', 'add'], array_column($adoptedPage['items'], 'kind'));
            self::assertSame(2, $this->automaticCount($db, $source));
            self::assertStringNotContainsString($secret, json_encode($adoptedPage, JSON_THROW_ON_ERROR));

            (new ConfigManager())->set(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA, false);
            $older = RelationshipSession::load(
                self::ACTIVE,
                '20000000-0000-4000-8000-000000000022',
                RelationshipLoadRequest::decode(['version' => 1, 'state' => 'present', 'token' => $first], false, null)
            );
            self::assertSame($first, $older['token']);
            self::assertSame([444, null], array_column($editor->listRelationshipHistory('playthrough', $historyKey, [])['items'], 'game_time'));

            $legacy = '20000000-0000-4000-8000-0000000000aa';
            $db->executeStatement(
                'INSERT INTO core_relationship_checkpoint (token, playthrough_id, version, state) VALUES (?, ?, 1, CAST(? AS jsonb))',
                [$legacy, self::ACTIVE, '{"pairs": {}, "closedThrough": 0}']
            );
            $beforeLegacy = $this->historyCount($db, $source);
            $loadedLegacy = RelationshipSession::load(
                self::ACTIVE,
                '20000000-0000-4000-8000-000000000023',
                RelationshipLoadRequest::decode(['version' => 1, 'state' => 'present', 'token' => $legacy], false, null)
            );
            self::assertSame($legacy, $loadedLegacy['token']);
            self::assertNull($db->fetchOne('SELECT parent_token FROM core_relationship_checkpoint WHERE token = ?', [$legacy]));
            self::assertSame($beforeLegacy, $this->historyCount($db, $source));
            self::assertSame(['add'], array_column($editor->listRelationshipHistory('playthrough', $historyKey, [])['items'], 'kind'));

            $db->executeStatement('DELETE FROM core_relationship_session');
            $db->executeStatement('UPDATE core_playthrough SET relationship_retained_token = ? WHERE playthrough_id = ?', [$branch, self::ACTIVE]);
            self::assertSame([555, 444, null], array_column($editor->listRelationshipHistory('playthrough', $historyKey, [])['items'], 'game_time'));
            $db->executeStatement('UPDATE core_playthrough SET relationship_retained_token = ? WHERE playthrough_id = ?', [$branch, self::OTHER]);
            $otherPage = $editor->listRelationshipHistory('playthrough', [self::OTHER, 'relationships', (string) $source, 'history'], []);
            self::assertSame(['add'], array_column($otherPage['items'], 'kind'));
            self::assertSame(1, $otherPage['items'][0]['after_affinity']);
            $otherSourcePage = $editor->listRelationshipHistory('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, 'history'], []);
            self::assertSame(['add'], array_column($otherSourcePage['items'], 'kind'));
        } finally {
            $schema->drop();
        }
    }

    /**
     * Settles an exposed offer after an authored affinity edit, and drops one whose components no longer differ.
     *
     * Finish, expose, the authored update, then promote. A later manual edit leaves the settled row in place.
     */
    public function testExposedOfferSettlesAtPromoteOnPostgres(): void
    {
        $schema = PostgresTestSchema::create();
        if ($schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        try {
            $editor = new EntityEditor(Database::getEntityManager());
            $db = $schema->connection;
            $db->executeStatement(
                "INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (:id, true, NOW(), NOW())",
                ['id' => self::ACTIVE]
            );
            $npc = fn (string $name): int => (int) $db->fetchOne(
                'INSERT INTO core_npc (canonical_name, metadata) VALUES (:name, CAST(:metadata AS jsonb)) RETURNING character_id',
                ['name' => $name, 'metadata' => '{"active": true}']
            );
            $source = $npc('Lydia');
            $target = $npc('Faendal');
            $other = $npc('Sven');
            $secret = 'SECRET-DIALOGUE-HISTORY';
            $db->executeStatement(
                'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, CAST(:value AS jsonb), NOW())',
                ['key' => 'relationship.evaluation.connector_id', 'value' => '7']
            );
            $db->executeStatement(
                'INSERT INTO core_relationship_session (playthrough_id, session_id, grant_id, offered_exposed, retention_requested) '
                . 'VALUES (:playthrough, :session, :grant, FALSE, FALSE)',
                ['playthrough' => self::ACTIVE, 'session' => self::SESSION, 'grant' => self::GRANT]
            );
            $fields = [
                'relation_detail' => '', 'custom_info' => '', 'private_notes' => $secret, 'automatic_updates_locked' => false,
                'baseline_affinity' => 18, 'baseline_type' => 'neutral',
            ];
            $key = [self::ACTIVE, 'relationships', (string) $source, (string) $target];
            $historyKey = [self::ACTIVE, 'relationships', (string) $source, 'history'];
            self::assertTrue($editor->updateRelationship('playthrough', $key, $fields + ['expected_revision' => 0])['changed']);

            $offer = $this->publishOffer($db, $source, $target, self::EXCHANGE, 444, $secret);
            $stagedId = (int) $db->fetchOne('SELECT id FROM core_relationship_change WHERE checkpoint_token = ?', [$offer]);
            (new RelationshipBatchDAO($db))->expose(self::GRANT, $offer);
            self::assertTrue($editor->updateRelationship('playthrough', $key, ['baseline_affinity' => 30] + $fields + ['expected_revision' => 1])['changed']);
            $whileStaged = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame(['affinity', 'add'], array_column($whileStaged['items'], 'kind'));
            self::assertNotContains(444, array_column($whileStaged['items'], 'game_time'));

            $dao = new RelationshipBatchDAO($db);
            self::assertSame($offer, $dao->promote($dao->lockSession(self::ACTIVE), $offer)['applied_token']);
            $page = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame(['type', 'affinity', 'add'], array_column($page['items'], 'kind'));
            self::assertSame([30, 30, 'neutral', 'grateful', 444, null], [
                $page['items'][0]['before_affinity'], $page['items'][0]['after_affinity'],
                $page['items'][0]['before_type'], $page['items'][0]['after_type'],
                $page['items'][0]['game_time'], $page['items'][0]['reason'],
            ]);
            self::assertSame([18, 30, 'neutral', 'neutral', null], [
                $page['items'][1]['before_affinity'], $page['items'][1]['after_affinity'],
                $page['items'][1]['before_type'], $page['items'][1]['after_type'],
                $page['items'][1]['game_time'],
            ]);
            self::assertGreaterThan($page['items'][1]['id'], $page['items'][0]['id']);
            self::assertNotSame($stagedId, $page['items'][0]['id']);
            self::assertSame(1, $this->automaticCount($db, $source));
            self::assertStringNotContainsString($secret, json_encode($page, JSON_THROW_ON_ERROR));
            $settledId = $page['items'][0]['id'];

            self::assertTrue($editor->updateRelationship('playthrough', $key, [
                'baseline_affinity' => 30, 'baseline_type' => 'rival',
            ] + $fields + ['expected_revision' => 2])['changed']);
            $later = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame(['type', 'type', 'affinity', 'add'], array_column($later['items'], 'kind'));
            $kept = array_values(array_filter($later['items'], static fn (array $item): bool => $item['id'] === $settledId));
            self::assertSame([30, 30, 'neutral', 'grateful', 444], [
                $kept[0]['before_affinity'], $kept[0]['after_affinity'],
                $kept[0]['before_type'], $kept[0]['after_type'], $kept[0]['game_time'],
            ]);
            self::assertSame(1, $this->automaticCount($db, $source));

            $otherKey = [self::ACTIVE, 'relationships', (string) $other, (string) $target];
            self::assertTrue($editor->updateRelationship('playthrough', $otherKey, $fields + ['expected_revision' => 0])['changed']);
            $cleared = $this->publishOffer($db, $other, $target, self::BOTH, 777, $secret);
            $dao->expose(self::GRANT, $cleared);
            self::assertTrue($editor->updateRelationship('playthrough', $otherKey, [
                'baseline_affinity' => 4, 'baseline_type' => 'friend',
            ] + $fields + ['expected_revision' => 1])['changed']);
            self::assertSame($cleared, $dao->promote($dao->lockSession(self::ACTIVE), $cleared)['applied_token']);
            $otherPage = $editor->listRelationshipHistory('playthrough', [self::ACTIVE, 'relationships', (string) $other, 'history'], []);
            self::assertSame(['type', 'affinity', 'add'], array_column($otherPage['items'], 'kind'));
            self::assertSame([18, 4, 'neutral', 'friend'], [
                $otherPage['items'][0]['before_affinity'], $otherPage['items'][0]['after_affinity'],
                $otherPage['items'][0]['before_type'], $otherPage['items'][0]['after_type'],
            ]);
            self::assertNotContains(777, array_column($otherPage['items'], 'game_time'));
            self::assertSame(0, $this->automaticCount($db, $other));
            self::assertFalse($db->fetchOne('SELECT 1 FROM core_relationship_change WHERE checkpoint_token = ?', [$cleared]));
        } finally {
            $schema->drop();
        }
    }

    /**
     * Settles the same staged offer when a native save adopts it instead of promote().
     *
     * The earlier applied automatic row stays after the authored edit and after adoption.
     */
    #[DataProvider('saveAdoptionModes')]
    public function testSaveAdoptionSettlesStagedOfferOnPostgres(bool $retention, bool $reloadOlder): void
    {
        $schema = PostgresTestSchema::create();
        if ($schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        try {
            $editor = new EntityEditor(Database::getEntityManager());
            $db = $schema->connection;
            $db->executeStatement(
                "INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (:id, true, NOW(), NOW())",
                ['id' => self::ACTIVE]
            );
            $npc = fn (string $name): int => (int) $db->fetchOne(
                'INSERT INTO core_npc (canonical_name, metadata) VALUES (:name, CAST(:metadata AS jsonb)) RETURNING character_id',
                ['name' => $name, 'metadata' => '{"active": true}']
            );
            $source = $npc('Lydia');
            $target = $npc('Faendal');
            $secret = 'SECRET-DIALOGUE-HISTORY';
            $db->executeStatement(
                'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, CAST(:value AS jsonb), NOW())',
                ['key' => 'relationship.evaluation.connector_id', 'value' => '7']
            );
            $db->executeStatement(
                'INSERT INTO core_relationship_session (playthrough_id, session_id, grant_id, offered_exposed, retention_requested) '
                . 'VALUES (:playthrough, :session, :grant, FALSE, FALSE)',
                ['playthrough' => self::ACTIVE, 'session' => self::SESSION, 'grant' => self::GRANT]
            );
            $fields = [
                'relation_detail' => '', 'custom_info' => '', 'private_notes' => $secret, 'automatic_updates_locked' => false,
                'baseline_affinity' => 18, 'baseline_type' => 'neutral',
            ];
            $key = [self::ACTIVE, 'relationships', (string) $source, (string) $target];
            $historyKey = [self::ACTIVE, 'relationships', (string) $source, 'history'];
            self::assertTrue($editor->updateRelationship('playthrough', $key, $fields + ['expected_revision' => 0])['changed']);

            $dao = new RelationshipBatchDAO($db);
            $first = $this->publishOffer($db, $source, $target, self::EXCHANGE, 444, $secret);
            $dao->expose(self::GRANT, $first);
            self::assertSame($first, $dao->promote($dao->lockSession(self::ACTIVE), $first)['applied_token']);
            $firstId = $editor->listRelationshipHistory('playthrough', $historyKey, [])['items'][0]['id'];

            $second = $this->publishOffer($db, $source, $target, self::OFFER, 555, $secret);
            $dao->expose(self::GRANT, $second);
            self::assertTrue($editor->updateRelationship('playthrough', $key, ['baseline_type' => 'friend'] + $fields + ['expected_revision' => 1])['changed']);
            $beforeAdopt = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame(['type', 'affinity', 'add'], array_column($beforeAdopt['items'], 'kind'));
            self::assertSame($firstId, $beforeAdopt['items'][1]['id']);
            self::assertSame([18, 20, 'neutral', 'grateful', 444], [
                $beforeAdopt['items'][1]['before_affinity'], $beforeAdopt['items'][1]['after_affinity'],
                $beforeAdopt['items'][1]['before_type'], $beforeAdopt['items'][1]['after_type'],
                $beforeAdopt['items'][1]['game_time'],
            ]);

            (new ConfigManager())->set(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA, $retention);
            if ($reloadOlder) {
                RelationshipSession::load(
                    self::ACTIVE,
                    '20000000-0000-4000-8000-000000000030',
                    RelationshipLoadRequest::decode(['version' => 1, 'state' => 'present', 'token' => $first], false, null)
                );
                self::assertNull($db->fetchOne('SELECT offered_token FROM core_relationship_session'));
                self::assertSame([null, 444, null], array_column(
                    $editor->listRelationshipHistory('playthrough', $historyKey, [])['items'], 'game_time'
                ));
            }
            $adopted = RelationshipSession::load(
                self::ACTIVE,
                '20000000-0000-4000-8000-000000000031',
                RelationshipLoadRequest::decode(['version' => 1, 'state' => 'present', 'token' => $second], $retention, $retention ? true : null)
            );
            self::assertSame($second, $adopted['token']);
            self::assertArrayNotHasKey('retained_token', $adopted);
            $page = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame(['affinity', 'type', 'affinity', 'add'], array_column($page['items'], 'kind'));
            self::assertSame([555, null, 444, null], array_column($page['items'], 'game_time'));
            self::assertSame([20, 22, 'friend', 'friend', null], [
                $page['items'][0]['before_affinity'], $page['items'][0]['after_affinity'],
                $page['items'][0]['before_type'], $page['items'][0]['after_type'],
                $page['items'][0]['reason'],
            ]);
            self::assertSame([18, 18, 'neutral', 'friend'], [
                $page['items'][1]['before_affinity'], $page['items'][1]['after_affinity'],
                $page['items'][1]['before_type'], $page['items'][1]['after_type'],
            ]);
            self::assertSame($firstId, $page['items'][2]['id']);
            self::assertSame([18, 20, 'neutral', 'grateful'], [
                $page['items'][2]['before_affinity'], $page['items'][2]['after_affinity'],
                $page['items'][2]['before_type'], $page['items'][2]['after_type'],
            ]);
            self::assertSame(2, $this->automaticCount($db, $source));
            self::assertStringNotContainsString($secret, json_encode($page, JSON_THROW_ON_ERROR));
            self::assertSame($adopted, RelationshipSession::load(
                self::ACTIVE,
                '20000000-0000-4000-8000-000000000031',
                RelationshipLoadRequest::decode(['version' => 1, 'state' => 'present', 'token' => $second], $retention, $retention ? true : null)
            ));
            self::assertSame(2, $this->automaticCount($db, $source));
        } finally {
            $schema->drop();
        }
    }

    /** @return array<string, array{bool, bool}> The normal and retention-aware load paths. */
    public static function saveAdoptionModes(): array
    {
        return ['normal load' => [false, false], 'retention load' => [true, false], 'after older load' => [false, true]];
    }

    /**
     * Projects Last, Best and Worst only from settled rows on the applied branch.
     *
     * A pending offer is stored and hidden. Native apply and save adoption reveal it.
     * An equal extreme replaces the sentence. An older load drops the other branch.
     * Authored text stays in signals and wins that slot. Removal, retarget and both
     * locks do not publish a sentence, and the checkpoint payload stays the gameplay state.
     */
    public function testAutomaticSignalsFollowSettledLineageOnPostgres(): void
    {
        $schema = PostgresTestSchema::create();
        if ($schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        try {
            $editor = new EntityEditor(Database::getEntityManager());
            $db = $schema->connection;
            $db->executeStatement(
                "INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (:id, true, NOW(), NOW())",
                ['id' => self::ACTIVE]
            );
            $npc = fn (string $name): int => (int) $db->fetchOne(
                'INSERT INTO core_npc (canonical_name, metadata) VALUES (:name, CAST(:metadata AS jsonb)) RETURNING character_id',
                ['name' => $name, 'metadata' => '{"active": true}']
            );
            $source = $npc('Lydia');
            $target = $npc('Faendal');
            $destination = $npc('Camilla');
            $secret = 'SECRET-DIALOGUE-HISTORY';
            $manual = 'Manual watch.';
            $promise = 'Source kept a promise.';
            $item = 'Source returned a lost item.';
            $meal = 'Source shared a meal.';
            $broke = 'Source broke a promise.';
            $gate = 'Source kept the gate.';
            $authored = ['last' => $manual, 'best' => '', 'worst' => '', 'best_delta' => null, 'worst_delta' => null];
            $empty = ['last' => '', 'best' => '', 'worst' => '', 'best_delta' => null, 'worst_delta' => null];
            $db->executeStatement(
                'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, CAST(:value AS jsonb), NOW())',
                ['key' => 'relationship.evaluation.connector_id', 'value' => '7']
            );
            $db->executeStatement(
                'INSERT INTO core_relationship_session (playthrough_id, session_id, grant_id, offered_exposed, retention_requested) '
                . 'VALUES (:playthrough, :session, :grant, FALSE, FALSE)',
                ['playthrough' => self::ACTIVE, 'session' => self::SESSION, 'grant' => self::GRANT]
            );
            $fields = [
                'relation_detail' => '', 'custom_info' => '', 'private_notes' => $secret, 'automatic_updates_locked' => false,
                'baseline_affinity' => 18, 'baseline_type' => 'neutral',
            ];
            $key = [self::ACTIVE, 'relationships', (string) $source, (string) $target];
            $historyKey = [self::ACTIVE, 'relationships', (string) $source, 'history'];
            $lockKey = [self::ACTIVE, 'relationships', (string) $source, 'automatic-lock'];
            self::assertTrue($editor->updateRelationship('playthrough', $key, $fields + ['signals' => $authored, 'expected_revision' => 0])['changed']);

            $dao = new RelationshipBatchDAO($db);
            $first = $this->publishOffer($db, $source, $target, '20000000-0000-4000-8000-0000000000a1', 461, $secret, $this->signalProposal(2, 4, $promise));
            $pending = $editor->readRelationship('playthrough', $key)['item'];
            self::assertSame($authored, $pending['signals']);
            self::assertSame([$empty, $authored], [$pending['automatic_signals'], $pending['effective_signals']]);
            $pendingHistory = json_encode($editor->listRelationshipHistory('playthrough', $historyKey, []), JSON_THROW_ON_ERROR);
            self::assertStringNotContainsString($promise, $pendingHistory);
            self::assertStringNotContainsString($secret, $pendingHistory);
            $payload = json_decode((string) $db->fetchOne('SELECT state::text FROM core_relationship_checkpoint WHERE token = ?', [$first]), true);
            self::assertSame(['pairs', 'closedThrough'], array_keys($payload));
            $pairState = reset($payload['pairs']);
            $stateKeys = array_keys($pairState);
            sort($stateKeys);
            self::assertSame(
                ['affinityBaselineRevision', 'affinityDelta', 'typeBaselineRevision', 'typeOverride'],
                $stateKeys
            );
            self::assertStringNotContainsString($promise, json_encode($payload, JSON_THROW_ON_ERROR));

            $dao->expose(self::GRANT, $first);
            self::assertSame($first, $dao->promote($dao->lockSession(self::ACTIVE), $first)['applied_token']);
            $applied = $editor->readRelationship('playthrough', $key)['item'];
            self::assertSame($authored, $applied['signals']);
            self::assertSame([$promise, '', null, '', null], [
                $applied['automatic_signals']['last'], $applied['automatic_signals']['best'], $applied['automatic_signals']['best_delta'],
                $applied['automatic_signals']['worst'], $applied['automatic_signals']['worst_delta'],
            ]);
            self::assertSame([$manual, '', null], [
                $applied['effective_signals']['last'], $applied['effective_signals']['best'], $applied['effective_signals']['best_delta'],
            ]);
            $appliedPage = $editor->listRelationshipHistory('playthrough', $historyKey, []);
            self::assertSame($promise, $appliedPage['items'][0]['reason']);
            self::assertSame(
                ['id', 'kind', 'target_character_id', 'target_name', 'before_affinity', 'after_affinity', 'before_type', 'after_type', 'reason', 'game_time', 'created_at'],
                array_keys($appliedPage['items'][0])
            );
            self::assertStringNotContainsString($secret, json_encode([
                $applied['signals'], $applied['automatic_signals'], $applied['effective_signals'], $appliedPage,
            ], JSON_THROW_ON_ERROR));
            $listed = $editor->listRelationships('playthrough', [self::ACTIVE, 'relationships', (string) $source], []);
            self::assertSame($applied['automatic_signals'], $listed['items'][0]['automatic_signals']);
            self::assertSame($applied['effective_signals'], $listed['items'][0]['effective_signals']);

            $second = $this->publishOffer($db, $source, $target, '20000000-0000-4000-8000-0000000000a2', 462, $secret, $this->signalProposal(2, 10, $item));
            self::assertSame($promise, $editor->readRelationship('playthrough', $key)['item']['automatic_signals']['last']);
            self::assertStringNotContainsString($item, json_encode($editor->listRelationshipHistory('playthrough', $historyKey, []), JSON_THROW_ON_ERROR));
            $grant = (string) $db->fetchOne('SELECT grant_id FROM core_relationship_session WHERE playthrough_id = ?', [self::ACTIVE]);
            $dao->expose($grant, $second);
            (new ConfigManager())->set(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA, false);
            $adopted = RelationshipSession::load(
                self::ACTIVE,
                '20000000-0000-4000-8000-000000000041',
                RelationshipLoadRequest::decode(['version' => 1, 'state' => 'present', 'token' => $second], false, null)
            );
            self::assertSame($second, $adopted['token']);
            $best = $editor->readRelationship('playthrough', $key)['item']['automatic_signals'];
            self::assertSame([$item, $item, 10, '', null], [
                $best['last'], $best['best'], $best['best_delta'], $best['worst'], $best['worst_delta'],
            ]);

            $third = $this->publishOffer($db, $source, $target, '20000000-0000-4000-8000-0000000000a3', 463, $secret, $this->signalProposal(2, 10, $meal));
            $grant = (string) $db->fetchOne('SELECT grant_id FROM core_relationship_session WHERE playthrough_id = ?', [self::ACTIVE]);
            $dao = new RelationshipBatchDAO($db);
            $dao->expose($grant, $third);
            self::assertSame($third, $dao->promote($dao->lockSession(self::ACTIVE), $third)['applied_token']);
            $tied = $editor->readRelationship('playthrough', $key)['item']['automatic_signals'];
            self::assertSame([$meal, 10], [$tied['best'], $tied['best_delta']]);

            $fourth = $this->publishOffer($db, $source, $target, '20000000-0000-4000-8000-0000000000a4', 464, $secret, $this->signalProposal(-2, -10, $broke));
            $grant = (string) $db->fetchOne('SELECT grant_id FROM core_relationship_session WHERE playthrough_id = ?', [self::ACTIVE]);
            $dao->expose($grant, $fourth);
            self::assertSame($fourth, $dao->promote($dao->lockSession(self::ACTIVE), $fourth)['applied_token']);
            $worst = $editor->readRelationship('playthrough', $key)['item']['automatic_signals'];
            self::assertSame([$broke, $meal, 10, $broke, -10], [
                $worst['last'], $worst['best'], $worst['best_delta'], $worst['worst'], $worst['worst_delta'],
            ]);

            $older = RelationshipSession::load(
                self::ACTIVE,
                '20000000-0000-4000-8000-000000000042',
                RelationshipLoadRequest::decode(['version' => 1, 'state' => 'present', 'token' => $first], false, null)
            );
            self::assertSame($first, $older['token']);
            $branch = $editor->readRelationship('playthrough', $key)['item'];
            self::assertSame([$promise, '', null, '', null], [
                $branch['automatic_signals']['last'], $branch['automatic_signals']['best'], $branch['automatic_signals']['best_delta'],
                $branch['automatic_signals']['worst'], $branch['automatic_signals']['worst_delta'],
            ]);
            $branchText = json_encode([
                $branch['signals'], $branch['automatic_signals'], $branch['effective_signals'],
                $editor->listRelationshipHistory('playthrough', $historyKey, []),
            ], JSON_THROW_ON_ERROR);
            self::assertStringNotContainsString($item, $branchText);
            self::assertStringNotContainsString($meal, $branchText);
            self::assertStringNotContainsString($broke, $branchText);
            self::assertStringNotContainsString($secret, $branchText);

            self::assertTrue($editor->removeRelationship('playthrough', $key, ['expected_revision' => 1])['changed']);
            $removed = $editor->readRelationship('playthrough', $key)['item'];
            self::assertTrue($removed['removed']);
            self::assertSame([$empty, $empty], [$removed['signals'], $removed['automatic_signals']]);
            self::assertSame($empty, $removed['effective_signals']);

            self::assertTrue($editor->updateRelationship('playthrough', $key, $fields + ['signals' => $authored, 'expected_revision' => 2])['changed']);
            $revived = $editor->readRelationship('playthrough', $key)['item'];
            self::assertSame($empty, $revived['automatic_signals']);
            self::assertSame($manual, $revived['effective_signals']['last']);
            self::assertStringNotContainsString($promise, json_encode($revived, JSON_THROW_ON_ERROR));

            $fifth = $this->publishOffer($db, $source, $target, '20000000-0000-4000-8000-0000000000a5', 465, $secret, $this->signalProposal(2, 12, $gate));
            $grant = (string) $db->fetchOne('SELECT grant_id FROM core_relationship_session WHERE playthrough_id = ?', [self::ACTIVE]);
            $dao = new RelationshipBatchDAO($db);
            $dao->expose($grant, $fifth);
            self::assertSame($fifth, $dao->promote($dao->lockSession(self::ACTIVE), $fifth)['applied_token']);
            $later = $editor->readRelationship('playthrough', $key)['item']['automatic_signals'];
            self::assertSame([$gate, $gate, 12, '', null], [
                $later['last'], $later['best'], $later['best_delta'], $later['worst'], $later['worst_delta'],
            ]);

            $moved = $editor->retargetRelationship('playthrough', $key, ['target_character_id' => $destination, 'expected_revision' => 3]);
            self::assertSame($authored, $moved['item']['signals']);
            $movedRead = $editor->readRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $source, (string) $destination])['item'];
            self::assertSame($empty, $movedRead['automatic_signals']);
            self::assertSame($manual, $movedRead['effective_signals']['last']);
            $old = $editor->readRelationship('playthrough', $key)['item'];
            self::assertTrue($old['removed']);
            self::assertSame($empty, $old['automatic_signals']);
            self::assertStringNotContainsString($gate, json_encode($movedRead, JSON_THROW_ON_ERROR));

            $destinationKey = [self::ACTIVE, 'relationships', (string) $source, (string) $destination];
            self::assertTrue($editor->updateRelationship('playthrough', $destinationKey, [
                'automatic_updates_locked' => true,
            ] + $fields + ['signals' => $authored, 'expected_revision' => 1])['changed']);
            self::assertNull($this->publishOffer($db, $source, $destination, '20000000-0000-4000-8000-0000000000a6', 466, $secret, $this->signalProposal(2, 12, 'Source held the door.'), false));
            self::assertSame($empty, $editor->readRelationship('playthrough', $destinationKey)['item']['automatic_signals']);

            self::assertTrue($editor->updateRelationship('playthrough', $destinationKey, $fields + ['signals' => $authored, 'expected_revision' => 2])['changed']);
            self::assertTrue($editor->updateRelationshipAutomaticLock('playthrough', $lockKey, ['locked' => true, 'expected_revision' => 0])['changed']);
            self::assertNull($this->publishOffer($db, $source, $destination, '20000000-0000-4000-8000-0000000000a7', 467, $secret, $this->signalProposal(2, 12, 'Source opened the gate.'), false));
            $locked = $editor->readRelationship('playthrough', $destinationKey)['item'];
            self::assertSame($authored, $locked['signals']);
            self::assertSame($empty, $locked['automatic_signals']);
            self::assertStringNotContainsString($secret, json_encode([
                $locked['signals'], $locked['automatic_signals'], $locked['effective_signals'],
            ], JSON_THROW_ON_ERROR));
        } finally {
            $schema->drop();
        }
    }

    /** Builds one bounded change whose sentence and significance can be stored. */
    private function signalProposal(int $delta, int $significance, string $reason): string
    {
        return json_encode([
            'decision' => 'change',
            'delta' => $delta,
            'significance' => $significance,
            'reason' => $reason,
        ], JSON_THROW_ON_ERROR);
    }

    /**
     * Publishes one candidate from the current applied checkpoint and returns its token.
     *
     * The offer stays unexposed. The dialogue text is the secret the history read must not return.
     * A locked source or pair returns null when $requireOffer is false and leaves no checkpoint.
     */
    private function publishOffer(
        Connection $db,
        int $source,
        int $target,
        string $exchange,
        int $gamets,
        string $secret,
        ?string $proposalJson = null,
        bool $requireOffer = true,
    ): ?string {
        $messageId = 3000 + $gamets;
        $grant = $db->fetchOne('SELECT grant_id FROM core_relationship_session WHERE playthrough_id = ?', [self::ACTIVE]);
        self::assertIsString($grant);
        $markers = $db->fetchAssociative(
            'SELECT affinity_baseline_revision, type_baseline_revision FROM core_relationship_config '
            . 'WHERE playthrough_id = ? AND source_character_id = ? AND target_character_id = ?',
            [self::ACTIVE, $source, $target]
        );
        $event = ContextEvent::record(
            self::ACTIVE,
            'dialogue',
            $gamets,
            0,
            'spoken',
            [
                ['role' => 'speaker', 'character_id' => $target],
                ['role' => 'listener', 'character_id' => $source],
            ],
            null,
            [],
            ['text' => $secret],
            ['message_id' => $messageId, 'speech_confirmation' => 'confirmed', 'reason' => 'played'],
            'req-' . $messageId,
            null,
            new DateTimeImmutable('2026-11-27 12:00:00 UTC')
        );
        $decoy = ContextEvent::record(
            self::OTHER,
            'dialogue',
            99999,
            0,
            'spoken',
            [],
            null,
            [],
            ['text' => $secret],
            [],
            null,
            null,
            new DateTimeImmutable('2026-11-27 12:00:00 UTC')
        );
        $origin = json_encode([
            'version' => 1,
            'source_character_id' => $source,
            'target_kind' => 'npc',
            'target_character_id' => $target,
            'message_ids' => [$messageId],
            'input_event_id' => null,
            'input_text_sha256' => null,
            'affinity_baseline_revision' => $markers === false ? 0 : (int) $markers['affinity_baseline_revision'],
            'type_baseline_revision' => $markers === false ? 0 : (int) $markers['type_baseline_revision'],
            'request_id' => 'req-' . $messageId,
            'chain_id' => null,
            'note' => $secret,
        ], JSON_THROW_ON_ERROR);
        $db->executeStatement(
            'INSERT INTO core_relationship_output_proof (grant_id, message_id, exchange_id, event_id, speaker_side, text_sha256, origin) '
            . 'VALUES (:grant, :message, :exchange, :event, :side, :hash, CAST(:origin AS jsonb))',
            [
                'grant' => $grant,
                'message' => $messageId,
                'exchange' => $exchange,
                'event' => (int) $event->getId(),
                'side' => 'target',
                'hash' => hash('sha256', $secret),
                'origin' => $origin,
            ],
            ['message' => ParameterType::INTEGER, 'event' => ParameterType::INTEGER]
        );
        $db->executeStatement(
            'INSERT INTO core_relationship_batch (grant_id, exchange_id) VALUES (?, ?)',
            [$grant, $exchange]
        );
        $claimed = RelationshipWorkState::claim();
        if ($claimed === null) {
            self::assertFalse($requireOffer);
            return null;
        }
        self::assertTrue(RelationshipWorkState::finish(
            $claimed['claim'],
            $claimed['connector'],
            $claimed['witness'],
            RelationshipProposal::fromJson($proposalJson ?? '{"decision":"change","delta":2,"type":"grateful"}')
        ));
        $token = $db->fetchOne('SELECT offered_token FROM core_relationship_session');
        self::assertNotSame((int) $decoy->getId(), (int) $event->getId());
        if (!is_string($token)) {
            self::assertFalse($requireOffer);
            return null;
        }

        return $token;
    }

    /**
     * Counts stored history rows for one source in the active playthrough.
     */
    private function historyCount(Connection $db, int $source): int
    {
        return (int) $db->fetchOne(
            'SELECT COUNT(*) FROM core_relationship_change WHERE playthrough_id = ? AND source_character_id = ?',
            [self::ACTIVE, $source]
        );
    }

    /**
     * Counts automatic rows, which are the only rows tied to a checkpoint.
     */
    private function automaticCount(Connection $db, int $source): int
    {
        return (int) $db->fetchOne(
            'SELECT COUNT(*) FROM core_relationship_change WHERE playthrough_id = ? AND source_character_id = ? AND checkpoint_token IS NOT NULL',
            [self::ACTIVE, $source]
        );
    }
}
