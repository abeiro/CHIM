<?php

/**
 * Checks the read-only mappings of the relationship and narrator tables and the renamed core_server table.
 *
 * The rows are written by the existing DAO SQL; the mappings must read them
 * back exactly, never write them, and leave the cascades of the real
 * migrations in place.
 */
declare(strict_types=1);

namespace Chevo\Tests\SaveState;

use Chevo\Core\DbManager\Dao\RelationshipBatchDAO;
use Chevo\Core\DbManager\Dao\RelationshipCheckpointDAO;
use Chevo\Core\DbManager\Database;
use Chevo\Core\DbManager\Editor\EntityEditor;
use Chevo\Core\Entities\Relationships\RelationshipCheckpoint;
use Chevo\Core\Entities\Relationships\RelationshipLoadRequest;
use Chevo\Core\Entities\Relationships\RelationshipPair;
use Chevo\Core\Entities\System\NarratorBranches;
use Chevo\Core\Entities\System\RelationshipSession;
use Chevo\Core\Entities\System\Server;
use Chevo\Managers\ConfigManager\ConfigManager;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use Doctrine\ORM\Mapping\ClassMetadata;
use PHPUnit\Framework\TestCase;

final class CoreEntityMappingTest extends TestCase
{
    private const PLAYTHROUGH = '00000000-0000-4000-8000-000000000001';

    private ?PostgresTestSchema $schema = null;

    /**
     * Creates fresh tables in a temporary PostgreSQL schema, or skips when PostgreSQL is unavailable.
     */
    protected function setUp(): void
    {
        $this->schema = PostgresTestSchema::create();
        if ($this->schema === null) {
            $this->markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        $this->schema->connection->executeStatement(
            'INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (?, TRUE, NOW(), NOW())',
            [self::PLAYTHROUGH]
        );
    }

    /**
     * Drops the temporary schema.
     */
    protected function tearDown(): void
    {
        $this->schema?->drop();
    }

    /**
     * The Boolean singleton and composite keys hydrate as stored, flush writes nothing, and revoking still cascades.
     */
    public function testRelationshipAndNarratorRowsAreReadOnlyMappings(): void
    {
        $db = $this->schema->connection;
        $entityManager = Database::getEntityManager();
        $grant = RelationshipSession::load(self::PLAYTHROUGH, '00000000-0000-4000-8000-000000000002', RelationshipLoadRequest::decode(['version' => 1, 'state' => 'missing']))['grant'];
        $exchange = '00000000-0000-4000-8000-000000000003';
        $db->executeStatement("INSERT INTO core_relationship_output_proof (grant_id, message_id, exchange_id, event_id, speaker_side, text_sha256, origin) VALUES (?, 1, ?, 1, 'source', ?, '{\"a\": [1, null]}')", [$grant, $exchange, str_repeat('a', 64)]);
        $db->executeStatement('INSERT INTO core_relationship_batch (grant_id, exchange_id) VALUES (?, ?)', [$grant, $exchange]);
        $db->executeStatement("INSERT INTO core_relationship_checkpoint (token, playthrough_id, version, state) VALUES (?, ?, 1, '{}')", [$exchange, self::PLAYTHROUGH]);
        $narrator = NarratorBranches::open(self::PLAYTHROUGH);
        self::assertTrue($narrator->claimGeneration($exchange));
        self::assertFalse($narrator->claimGeneration($exchange));

        $session = $this->metadata('core_relationship_session');
        $row = $entityManager->find($session->getName(), true);
        self::assertTrue($session->isReadOnly);
        self::assertSame($row, $entityManager->find($session->getName(), ['singleton' => true]));
        self::assertSame($grant, $session->getFieldValue($row, 'grantId'));
        $proof = $this->metadata('core_relationship_output_proof');
        $stored = $entityManager->find($proof->getName(), ['grantId' => $grant, 'messageId' => 1]);
        self::assertSame(['a' => [1, null]], $proof->getFieldValue($stored, 'origin'));
        $generation = $this->metadata('core_narrator_generation');
        self::assertNotNull($entityManager->find($generation->getName(), ['playthroughId' => self::PLAYTHROUGH, 'operationId' => $exchange]));

        $session->setFieldValue($row, 'offeredExposed', true);
        $entityManager->flush();
        self::assertFalse((bool) $db->fetchOne('SELECT offered_exposed FROM core_relationship_session'));

        // A new session revokes the grant: its proofs and batches go with it, issued checkpoints stay.
        RelationshipSession::load(self::PLAYTHROUGH, '00000000-0000-4000-8000-000000000004', null);
        self::assertSame([0, 0, 0, 1], array_map(static fn (string $table): int => (int) $db->fetchOne("SELECT COUNT(*) FROM {$table}"), [
            'core_relationship_session', 'core_relationship_output_proof', 'core_relationship_batch', 'core_relationship_checkpoint',
        ]));
    }

    /**
     * The retained pointer follows normal loads and promotion; only an opted-in marked load substitutes it, once per session.
     */
    public function testRetainedRelationshipCheckpointIsUsedOnlyForOptedInMarkedLoads(): void
    {
        $db = $this->schema->connection;
        [$older, $newer, $offer] = ['00000000-0000-4000-8000-0000000000a1', '00000000-0000-4000-8000-0000000000a2', '00000000-0000-4000-8000-0000000000a3'];
        foreach ([$older, $newer, $offer] as $token) {
            $db->executeStatement("INSERT INTO core_relationship_checkpoint (token, playthrough_id, version, state) VALUES (?, ?, 1, '{\"pairs\": {}, \"closedThrough\": 0}')", [$token, self::PLAYTHROUGH]);
        }
        $present = static fn (string $token): array => ['version' => 1, 'state' => 'present', 'token' => $token];
        $load = static fn (string $session, array $checkpoint, bool $marker = true): ?array => RelationshipSession::load(
            self::PLAYTHROUGH, "00000000-0000-4000-8000-00000000000{$session}", RelationshipLoadRequest::decode($checkpoint, $marker, $marker ?: null)
        );
        $pointer = static fn (): ?string => $db->fetchOne('SELECT relationship_retained_token FROM core_playthrough');

        // Off: a marked load answers the saved token only, and moves the pointer to it.
        self::assertArrayNotHasKey('retained_token', $load('5', $present($newer)));
        self::assertSame($newer, $pointer());
        (new ConfigManager())->set(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA, true);

        // On: an older marked load keeps its saved token and is told the retained one; a retry repeats it exactly.
        $first = $load('6', $present($older));
        self::assertSame([$older, $newer], [$first['token'], $first['retained_token']]);
        self::assertSame($newer, $db->fetchOne('SELECT applied_token FROM core_relationship_session'));
        self::assertSame($first, $load('6', $present($older)));
        self::assertSame('session_checkpoint_mismatch', $load('6', $present($older), false)['reason']);
        // Unmarked and invalid-marker loads change nothing about the pointer; a marked missing save is substituted.
        self::assertSame(['version', 'playthrough_id', 'session_id', 'token', 'grant'], array_keys($load('7', $present($older), false)));
        self::assertSame('unqualified_checkpoint', RelationshipSession::load(self::PLAYTHROUGH, '00000000-0000-4000-8000-000000000008', RelationshipLoadRequest::decode($present($older), true, false))['reason']);
        self::assertSame($newer, $load('9', ['version' => 1, 'state' => 'missing'])['retained_token']);

        // A save made after talking carries the exposed offer of the retained parent: that newer token is honored.
        $db->executeStatement('UPDATE core_relationship_session SET offered_token = ?, offered_exposed = TRUE', [$offer]);
        self::assertArrayNotHasKey('retained_token', $load('5', $present($offer)));
        self::assertSame($offer, $pointer());

        // Promotion moves the pointer; with the setting off a normal load back to a missing save clears it.
        $db->executeStatement('UPDATE core_relationship_session SET offered_token = ?, offered_exchange = ?, offered_exposed = TRUE', [$older, $offer]);
        $dao = new RelationshipBatchDAO($db);
        self::assertSame($older, $dao->promote($dao->lockSession(self::PLAYTHROUGH), $older)['applied_token']);
        self::assertSame($older, $pointer());
        (new ConfigManager())->set(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA, false);
        self::assertNull($load('6', ['version' => 1, 'state' => 'missing'])['token']);
        self::assertNull($pointer());
    }

    /** The history follows the selected save branch and never turns a restore into a new change. */
    public function testRelationshipHistoryFollowsAppliedCheckpoint(): void
    {
        $db = $this->schema->connection;
        $checkpoints = new RelationshipCheckpointDAO($db);
        $checkpoint = new RelationshipCheckpoint([], 0);
        [$legacy, $older, $newer, $fork] = array_map(
            static fn (int $suffix): string => sprintf('00000000-0000-4000-8000-%012d', $suffix),
            [100, 101, 102, 103]
        );
        $pair = new RelationshipPair(4, 'player', null);
        $addChange = static function (string $token, string $parent, int $before, int $after) use (
            $checkpoints, $checkpoint, $pair
        ): void {
            self::assertSame('inserted', $checkpoints->store(self::PLAYTHROUGH, $token, $checkpoint, $parent));
            $checkpoints->recordChange(
                $token, $parent, $pair, ['affinity' => $before, 'type' => 'neutral'],
                ['affinity' => $after, 'type' => 'neutral']
            );
        };
        $load = static fn (int $sequence, ?string $token): ?array => RelationshipSession::load(
            self::PLAYTHROUGH,
            sprintf('00000000-0000-4000-8000-%012d', $sequence),
            RelationshipLoadRequest::decode(
                $token === null ? ['version' => 1, 'state' => 'missing']
                    : ['version' => 1, 'state' => 'present', 'token' => $token],
                true,
                true
            )
        );
        $history = static fn (): array => array_column(RelationshipSession::currentHistory()['items'], 'after_affinity');
        self::assertSame('no_active_load', RelationshipSession::currentHistory()['status']);
        self::assertSame('inserted', $checkpoints->store(self::PLAYTHROUGH, $legacy, $checkpoint));
        $addChange($older, $legacy, 1, 3);
        $addChange($newer, $older, 3, 5);
        $addChange($fork, $older, 3, 2);

        $load(1, $older);
        self::assertSame([3], $history());
        self::assertSame('earlier_unrecorded', RelationshipSession::currentHistory()['history_end']);

        // Staging an offer leaves the applied history alone until the native echo.
        $db->executeStatement(
            'UPDATE core_relationship_session SET offered_token = ?, offered_exchange = ?, offered_exposed = TRUE',
            [$newer, $newer]
        );
        self::assertSame([3], $history());
        $batch = new RelationshipBatchDAO($db);
        $batch->promote($batch->lockSession(self::PLAYTHROUGH), $newer);
        self::assertSame([5, 3], $history());
        $item = RelationshipSession::currentHistory()['items'][0];
        self::assertSame(['dialogue_evaluation', 4, 'player', null, 3, 5], [
            $item['source'], $item['source_character_id'], $item['target_kind'], $item['target_character_id'],
            $item['before_affinity'], $item['after_affinity'],
        ]);

        (new ConfigManager())->set(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA, true);
        self::assertSame($newer, $load(2, $older)['retained_token']);
        self::assertSame([5, 3], $history());
        (new ConfigManager())->set(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA, false);
        $load(3, $older);
        self::assertSame([3], $history());
        $load(4, $fork);
        self::assertSame([2, 3], $history());
        $load(5, null);
        self::assertSame([], $history());
        self::assertSame('start', RelationshipSession::currentHistory()['history_end']);
        self::assertSame(3, (int) $db->fetchOne('SELECT COUNT(*) FROM core_relationship_checkpoint_change'));

        $db->executeStatement('DELETE FROM core_playthrough WHERE playthrough_id = ?', [self::PLAYTHROUGH]);
        self::assertSame(0, (int) $db->fetchOne('SELECT COUNT(*) FROM core_relationship_checkpoint_change'));
    }

    /**
     * The recorded status read and the status save both use the renamed core_server table.
     */
    public function testRecordedServerStatusUsesCoreServer(): void
    {
        self::assertSame('core_server', $this->metadata('core_server')->getTableName());
        self::assertFalse((new EntityEditor(Database::getEntityManager()))->recordedServerStatus()['available']);
        Server::saveStatusCheck('ok', 'Version20261115090000', ['checks' => []]);

        $status = (new EntityEditor(Database::getEntityManager()))->recordedServerStatus();
        self::assertTrue($status['available']);
        self::assertSame('ok', $status['server']['status']);
        self::assertSame((int) $this->schema->connection->fetchOne('SELECT MIN(id) FROM core_server'), $status['server']['id']);
    }

    /**
     * Returns the mapping of a table without naming its Abstract class in test code.
     */
    private function metadata(string $table): ClassMetadata
    {
        foreach (Database::getEntityManager()->getMetadataFactory()->getAllMetadata() as $metadata) {
            if ($metadata->getTableName() === $table) {
                return $metadata;
            }
        }
        self::fail("No mapping for {$table}.");
    }
}
