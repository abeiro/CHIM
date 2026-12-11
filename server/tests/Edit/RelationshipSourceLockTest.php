<?php

/**
 * Checks the outgoing automatic-update lock for one source NPC in one playthrough.
 *
 * Pair locks, manual relationship text and other scopes stay independent. A
 * claimed evaluation cannot publish after the lock revision changes, and a
 * locked source is not charged for a model call.
 */
declare(strict_types=1);

namespace Chevo\Tests\Edit;

use Chevo\Core\DbManager\Database;
use Chevo\Core\DbManager\Editor\EditError;
use Chevo\Core\DbManager\Editor\EntityEditor;
use Chevo\Core\Entities\Relationships\RelationshipProposal;
use Chevo\Core\Entities\System\ContextEvent;
use Chevo\Core\Entities\System\RelationshipConfig;
use Chevo\Core\Entities\System\RelationshipWorkState;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use DateTimeImmutable;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\DriverManager;
use Doctrine\DBAL\ParameterType;
use PHPUnit\Framework\TestCase;

final class RelationshipSourceLockTest extends TestCase
{
    private const ACTIVE = '0f8e6b9a-2c41-4d1e-9b7a-5c3d2e1f0a9b';
    private const OTHER = '1a2b3c4d-5e6f-4a1b-8c2d-3e4f5a6b7c8d';
    private const SESSION = '20000000-0000-4000-8000-000000000001';
    private const GRANT = '20000000-0000-4000-8000-000000000002';

    /**
     * Locks one outgoing scope, refuses a stale write, and keeps other scopes and manual pair edits.
     *
     * Work captured before a lock or an unlock does not publish. A locked source
     * is left queued with no attempt charged, while another source in the same
     * playthrough can still be claimed.
     */
    public function testSourceAutomaticLockOnPostgres(): void
    {
        $schema = PostgresTestSchema::create();
        if ($schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        $holder = null;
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
            $otherSource = $npc('Camilla');
            $otherTarget = $npc('Sven');
            $db->executeStatement(
                'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, CAST(:value AS jsonb), NOW())',
                ['key' => 'relationship.evaluation.connector_id', 'value' => '7']
            );
            $db->executeStatement(
                'INSERT INTO core_relationship_session (playthrough_id, session_id, grant_id, offered_exposed, retention_requested) '
                . 'VALUES (:playthrough, :session, :grant, FALSE, FALSE)',
                ['playthrough' => self::ACTIVE, 'session' => self::SESSION, 'grant' => self::GRANT]
            );

            $manual = [
                'relation_detail' => 'Knows the road',
                'custom_info' => 'kept-context',
                'private_notes' => 'PRIVATE-NOTE-LOCK',
                'automatic_updates_locked' => false,
                'baseline_affinity' => -3,
                'baseline_type' => 'neutral',
            ];
            $pairKey = [self::ACTIVE, 'relationships', (string) $source, (string) $target];
            $lockKey = [self::ACTIVE, 'relationships', (string) $source, 'automatic-lock'];
            $saved = $editor->updateRelationship('playthrough', $pairKey, $manual + ['expected_revision' => 0]);
            self::assertTrue($saved['changed']);
            self::assertSame(1, $saved['item']['affinity_baseline_revision']);
            self::assertSame(0, $saved['item']['type_baseline_revision']);
            $otherSaved = $editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, (string) $otherTarget], [
                'relation_detail' => 'Other source',
                'custom_info' => '',
                'private_notes' => 'OTHER-NOTE',
                'automatic_updates_locked' => true,
                'baseline_affinity' => 4,
                'baseline_type' => 'neutral',
                'expected_revision' => 0,
            ]);
            self::assertTrue($otherSaved['changed']);
            // The other source's pair lock would make its own proof ineligible, so the claimable other-source pair is unlocked.
            $editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, (string) $otherTarget], [
                'relation_detail' => 'Other source',
                'custom_info' => '',
                'private_notes' => 'OTHER-NOTE',
                'automatic_updates_locked' => false,
                'baseline_affinity' => 4,
                'baseline_type' => 'neutral',
                'expected_revision' => 1,
            ]);
            $elsewhere = $editor->updateRelationship('playthrough', [self::OTHER, 'relationships', (string) $source, (string) $target], $manual + ['expected_revision' => 0]);
            self::assertTrue($elsewhere['changed']);
            $incoming = $editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $target, (string) $source], array_replace($manual, [
                'relation_detail' => 'Incoming',
                'expected_revision' => 0,
            ]));
            self::assertTrue($incoming['changed']);

            $described = $editor->describe('playthrough')['relationships']['automatic_lock'];
            self::assertSame('automatic-lock', $described['path']);
            self::assertSame('relationship-automatic-lock', $described['marker']);
            self::assertNull(EntityEditor::relationshipAutomaticLockRefusal([], 'GET'));
            self::assertSame('invalid_origin', EntityEditor::relationshipAutomaticLockRefusal([
                'HTTP_X_CHEVO_REQUEST' => 'npc-relationships',
                'CONTENT_TYPE' => 'application/json',
                'HTTP_HOST' => 'localhost',
                'HTTP_ORIGIN' => 'http://localhost',
            ], 'PUT'));
            self::assertNull(EntityEditor::relationshipAutomaticLockRefusal([
                'HTTP_X_CHEVO_REQUEST' => 'relationship-automatic-lock',
                'CONTENT_TYPE' => 'application/json',
                'HTTP_HOST' => 'localhost',
                'HTTP_ORIGIN' => 'http://localhost',
            ], 'PUT'));

            $read = $editor->readRelationshipAutomaticLock('playthrough', $lockKey);
            self::assertSame([false, 0, false], [$read['locked'], $read['revision'], $read['stored']]);
            self::assertStringContainsString('locked', $this->assertEditError(400, fn () => $editor->updateRelationshipAutomaticLock(
                'playthrough',
                $lockKey,
                ['locked' => 1, 'expected_revision' => 0]
            )));

            $firstExchange = '20000000-0000-4000-8000-0000000000a1';
            $this->seedExchange($db, $source, $target, $firstExchange, 101, 1, 0);
            $claimed = RelationshipWorkState::claim();
            self::assertNotNull($claimed);
            self::assertNotSame('', $claimed['lines'][0]['text'] ?? '');
            self::assertSame(['locked' => false, 'revision' => 0], $claimed['witness']['automatic_lock']);
            self::assertSame(1, $this->attempts($db, $firstExchange));

            $locked = $editor->updateRelationshipAutomaticLock('playthrough', $lockKey, ['locked' => true, 'expected_revision' => 0]);
            self::assertTrue($locked['changed']);
            self::assertSame([true, 1, true], [$locked['locked'], $locked['revision'], $locked['stored']]);
            $same = $editor->updateRelationshipAutomaticLock('playthrough', $lockKey, ['locked' => true, 'expected_revision' => 1]);
            self::assertFalse($same['changed']);
            self::assertSame(1, $same['revision']);
            self::assertStringStartsWith('stale_revision', $this->assertEditError(409, fn () => $editor->updateRelationshipAutomaticLock(
                'playthrough',
                $lockKey,
                ['locked' => false, 'expected_revision' => 0]
            )));
            self::assertTrue($editor->readRelationshipAutomaticLock('playthrough', $lockKey)['locked']);
            self::assertFalse(RelationshipWorkState::finish(
                $claimed['claim'],
                $claimed['connector'],
                $claimed['witness'],
                RelationshipProposal::fromJson('{"decision":"change","delta":2}')
            ));
            self::assertSame(0, $this->checkpoints($db));
            self::assertSame(0, $this->batches($db, $firstExchange));

            $edited = $editor->updateRelationship('playthrough', $pairKey, array_replace($manual, [
                'relation_detail' => 'Manual while locked',
                'expected_revision' => 1,
            ]));
            self::assertTrue($edited['changed']);
            self::assertFalse($edited['item']['automatic_updates_locked']);
            self::assertSame('PRIVATE-NOTE-LOCK', $edited['item']['private_notes']);

            $queuedExchange = '20000000-0000-4000-8000-0000000000a2';
            $otherExchange = '20000000-0000-4000-8000-0000000000b1';
            $this->seedExchange($db, $source, $target, $queuedExchange, 102, 1, 0);
            self::assertSame(0, RelationshipWorkState::pendingUnits());
            $this->seedExchange($db, $otherSource, $otherTarget, $otherExchange, 103, 1, 0);
            $otherClaim = RelationshipWorkState::claim();
            self::assertNotNull($otherClaim);
            self::assertSame($otherExchange, $otherClaim['witness']['exchange']);
            self::assertSame(0, $this->attempts($db, $queuedExchange));
            self::assertSame(1, $this->attempts($db, $otherExchange));
            $otherLock = $editor->readRelationshipAutomaticLock('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, 'automatic-lock']);
            self::assertSame([false, 0, false], [$otherLock['locked'], $otherLock['revision'], $otherLock['stored']]);
            $otherPlaythrough = $editor->readRelationshipAutomaticLock('playthrough', [self::OTHER, 'relationships', (string) $source, 'automatic-lock']);
            self::assertSame([false, 0, false], [$otherPlaythrough['locked'], $otherPlaythrough['revision'], $otherPlaythrough['stored']]);
            $incomingLock = $editor->readRelationshipAutomaticLock('playthrough', [self::ACTIVE, 'relationships', (string) $target, 'automatic-lock']);
            self::assertFalse($incomingLock['locked']);
            $editor->updateRelationshipAutomaticLock('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, 'automatic-lock'], [
                'locked' => true,
                'expected_revision' => 0,
            ]);
            self::assertFalse(RelationshipWorkState::finish(
                $otherClaim['claim'],
                $otherClaim['connector'],
                $otherClaim['witness'],
                RelationshipProposal::fromJson('{"decision":"change","delta":2}')
            ));
            self::assertSame(0, $this->checkpoints($db));
            self::assertSame('Other source', $editor->readRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, (string) $otherTarget])['item']['relation_detail']);

            $holder = DriverManager::getConnection($db->getParams());
            $holder->executeStatement('SET search_path TO ' . $db->fetchOne('SHOW search_path'));
            $holder->beginTransaction();
            $holder->executeStatement(
                'SELECT 1 FROM core_relationship_config WHERE playthrough_id = ? AND source_character_id = ? AND target_character_id = ? FOR NO KEY UPDATE',
                [self::ACTIVE, $source, $target]
            );
            $db->executeStatement("SET lock_timeout = '2s'");
            $unlocked = $editor->updateRelationshipAutomaticLock('playthrough', $lockKey, ['locked' => false, 'expected_revision' => 1]);
            $db->executeStatement('SET lock_timeout = 0');
            $holder->rollBack();
            self::assertTrue($unlocked['changed']);
            self::assertSame([false, 2, true], [$unlocked['locked'], $unlocked['revision'], $unlocked['stored']]);
            self::assertSame('Manual while locked', $editor->readRelationship('playthrough', $pairKey)['item']['relation_detail']);

            $reclaimed = RelationshipWorkState::claim();
            self::assertNotNull($reclaimed);
            self::assertSame($queuedExchange, $reclaimed['witness']['exchange']);
            self::assertSame(['locked' => false, 'revision' => 2], $reclaimed['witness']['automatic_lock']);
            $relocked = $editor->updateRelationshipAutomaticLock('playthrough', $lockKey, ['locked' => true, 'expected_revision' => 2]);
            $opened = $editor->updateRelationshipAutomaticLock('playthrough', $lockKey, ['locked' => false, 'expected_revision' => 3]);
            self::assertSame(3, $relocked['revision']);
            self::assertSame(4, $opened['revision']);
            self::assertFalse($opened['locked']);
            self::assertFalse(RelationshipWorkState::finish(
                $reclaimed['claim'],
                $reclaimed['connector'],
                $reclaimed['witness'],
                RelationshipProposal::fromJson('{"decision":"change","delta":2}')
            ));
            self::assertSame(0, $this->checkpoints($db));

            $freshExchange = '20000000-0000-4000-8000-0000000000a3';
            $this->seedExchange($db, $source, $target, $freshExchange, 104, 1, 0);
            $fresh = RelationshipWorkState::claim();
            self::assertNotNull($fresh);
            self::assertSame($freshExchange, $fresh['witness']['exchange']);
            self::assertSame(4, $fresh['witness']['automatic_lock']['revision']);
            self::assertFalse($fresh['witness']['automatic_lock']['locked']);
            self::assertTrue(RelationshipWorkState::finish(
                $fresh['claim'],
                $fresh['connector'],
                $fresh['witness'],
                RelationshipProposal::fromJson('{"decision":"change","delta":2}')
            ));
            self::assertSame(1, $this->checkpoints($db));

            $kept = $editor->readRelationship('playthrough', $pairKey)['item'];
            self::assertSame('Manual while locked', $kept['relation_detail']);
            self::assertSame('PRIVATE-NOTE-LOCK', $kept['private_notes']);
            self::assertSame(-3, $kept['baseline_affinity']);
            self::assertFalse($kept['automatic_updates_locked']);
            self::assertSame('Other source', $editor->readRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, (string) $otherTarget])['item']['relation_detail']);
            self::assertSame('OTHER-NOTE', $editor->readRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $otherSource, (string) $otherTarget])['item']['private_notes']);
            self::assertSame('Knows the road', $editor->readRelationship('playthrough', [self::OTHER, 'relationships', (string) $source, (string) $target])['item']['relation_detail']);
            self::assertSame('Incoming', $editor->readRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $target, (string) $source])['item']['relation_detail']);
            self::assertSame(1, (int) $db->fetchOne(
                'SELECT COUNT(*) FROM core_relationship_source_lock WHERE playthrough_id = ? AND source_character_id = ? AND locked = TRUE AND revision = 1',
                [self::ACTIVE, $otherSource],
                ['source' => ParameterType::INTEGER]
            ));
            self::assertSame(0, (int) $db->fetchOne(
                'SELECT COUNT(*) FROM core_relationship_source_lock WHERE playthrough_id = ?',
                [self::OTHER]
            ));
            $otherOutgoing = [self::ACTIVE, 'relationships', (string) $otherSource];
            self::assertSame(1, $editor->clearOutgoingRelationships('playthrough', $otherOutgoing, ['confirm' => true], [])['removed_count']);
            $afterClear = $editor->readRelationshipAutomaticLock('playthrough', [...$otherOutgoing, 'automatic-lock']);
            self::assertSame([true, 1], [$afterClear['locked'], $afterClear['revision']]);
            self::assertStringStartsWith('not_found', $this->assertEditError(404, fn () => $editor->readRelationshipAutomaticLock(
                'playthrough',
                ['aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa', 'relationships', (string) $source, 'automatic-lock']
            )));
        } finally {
            if ($holder instanceof Connection && $holder->isTransactionActive()) {
                $holder->rollBack();
            }
            $holder?->close();
            $schema->drop();
        }
    }

    /**
     * Stores one target-spoken proof whose baseline markers match the authored pair.
     */
    private function seedExchange(Connection $db, int $source, int $target, string $exchange, int $messageId, int $affinityRevision, int $typeRevision): void
    {
        $text = 'The road is clear.';
        $event = ContextEvent::record(
            self::ACTIVE,
            'dialogue',
            $messageId,
            0,
            'spoken',
            [
                ['role' => 'speaker', 'character_id' => $target],
                ['role' => 'listener', 'character_id' => $source],
            ],
            null,
            [],
            ['text' => $text],
            ['message_id' => $messageId, 'speech_confirmation' => 'confirmed', 'reason' => 'played'],
            'req-' . $messageId,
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
            'affinity_baseline_revision' => $affinityRevision,
            'type_baseline_revision' => $typeRevision,
            'request_id' => 'req-' . $messageId,
            'chain_id' => null,
        ], JSON_THROW_ON_ERROR);
        $db->executeStatement(
            'INSERT INTO core_relationship_output_proof (grant_id, message_id, exchange_id, event_id, speaker_side, text_sha256, origin) '
            . 'VALUES (:grant, :message, :exchange, :event, :side, :hash, CAST(:origin AS jsonb))',
            [
                'grant' => self::GRANT,
                'message' => $messageId,
                'exchange' => $exchange,
                'event' => (int) $event->getId(),
                'side' => 'target',
                'hash' => hash('sha256', $text),
                'origin' => $origin,
            ],
            ['message' => ParameterType::INTEGER, 'event' => ParameterType::INTEGER]
        );
        $db->executeStatement(
            'INSERT INTO core_relationship_batch (grant_id, exchange_id) VALUES (?, ?)',
            [self::GRANT, $exchange]
        );
    }

    /** Counts charged attempts for one exchange. */
    private function attempts(Connection $db, string $exchange): int
    {
        return (int) $db->fetchOne(
            'SELECT attempts FROM core_relationship_batch WHERE grant_id = ? AND exchange_id = ?',
            [self::GRANT, $exchange]
        );
    }

    /** Counts a still-queued exchange. */
    private function batches(Connection $db, string $exchange): int
    {
        return (int) $db->fetchOne(
            'SELECT COUNT(*) FROM core_relationship_batch WHERE grant_id = ? AND exchange_id = ?',
            [self::GRANT, $exchange]
        );
    }

    /** Counts issued relationship checkpoints in this schema. */
    private function checkpoints(Connection $db): int
    {
        return (int) $db->fetchOne('SELECT COUNT(*) FROM core_relationship_checkpoint');
    }

    /** Returns the edit error message for a refused call. */
    private function assertEditError(int $status, callable $edit): string
    {
        try {
            $edit();
        } catch (EditError $error) {
            self::assertSame($status, $error->getStatus(), $error->getMessage());

            return $error->getMessage();
        }
        self::fail("The edit should have failed with status {$status}.");
    }
}
