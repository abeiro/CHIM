<?php

/**
 * Moves legacy Background Life goals into their column and back, on a disposable PostgreSQL schema.
 */
declare(strict_types=1);

namespace Chevo\Tests\SaveState;

use Chevo\Migrations\Version20261128030100;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use Doctrine\DBAL\Schema\Schema;
use PHPUnit\Framework\TestCase;
use Psr\Log\NullLogger;

final class BackgroundLifeGoalsMigrationTest extends TestCase
{
    private ?PostgresTestSchema $schema = null;

    /**
     * Creates the mapped tables, including the new column, or skips without PostgreSQL.
     */
    protected function setUp(): void
    {
        $this->schema = PostgresTestSchema::create();
        if ($this->schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
    }

    /**
     * Drops the temporary schema.
     */
    protected function tearDown(): void
    {
        $this->schema?->drop();
    }

    /**
     * Legacy strings move into the column, a column already set wins, and other NPC data stays.
     */
    public function testUpKeepsTheColumnAndOtherNpcDataAndDownRestoresTheText(): void
    {
        $keep = $this->insertNpc('Lydia', 'Keep the column.', [
            'background_life_goals' => 'Stale',
            'kept' => 1,
            'middle_term_memory' => ['1' => 'Summary'],
        ], [
            'active' => true,
            'voice_type_rid' => 'Skyrim.esm:1',
            'background_life_goals' => 'Also stale',
        ], [['id' => 'brother', 'text' => 'Find my brother.', 'status' => 'active']], 'Loyal');
        $fromExtended = $this->insertNpc('Balimund', null, [
            'background_life_goals' => 'Mind the forge.',
            'kept' => true,
        ], ['active' => true, 'background_life_goals' => 'From metadata'], null, null);
        $fromMetadata = $this->insertNpc('Adrianne', '   ', null, [
            'active' => false,
            'background_life_goals' => 'Work the skyforge.',
        ], null, null);
        $blank = $this->insertNpc('Ulfberth', null, ['background_life_goals' => '  ', 'kept' => 'yes'], ['active' => true], null, null);
        $notText = $this->insertNpc('Eorlund', null, ['background_life_goals' => ['forge'], 'kept' => 'steel'], null, null, null);
        $this->insertHistory($keep, 1000, [
            'personality' => 'Loyal',
            'background_life_goals' => 'Saved column',
            'extended_data' => ['kept' => 1, 'background_life_goals' => 'Saved stale'],
            'goals' => [['id' => 'brother', 'text' => 'Find my brother.', 'status' => 'active']],
        ]);
        $this->insertHistory($fromExtended, 1000, [
            'extended_data' => ['kept' => true, 'background_life_goals' => 'From the save'],
            'metadata' => ['active' => true],
        ]);
        $this->insertHistory($fromMetadata, 1000, ['personality' => 'Plain']);
        $this->insertHistory($blank, 2000, [
            'background_life_goals' => 'Leave this key',
            'extended_data' => ['background_life_goals' => 'Already there', 'kept' => 2],
        ]);

        $this->apply('up');

        self::assertSame('Keep the column.', $this->column($keep));
        self::assertSame(['kept' => 1, 'middle_term_memory' => ['1' => 'Summary']], $this->document($keep, 'extended_data'));
        self::assertSame(['active' => true, 'voice_type_rid' => 'Skyrim.esm:1'], $this->document($keep, 'metadata'));
        self::assertSame('Find my brother.', $this->document($keep, 'goals')[0]['text']);
        self::assertSame('Loyal', $this->schema?->connection->fetchOne('SELECT personality FROM core_npc WHERE character_id = ?', [$keep]));
        self::assertSame('Mind the forge.', $this->column($fromExtended));
        self::assertSame(['kept' => true], $this->document($fromExtended, 'extended_data'));
        self::assertSame(['active' => true], $this->document($fromExtended, 'metadata'));
        self::assertSame('Work the skyforge.', $this->column($fromMetadata));
        self::assertNull($this->document($fromMetadata, 'extended_data'));
        self::assertSame(['active' => false], $this->document($fromMetadata, 'metadata'));
        self::assertNull($this->column($blank));
        self::assertSame(['kept' => 'yes'], $this->document($blank, 'extended_data'));
        self::assertNull($this->column($notText));
        self::assertSame(['kept' => 'steel'], $this->document($notText, 'extended_data'));

        $savedColumn = $this->history($keep, 1000);
        self::assertSame('Saved column', $savedColumn['background_life_goals']);
        self::assertSame(['kept' => 1], $savedColumn['extended_data']);
        self::assertSame('Find my brother.', $savedColumn['goals'][0]['text']);
        self::assertSame('Loyal', $savedColumn['personality']);
        $savedExtended = $this->history($fromExtended, 1000);
        self::assertSame('From the save', $savedExtended['background_life_goals']);
        self::assertSame(['kept' => true], $savedExtended['extended_data']);
        self::assertSame(['active' => true], $savedExtended['metadata']);
        self::assertNull($this->history($fromMetadata, 1000)['background_life_goals']);
        self::assertSame('Plain', $this->history($fromMetadata, 1000)['personality']);
        self::assertTrue($this->hashesMatch());

        $hashes = $this->schema?->connection->fetchFirstColumn('SELECT state_hash FROM core_npc_history ORDER BY character_id, saved_gamets');
        $this->apply('up');
        self::assertSame('Keep the column.', $this->column($keep));
        self::assertSame('Mind the forge.', $this->column($fromExtended));
        self::assertSame($hashes, $this->schema?->connection->fetchFirstColumn('SELECT state_hash FROM core_npc_history ORDER BY character_id, saved_gamets'));

        // A key put back into the save after the move is left as it is; the column text does not replace it.
        $this->schema?->connection->executeStatement(
            "UPDATE core_npc_history SET state = jsonb_set(state, '{extended_data,background_life_goals}', '\"Already there\"'::jsonb), "
            . "state_hash = md5(jsonb_set(state, '{extended_data,background_life_goals}', '\"Already there\"'::jsonb)::text) "
            . 'WHERE character_id = :id AND saved_gamets = 2000',
            ['id' => $blank]
        );

        $this->apply('down');

        self::assertFalse($this->columnExists());
        self::assertSame('Keep the column.', $this->document($keep, 'extended_data')['background_life_goals']);
        self::assertSame(1, $this->document($keep, 'extended_data')['kept']);
        self::assertSame('Summary', $this->document($keep, 'extended_data')['middle_term_memory']['1']);
        self::assertSame(['active' => true, 'voice_type_rid' => 'Skyrim.esm:1'], $this->document($keep, 'metadata'));
        self::assertSame('Find my brother.', $this->document($keep, 'goals')[0]['text']);
        self::assertSame('Mind the forge.', $this->document($fromExtended, 'extended_data')['background_life_goals']);
        self::assertTrue($this->document($fromExtended, 'extended_data')['kept']);
        self::assertArrayNotHasKey('background_life_goals', $this->document($fromExtended, 'metadata'));
        self::assertSame('Work the skyforge.', $this->document($fromMetadata, 'extended_data')['background_life_goals']);
        self::assertSame(['active' => false], $this->document($fromMetadata, 'metadata'));
        self::assertSame(['kept' => 'yes'], $this->document($blank, 'extended_data'));
        self::assertSame(['kept' => 'steel'], $this->document($notText, 'extended_data'));

        $restored = $this->history($keep, 1000);
        self::assertArrayNotHasKey('background_life_goals', $restored);
        self::assertSame('Saved column', $restored['extended_data']['background_life_goals']);
        self::assertSame(1, $restored['extended_data']['kept']);
        self::assertSame('Find my brother.', $restored['goals'][0]['text']);
        $restoredExtended = $this->history($fromExtended, 1000);
        self::assertArrayNotHasKey('background_life_goals', $restoredExtended);
        self::assertSame('From the save', $restoredExtended['extended_data']['background_life_goals']);
        self::assertTrue($restoredExtended['extended_data']['kept']);
        self::assertArrayNotHasKey('background_life_goals', $this->history($fromMetadata, 1000));
        self::assertSame('Plain', $this->history($fromMetadata, 1000)['personality']);
        $leftAlone = $this->history($blank, 2000);
        self::assertArrayNotHasKey('background_life_goals', $leftAlone);
        self::assertSame('Already there', $leftAlone['extended_data']['background_life_goals']);
        self::assertSame(2, $leftAlone['extended_data']['kept']);
        self::assertTrue($this->hashesMatch());

        $this->apply('down');
        self::assertFalse($this->columnExists());
        self::assertSame('Keep the column.', $this->document($keep, 'extended_data')['background_life_goals']);
    }

    /**
     * A database that does not have the column yet gains it and the copied text.
     */
    public function testUpAddsTheColumnWhenItIsMissing(): void
    {
        $this->schema?->connection->executeStatement('ALTER TABLE core_npc DROP COLUMN background_life_goals');
        $id = (int) $this->schema?->connection->fetchOne(
            'INSERT INTO core_npc (canonical_name, extended_data, metadata) '
            . 'VALUES (:name, CAST(:extended AS jsonb), CAST(:metadata AS jsonb)) RETURNING character_id',
            [
                'name' => 'Lydia',
                'extended' => json_encode(['background_life_goals' => 'Mind the forge.', 'kept' => 1], JSON_THROW_ON_ERROR),
                'metadata' => json_encode(['active' => true], JSON_THROW_ON_ERROR),
            ]
        );

        $this->apply('up');

        self::assertTrue($this->columnExists());
        self::assertSame('Mind the forge.', $this->column($id));
        self::assertSame(['kept' => 1], $this->document($id, 'extended_data'));
        self::assertSame(['active' => true], $this->document($id, 'metadata'));
    }

    /**
     * Runs one direction of the migration against the temporary schema.
     */
    private function apply(string $direction): void
    {
        require_once dirname(__DIR__, 2) . '/core/dbmanager/migrations/Version20261128030100.php';
        $migration = new Version20261128030100($this->schema?->connection, new NullLogger());
        $direction === 'up' ? $migration->up(new Schema()) : $migration->down(new Schema());
        foreach ($migration->getSql() as $query) {
            $this->schema?->connection->executeStatement($query->getStatement(), $query->getParameters(), $query->getTypes());
        }
    }

    /**
     * Inserts one NPC and returns its id. A null document is stored as SQL NULL.
     *
     * @param array<string, mixed>|null $extended
     * @param array<string, mixed>|null $metadata
     * @param array<int|string, mixed>|null $goals
     */
    private function insertNpc(string $name, ?string $goals, ?array $extended, ?array $metadata, ?array $dialogueGoals, ?string $personality): int
    {
        return (int) $this->schema?->connection->fetchOne(
            'INSERT INTO core_npc (canonical_name, background_life_goals, extended_data, metadata, goals, personality) '
            . 'VALUES (:name, :goals, CAST(:extended AS jsonb), CAST(:metadata AS jsonb), CAST(:dialogue AS jsonb), :personality) '
            . 'RETURNING character_id',
            [
                'name' => $name,
                'goals' => $goals,
                'extended' => $extended === null ? null : json_encode($extended, JSON_THROW_ON_ERROR),
                'metadata' => $metadata === null ? null : json_encode($metadata, JSON_THROW_ON_ERROR),
                'dialogue' => $dialogueGoals === null ? null : json_encode($dialogueGoals, JSON_THROW_ON_ERROR),
                'personality' => $personality,
            ]
        );
    }

    /**
     * Stores one NPC save copy.
     *
     * @param array<string, mixed> $state
     */
    private function insertHistory(int $characterId, int $gamets, array $state): void
    {
        $json = json_encode($state, JSON_THROW_ON_ERROR);
        $this->schema?->connection->insert('core_npc_history', [
            'character_id' => $characterId,
            'saved_gamets' => $gamets,
            'state_hash' => md5($json),
            'state' => $json,
        ]);
    }

    /**
     * Returns the Background Life goals column, or null.
     */
    private function column(int $characterId): ?string
    {
        $value = $this->schema?->connection->fetchOne(
            'SELECT background_life_goals FROM core_npc WHERE character_id = ?',
            [$characterId]
        );

        return $value === false || $value === null ? null : (string) $value;
    }

    /**
     * Returns one JSON column decoded, or null when SQL NULL.
     *
     * @return array<int|string, mixed>|null
     */
    private function document(int $characterId, string $column): ?array
    {
        $value = $this->schema?->connection->fetchOne(
            "SELECT {$column}::text FROM core_npc WHERE character_id = ?",
            [$characterId]
        );
        if ($value === false || $value === null) {
            return null;
        }

        $decoded = json_decode((string) $value, true);

        return is_array($decoded) ? $decoded : null;
    }

    /**
     * Returns one saved NPC state.
     *
     * @return array<string, mixed>
     */
    private function history(int $characterId, int $gamets): array
    {
        $state = $this->schema?->connection->fetchOne(
            'SELECT state::text FROM core_npc_history WHERE character_id = ? AND saved_gamets = ?',
            [$characterId, $gamets]
        );
        $decoded = json_decode((string) $state, true);
        self::assertIsArray($decoded);

        return $decoded;
    }

    /**
     * Tells whether every saved copy's hash still matches its state.
     */
    private function hashesMatch(): bool
    {
        return (int) $this->schema?->connection->fetchOne(
            'SELECT COUNT(*) FROM core_npc_history WHERE state_hash IS DISTINCT FROM md5(state::text)'
        ) === 0;
    }

    /**
     * Tells whether the temporary schema still has the column.
     */
    private function columnExists(): bool
    {
        return $this->schema?->connection->fetchOne(
            'SELECT 1 FROM information_schema.columns WHERE table_schema = current_schema() '
            . "AND table_name = 'core_npc' AND column_name = 'background_life_goals'"
        ) !== false;
    }
}
