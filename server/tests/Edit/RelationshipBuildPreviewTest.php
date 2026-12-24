<?php

/**
 * Checks the user-invoked relationship preview: bounds and normalization without a database,
 * and one PostgreSQL case with a scripted completion that must not store a relationship.
 */
declare(strict_types=1);

namespace Chim\Tests\Edit;

use Chim\Core\DbManager\Database;
use Chim\Core\DbManager\Editor\EntityEditor;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\ContextManager\NpcRecentHistory;
use Chim\Managers\Relationships\RelationshipBuildPreview;
use Chim\Managers\Relationships\RelationshipBuildRefused;
use Chim\Tests\SaveState\Support\PostgresTestSchema;
use Chim\Tests\Workers\Support\FakeTextCompletion;
use Doctrine\DBAL\Connection;
use InvalidArgumentException;
use PHPUnit\Framework\TestCase;

final class RelationshipBuildPreviewTest extends TestCase
{
    private const ACTIVE = '0f8e6b9a-2c41-4d1e-9b7a-5c3d2e1f0a9b';
    private const OTHER = '1a2b3c4d-5e6f-4a1b-8c2d-3e4f5a6b7c8d';

    /**
     * The preview body, marker and model answer stay inside the public contract.
     */
    public function testPreviewContractWithoutDatabase(): void
    {
        self::assertSame(200, RelationshipBuildPreview::DEFAULT_EVENTS);
        self::assertSame(
            ['event_limit' => 200, 'direction' => null],
            RelationshipBuildPreview::readRequest([])
        );
        self::assertSame(
            ['event_limit' => 25, 'direction' => 'Prefer the recent help.'],
            RelationshipBuildPreview::readRequest(['event_limit' => 25, 'direction' => '  Prefer the recent help.  '])
        );
        foreach ([24, 401, '25', 25.0, true] as $limit) {
            try {
                RelationshipBuildPreview::readRequest(['event_limit' => $limit]);
                self::fail('An event limit outside 25 to 400 must be refused.');
            } catch (InvalidArgumentException) {
                self::assertTrue(true);
            }
        }
        try {
            RelationshipBuildPreview::readRequest(['direction' => str_repeat('a', 401)]);
            self::fail('A long direction must be refused.');
        } catch (InvalidArgumentException) {
            self::assertTrue(true);
        }
        try {
            RelationshipBuildPreview::readRequest(['note' => 'secret']);
            self::fail('An extra field must be refused.');
        } catch (InvalidArgumentException) {
            self::assertTrue(true);
        }

        self::assertSame('invalid_origin', RelationshipBuildPreview::originRefusal([]));
        self::assertNull(RelationshipBuildPreview::originRefusal([
            'HTTP_X_CHIM_REQUEST' => RelationshipBuildPreview::MARKER,
            'CONTENT_TYPE' => 'application/json',
            'HTTP_HOST' => 'localhost',
            'HTTP_ORIGIN' => 'http://localhost',
        ]));

        $where = NpcRecentHistory::visibleParticipantWhereSql();
        self::assertStringContainsString($where, NpcRecentHistory::boundedReadSql());
        $evidenceSql = NpcRecentHistory::evidenceSql();
        self::assertStringContainsString($where, $evidenceSql);
        self::assertStringNotContainsString('maxEventId', $evidenceSql);
        self::assertStringNotContainsString('context_metadata', $evidenceSql);
        self::assertStringNotContainsString('private_notes', $evidenceSql);
        self::assertStringContainsString('canonical_name', $evidenceSql);
        $cappedSql = NpcRecentHistory::evidenceSql(true);
        self::assertStringContainsString($where, $cappedSql);
        self::assertStringContainsString('e.id <= :maxEventId', $cappedSql);

        $candidates = [
            ['character_id' => 4, 'name' => 'Faendal'],
            ['character_id' => 9, 'name' => 'Camilla'],
        ];
        $messages = RelationshipBuildPreview::messages('Lydia', 2, [
            ['id' => 11, 'text' => 'Lydia thanks Faendal.', 'counterparts' => [4]],
            ['id' => 10, 'text' => null, 'counterparts' => [4]],
        ], $candidates, 'Prefer the recent help.');
        $prompt = $messages[0]['content'] . "\n" . $messages[1]['content'];
        self::assertStringContainsString('Do not browse, call tools', $prompt);
        self::assertStringContainsString('4 Faendal', $prompt);
        self::assertStringContainsString('Prefer the recent help.', $prompt);
        self::assertStringContainsString('Lydia thanks Faendal.', $prompt);
        self::assertStringNotContainsString('private_notes', $prompt);
        self::assertStringNotContainsString('"id"', $prompt);

        $long = str_repeat('é', RelationshipBuildPreview::MAX_REASON + 5);
        $proposals = RelationshipBuildPreview::proposalsFrom(json_encode([
            'relationships' => [
                ['target_character_id' => 99, 'affinity' => 10, 'type' => 'neutral', 'reason' => 'Unknown person.'],
                ['target_character_id' => 4, 'target_name' => 'Wrong', 'affinity' => 150, 'type' => 'lovers', 'reason' => $long],
                ['target_character_id' => '4', 'affinity' => 1, 'type' => 'enemy', 'reason' => 'A string id is not evidence.'],
                ['target_character_id' => 4, 'affinity' => 1, 'type' => 'enemy', 'reason' => 'A second copy is ignored.'],
            ],
        ], JSON_THROW_ON_ERROR), $candidates);
        self::assertSame([[
            'target_character_id' => 4,
            'target_name' => 'Faendal',
            'affinity' => 100,
            'relation_type' => 'romantic',
            'reason' => mb_substr($long, 0, RelationshipBuildPreview::MAX_REASON),
        ]], $proposals);
        self::assertSame([], RelationshipBuildPreview::proposalsFrom(
            "```json\n{\"relationships\":[]}\n```",
            $candidates
        ));
        try {
            RelationshipBuildPreview::proposalsFrom('{"relationships":{"Faendal":{"aff":1}}}', $candidates);
            self::fail('A name-keyed answer is not an evidence-backed id list.');
        } catch (RelationshipBuildRefused $refusal) {
            self::assertSame(RelationshipBuildRefused::INVALID_OUTPUT, $refusal->reason);
        }
        try {
            RelationshipBuildPreview::proposalsFrom('{"relationships":[{"target_character_id":99,"affinity":1,"type":"neutral","reason":"No."}]}', $candidates);
            self::fail('An answer with no evidence-backed target is invalid.');
        } catch (RelationshipBuildRefused $refusal) {
            self::assertSame(RelationshipBuildRefused::INVALID_OUTPUT, $refusal->reason);
        }
    }

    /**
     * A scripted preview returns evidence-backed proposals and leaves stored relationships and locks alone.
     *
     * An event appended during the call stays outside the frozen id. Editing or hiding an original line drops the answer.
     */
    public function testPreviewDoesNotWriteOnPostgres(): void
    {
        $schema = PostgresTestSchema::create();
        if ($schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHIM_TEST_DATABASE_URL) is not available.');
        }
        $db = $schema->connection;
        $editor = new EntityEditor(Database::getEntityManager());
        $db->executeStatement(
            'INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (:id, true, NOW(), NOW())',
            ['id' => self::ACTIVE]
        );
        $db->executeStatement(
            'INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (:id, false, NOW(), NOW())',
            ['id' => self::OTHER]
        );
        $npc = static fn (string $name): int => (int) $db->fetchOne(
            'INSERT INTO core_npc (canonical_name, metadata) VALUES (:name, CAST(:metadata AS jsonb)) RETURNING character_id',
            ['name' => $name, 'metadata' => '{"active": true}']
        );
        $source = $npc('Lydia');
        $faendal = $npc('Faendal');
        $camilla = $npc('Camilla');
        $absent = $npc('Sven');
        $secret = 'PRIVATE-REL-NOTE';
        $editor->updateRelationship('playthrough', [self::ACTIVE, 'relationships', (string) $source, (string) $faendal], [
            'relation_detail' => 'Housecarl',
            'custom_info' => 'Keeps watch',
            'private_notes' => $secret,
            'automatic_updates_locked' => true,
            'baseline_affinity' => -40,
            'baseline_type' => 'rival',
            'expected_revision' => 0,
        ]);
        $editor->updateRelationshipAutomaticLock(
            'playthrough',
            [self::ACTIVE, 'relationships', (string) $source, 'automatic-lock'],
            ['locked' => true, 'expected_revision' => 0]
        );
        $present = json_encode([
            ['character_id' => $source, 'role' => 'speaker'],
            ['character_id' => $faendal, 'role' => 'target'],
            ['player' => true, 'role' => 'speaker'],
        ], JSON_THROW_ON_ERROR);
        $visible = $this->insertEvent($db, self::ACTIVE, 3000, 'spoken', $present, '{"text":"Lydia thanks Faendal."}', '{"note":"INTERNAL-NOTE-SENTINEL"}');
        $this->insertEvent($db, self::ACTIVE, 2500, 'spoken', json_encode([
            ['character_id' => $source, 'role' => 'speaker'],
            ['player' => true, 'role' => 'speaker'],
        ], JSON_THROW_ON_ERROR), '{"text":"PARTY-ONLY-SENTINEL"}', '{}', json_encode([
            ['character_id' => $camilla, 'role' => 'member'],
        ], JSON_THROW_ON_ERROR));
        $this->insertEvent($db, self::ACTIVE, 2400, 'spoken', $present, '{"text":"HIDDEN-HISTORY-SENTINEL","show_in_history":false}', '{}');
        $this->insertEvent($db, self::ACTIVE, 2300, 'pending', $present, '{"text":"PENDING-SENTINEL"}', '{}');
        $this->insertEvent($db, self::ACTIVE, 2200, 'spoken', $present, '{"text":"PRIVATE-TYPE-SENTINEL"}', '{}', '[]', 'diary');
        $this->insertEvent($db, self::OTHER, 4000, 'spoken', $present, '{"text":"OTHER-PLAYTHROUGH-SENTINEL"}', '{}');
        $db->executeStatement(
            'INSERT INTO core_config_setting (config_key, config_value, updated_at) VALUES (:key, \'7\'::jsonb, NOW())',
            ['key' => ConfigManager::RELATIONSHIP_EVALUATION_CONNECTOR_ID]
        );

        $answer = json_encode(['relationships' => [
            ['target_character_id' => 2147483646, 'affinity' => 5, 'type' => 'neutral', 'reason' => 'Not in the history.'],
            ['target_character_id' => $camilla, 'affinity' => 5, 'type' => 'neutral', 'reason' => 'Only standing in the party.'],
            ['target_character_id' => $faendal, 'target_name' => 'Wrong', 'affinity' => 55, 'type' => 'platonic', 'reason' => 'Faendal was thanked.'],
        ]], JSON_THROW_ON_ERROR);
        $completion = new FakeTextCompletion(static fn (int $call): string => $answer);
        $stored = $this->stored($db);
        $preview = new RelationshipBuildPreview(new ConfigManager(), $completion);

        $result = $preview->preview(self::ACTIVE, $source, ['event_limit' => 25, 'direction' => 'Prefer the recent help.']);

        self::assertSame([self::ACTIVE, $source, 25, 2], [
            $result['playthrough_id'], $result['source_character_id'], $result['event_limit'], $result['event_count'],
        ]);
        self::assertSame([[
            'target_character_id' => $faendal,
            'target_name' => 'Faendal',
            'affinity' => 55,
            'relation_type' => 'platonic',
            'reason' => 'Faendal was thanked.',
            'revision' => 1,
        ]], $result['proposals']);
        self::assertSame($stored, $this->stored($db));
        $prompt = $completion->promptText(0);
        self::assertStringContainsString('Lydia thanks Faendal.', $prompt);
        self::assertStringContainsString('Prefer the recent help.', $prompt);
        self::assertStringContainsString((string) $faendal . ' Faendal', $prompt);
        self::assertStringNotContainsString($camilla . ' Camilla', $prompt);
        self::assertStringNotContainsString($secret, $prompt);
        self::assertStringNotContainsString($secret, json_encode($result, JSON_THROW_ON_ERROR));
        foreach (['INTERNAL-NOTE-SENTINEL', 'HIDDEN-HISTORY-SENTINEL', 'PENDING-SENTINEL', 'PRIVATE-TYPE-SENTINEL', 'OTHER-PLAYTHROUGH-SENTINEL'] as $sentinel) {
            self::assertStringNotContainsString($sentinel, $prompt);
        }
        self::assertSame(RelationshipBuildPreview::PURPOSE, $completion->calls[0]['meta']['purpose']);
        self::assertTrue($completion->calls[0]['json']);

        $appendedText = 'APPENDED-DURING-CALL';
        $appending = new FakeTextCompletion(function (int $call) use ($db, $answer, $source, $faendal, $appendedText): string {
            self::assertSame(1, $call);
            $this->insertEvent($db, self::ACTIVE, 5000, 'spoken', json_encode([
                ['character_id' => $source, 'role' => 'speaker'],
                ['character_id' => $faendal, 'role' => 'target'],
            ], JSON_THROW_ON_ERROR), '{"text":"' . $appendedText . '"}', '{}');

            return $answer;
        });
        $appended = (new RelationshipBuildPreview(new ConfigManager(), $appending))
            ->preview(self::ACTIVE, $source, ['event_limit' => 25]);
        self::assertSame(2, $appended['event_count']);
        self::assertSame($result['proposals'], $appended['proposals']);
        self::assertStringNotContainsString($appendedText, json_encode($appended, JSON_THROW_ON_ERROR));
        self::assertSame($stored, $this->stored($db));

        $shifting = new FakeTextCompletion(function (int $call) use ($db, $visible, $answer): string {
            self::assertSame(1, $call);
            $db->executeStatement(
                'UPDATE core_context_event SET payload = CAST(:payload AS jsonb) WHERE id = :id',
                ['payload' => '{"text":"The line changed during the call."}', 'id' => $visible]
            );

            return $answer;
        });
        try {
            (new RelationshipBuildPreview(new ConfigManager(), $shifting))->preview(self::ACTIVE, $source, ['event_limit' => 25]);
            self::fail('A history change during the model call must drop the answer.');
        } catch (RelationshipBuildRefused $refusal) {
            self::assertSame(RelationshipBuildRefused::SCOPE_CHANGED, $refusal->reason);
        }
        self::assertSame($stored, $this->stored($db));

        $hiding = new FakeTextCompletion(function (int $call) use ($db, $visible, $answer): string {
            self::assertSame(1, $call);
            $db->executeStatement(
                'UPDATE core_context_event SET payload = CAST(:payload AS jsonb) WHERE id = :id',
                ['payload' => '{"text":"The line changed during the call.","show_in_history":false}', 'id' => $visible]
            );

            return $answer;
        });
        try {
            (new RelationshipBuildPreview(new ConfigManager(), $hiding))->preview(self::ACTIVE, $source, ['event_limit' => 25]);
            self::fail('Hiding an original history line during the model call must drop the answer.');
        } catch (RelationshipBuildRefused $refusal) {
            self::assertSame(RelationshipBuildRefused::SCOPE_CHANGED, $refusal->reason);
        }
        self::assertSame($stored, $this->stored($db));
        $db->executeStatement(
            'UPDATE core_context_event SET payload = CAST(:payload AS jsonb) WHERE id = :id',
            ['payload' => '{"text":"The line changed during the call."}', 'id' => $visible]
        );

        try {
            (new RelationshipBuildPreview(new ConfigManager(), FakeTextCompletion::always('not-json')))
                ->preview(self::ACTIVE, $source, ['event_limit' => 25]);
            self::fail('Unusable model output must be refused.');
        } catch (RelationshipBuildRefused $refusal) {
            self::assertSame(RelationshipBuildRefused::INVALID_OUTPUT, $refusal->reason);
        }
        self::assertSame($stored, $this->stored($db));

        $unused = FakeTextCompletion::always($answer);
        try {
            (new RelationshipBuildPreview(new ConfigManager(), $unused))->preview(self::ACTIVE, $absent, ['event_limit' => 25]);
            self::fail('An NPC with no visible counterparts must not call the model.');
        } catch (RelationshipBuildRefused $refusal) {
            self::assertSame(RelationshipBuildRefused::NO_EVIDENCE, $refusal->reason);
        }
        self::assertSame([], $unused->calls);

        $db->executeStatement('DELETE FROM core_config_setting WHERE config_key IN (:keys)', [
            'keys' => [ConfigManager::RELATIONSHIP_EVALUATION_CONNECTOR_ID, ConfigManager::LLM_BACKGROUND_LARGE,
                ConfigManager::LLM_CHARACTER, ConfigManager::LLM_DEFAULT],
        ], ['keys' => \Doctrine\DBAL\ArrayParameterType::STRING]);
        Database::getEntityManager()->clear();
        $blocked = FakeTextCompletion::always($answer);
        try {
            (new RelationshipBuildPreview(new ConfigManager(), $blocked))->preview(self::ACTIVE, $source, ['event_limit' => 25]);
            self::fail('No relationship, large, Characters & World or default model must refuse the preview.');
        } catch (RelationshipBuildRefused $refusal) {
            self::assertSame(RelationshipBuildRefused::NO_CONNECTOR, $refusal->reason);
        }
        self::assertSame([], $blocked->calls);
        self::assertSame($stored, $this->stored($db));

        $missing = FakeTextCompletion::always($answer);
        try {
            (new RelationshipBuildPreview(new ConfigManager(), $missing))->preview(self::ACTIVE, 2147483646, ['event_limit' => 25]);
            self::fail('A missing NPC is not found before the connector is considered.');
        } catch (RelationshipBuildRefused $refusal) {
            self::assertSame(RelationshipBuildRefused::NOT_FOUND, $refusal->reason);
        }
        self::assertSame([], $missing->calls);

        self::assertSame('build-preview', $editor->describe('playthrough')['relationships']['build_preview']['path']);
        self::assertFalse($editor->describe('playthrough')['relationships']['build_preview']['writes']);
    }

    /**
     * @param array<string, mixed> $parameters are bound by the caller through the SQL text.
     */
    private function insertEvent(
        Connection $db,
        string $playthrough,
        int $gamets,
        string $status,
        string $present,
        string $payload,
        string $metadata,
        string $party = '[]',
        string $eventType = 'dialogue',
    ): int {
        return (int) $db->fetchOne(
            'INSERT INTO core_context_event (playthrough_id, event_type, gamets, gametm, recorded_at, dialogue_status, '
            . 'characters_present, party, payload, context_metadata, updated_at) VALUES ('
            . ':playthrough, :event_type, :gamets, 1, NOW(), :status, CAST(:present AS jsonb), CAST(:party AS jsonb), '
            . 'CAST(:payload AS jsonb), CAST(:metadata AS jsonb), NOW()) RETURNING id',
            [
                'playthrough' => $playthrough,
                'event_type' => $eventType,
                'gamets' => $gamets,
                'status' => $status,
                'present' => $present,
                'party' => $party,
                'payload' => $payload,
                'metadata' => $metadata,
            ]
        );
    }

    /**
     * @return array{rows: list<array<string, mixed>>, changes: int, locks: list<array<string, mixed>>}
     */
    private function stored(Connection $db): array
    {
        return [
            'rows' => $db->fetchAllAssociative(
                'SELECT source_character_id, target_character_id, revision, baseline_affinity, baseline_type, '
                . 'relation_detail, custom_info, private_notes, automatic_updates_locked FROM core_relationship_config ORDER BY 1, 2, 3'
            ),
            'changes' => (int) $db->fetchOne('SELECT COUNT(*) FROM core_relationship_change'),
            'locks' => $db->fetchAllAssociative(
                'SELECT source_character_id, locked, revision FROM core_relationship_source_lock ORDER BY 1'
            ),
        ];
    }
}
