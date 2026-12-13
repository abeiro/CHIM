<?php

/**
 * Tests automatic director moments on PostgreSQL.
 */
declare(strict_types=1);

namespace Chim\Tests\Dialogue;

use Chim\Core\DbManager\Dao\DirectorMomentDAO;
use Chim\Core\Entities\System\DirectorMoment;
use Chim\Core\Entities\System\Playthrough;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\DialogueManager\DirectorMoments;
use Chim\Tests\SaveState\Support\PostgresTestSchema;
use Doctrine\DBAL\Connection;
use PHPUnit\Framework\TestCase;

final class DirectorMomentsTest extends TestCase
{
    private const PLAYTHROUGH = '3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77';
    private const SESSION = '5b0c3e2a-7d41-4f6e-9a2b-1c3d5e7f9a0b';
    private const GAMETS = 5_000_000;

    private ?PostgresTestSchema $schema = null;
    private Connection $connection;
    private int $lydia;
    private int $hulda;
    /** @var array<string, mixed> */
    private array $settings;

    /**
     * Creates fresh tables, two NPCs and an active load, or skips when PostgreSQL is unavailable.
     */
    protected function setUp(): void
    {
        $this->schema = PostgresTestSchema::create();
        if ($this->schema === null) {
            $this->markTestSkipped('PostgreSQL test database (CHIM_TEST_DATABASE_URL) is not available.');
        }
        $this->connection = $this->schema->connection;
        $insert = "INSERT INTO core_npc (canonical_name, metadata) VALUES (?, CAST('{\"active\": true}' AS jsonb)) RETURNING character_id";
        $this->lydia = (int) $this->connection->fetchOne($insert, ['Lydia']);
        $this->hulda = (int) $this->connection->fetchOne($insert, ['Hulda']);
        Playthrough::restoreLoad(self::PLAYTHROUGH, 1000, null, self::SESSION);
        $this->settings = [
            ConfigManager::DIRECTOR_AUTO_ENABLED => true,
            ConfigManager::DIRECTOR_ENABLED => true,
            ConfigManager::DIRECTOR_AUTO_CHANCE => 100,
            ConfigManager::DIRECTOR_AUTO_MIN_GAP_SECONDS => 300,
            ConfigManager::DIRECTOR_AUTO_MAX_PER_HOUR => 4,
            ConfigManager::DIRECTOR_AUTO_MAX_JUDGEMENTS_PER_HOUR => 12,
        ];
    }

    protected function tearDown(): void
    {
        $this->schema?->drop();
    }

    /**
     * The judge picks a pair; 'none' is stored as declined; no judge is no_judgement; the quiet check wins.
     */
    public function testJudgementPathsAndQuietGate(): void
    {
        $asked = [];
        $judge = function (array $context, array $options) use (&$asked): ?string {
            $asked[] = $options;

            return 'p1';
        };
        $moment = self::uuid();
        $answer = $this->director([], $judge)->decide(self::PLAYTHROUGH, self::SESSION, $moment, self::GAMETS, $this->roster());

        $this->assertSame('scene', $answer['status']);
        $this->assertSame(['0x1', '0x2'], $answer['roster']);
        $this->assertSame('Lydia (travels with the player) and Hulda talk to each other.', $asked[0][0]['description']);

        $claimed = DirectorMoment::claim($moment, self::PLAYTHROUGH, self::SESSION);
        $this->assertSame('judgement', $claimed['source']);
        $this->assertNull(DirectorMoment::claim($moment, self::PLAYTHROUGH, self::SESSION));

        $this->connection->executeStatement("UPDATE core_director_moment SET created_at = clock_timestamp() - interval '1 hour 1 minute'");
        $this->assertSame(['status' => 'skipped', 'reason' => 'declined'], $this->director([], static fn (): string => 'none')
            ->decide(self::PLAYTHROUGH, self::SESSION, self::uuid(), self::GAMETS, $this->roster()));
        $this->assertSame(['status' => 'skipped', 'reason' => 'no_judgement'], $this->director()
            ->decide(self::PLAYTHROUGH, self::SESSION, self::uuid(), self::GAMETS, $this->roster()));
        $this->assertSame(['status' => 'skipped', 'reason' => 'no_pair'], $this->director([], $judge)
            ->decide(self::PLAYTHROUGH, self::SESSION, self::uuid(), self::GAMETS, [$this->roster()[0]]));
        $this->assertSame(['status' => 'skipped', 'reason' => 'combat'], $this->director([], $judge, 'combat')
            ->decide(self::PLAYTHROUGH, self::SESSION, self::uuid(), self::GAMETS, $this->roster()));
        $this->assertSame(1, (int) $this->connection->fetchOne("SELECT count(*) FROM core_director_moment WHERE status = 'declined'"));
        $this->assertSame(1, DirectorMomentDAO::momentBudget(self::PLAYTHROUGH)['judgements_last_hour']);
    }

    /**
     * @return list<array{rid: string, character_id: int, distance: float, follower: bool}>
     */
    private function roster(): array
    {
        return [
            ['rid' => '0x2', 'character_id' => $this->hulda, 'distance' => 300.0, 'follower' => false],
            ['rid' => '0x1', 'character_id' => $this->lydia, 'distance' => 100.0, 'follower' => true],
        ];
    }

    /**
     * @param array<string, mixed> $settings
     */
    private function director(array $settings = [], ?\Closure $judge = null, ?string $quiet = null): DirectorMoments
    {
        $values = $settings + $this->settings;

        return new DirectorMoments(
            static fn (string $key): mixed => $values[$key] ?? null,
            static fn (): ?string => $quiet,
            static fn (callable $work): mixed => $work(),
            $judge,
            static fn (int $chance): bool => $chance >= 100,
        );
    }

    private static function uuid(): string
    {
        $bytes = random_bytes(16);
        $bytes[6] = chr((ord($bytes[6]) & 0x0f) | 0x40);
        $bytes[8] = chr((ord($bytes[8]) & 0x3f) | 0x80);

        return vsprintf('%s%s-%s-%s-%s-%s%s%s', str_split(bin2hex($bytes), 4));
    }
}
