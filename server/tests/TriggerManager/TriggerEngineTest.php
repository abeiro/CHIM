<?php

/**
 * Tests rule fires, cooldowns, the narrator claim and the automatic director's moments on PostgreSQL.
 */
declare(strict_types=1);

namespace Chevo\Tests\TriggerManager;

use Chevo\Core\DbManager\Dao\TriggerDAO;
use Chevo\Core\Entities\System\DirectorMoment;
use Chevo\Core\Entities\System\Playthrough;
use Chevo\Core\Entities\System\TriggerFire;
use Chevo\Core\Entities\System\TriggerRule;
use Chevo\Managers\ConfigManager\ConfigManager;
use Chevo\Managers\TriggerManager\DirectorMoments;
use Chevo\Managers\TriggerManager\TriggerEngine;
use Chevo\Managers\TriggerManager\TriggerNarration;
use Chevo\Managers\TriggerManager\TriggerRuleDefinition;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use Doctrine\DBAL\Connection;
use PHPUnit\Framework\TestCase;

final class TriggerEngineTest extends TestCase
{
    private const PLAYTHROUGH = '3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77';
    private const SESSION = '5b0c3e2a-7d41-4f6e-9a2b-1c3d5e7f9a0b';
    private const OLD_SESSION = '0d4c3e2a-7d41-4f6e-9a2b-1c3d5e7f9a0b';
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
            $this->markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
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
     * An idle rule fires once; its cooldown holds a second moment and is kept per rule.
     */
    public function testCooldownHoldsTheSecondFire(): void
    {
        $this->rule(['trigger' => 'idle', 'action' => 'npc_comment', 'cooldown_seconds' => 600]);
        $engine = new TriggerEngine(static fn (): bool => true);

        $this->assertCount(1, $engine->forMoment(self::PLAYTHROUGH, self::SESSION, [$this->lydia], null, self::GAMETS));
        $this->assertSame([], $engine->forMoment(self::PLAYTHROUGH, self::SESSION, [$this->lydia], null, self::GAMETS));
        $this->assertCount(1, TriggerFire::waiting(self::PLAYTHROUGH, self::SESSION, [TriggerRuleDefinition::NPC_COMMENT]));
    }

    /**
     * A failed chance roll or an NPC that is not present stores nothing.
     */
    public function testChanceAndScopeStoreNothing(): void
    {
        $this->rule(['trigger' => 'idle', 'action' => 'npc_comment', 'chance' => 50]);
        $this->rule(['trigger' => 'idle', 'action' => 'npc_comment', 'npc_character_id' => $this->hulda]);

        $this->assertSame([], (new TriggerEngine(static fn (int $chance): bool => $chance >= 100))
            ->forMoment(self::PLAYTHROUGH, self::SESSION, [$this->lydia], null, self::GAMETS));
    }

    /**
     * The narrator spends the highest-priority waiting line of the current load once; older loads' lines are dropped.
     */
    public function testNarratorClaimsTheBestWaitingLine(): void
    {
        $low = $this->rule(['action' => 'narrator_line', 'action_text' => 'Low.', 'priority' => 1]);
        $high = $this->rule(['action' => 'narrator_line', 'action_text' => 'High.', 'priority' => 9]);
        $stale = $this->rule(['action' => 'narrator_line', 'action_text' => 'Stale.', 'priority' => 50]);
        $this->fire($low, self::SESSION, 'narrator_line', 'Low.', 1);
        $this->fire($high, self::SESSION, 'narrator_line', 'High.', 9);
        $staleFire = $this->fire($stale, self::OLD_SESSION, 'narrator_line', 'Stale.', 50);

        $this->assertSame('High.', TriggerNarration::claim(self::PLAYTHROUGH, self::SESSION, 'random'));
        $this->assertSame('Low.', TriggerNarration::claim(self::PLAYTHROUGH, self::SESSION, 'bored'));
        $this->assertNull(TriggerNarration::claim(self::PLAYTHROUGH, self::SESSION, 'random'));
        $this->assertSame('dropped', $this->connection->fetchOne('SELECT status FROM core_trigger_fire WHERE id = ?', [$staleFire]));
    }

    /**
     * A task rule gives the task at once and is marked done; a refused task is dropped with the reason.
     */
    public function testTaskFiresRunAtOnce(): void
    {
        $id = $this->rule(['trigger' => 'idle', 'action' => 'npc_comment']);
        $this->connection->executeStatement("UPDATE core_trigger_rule SET action = 'npc_task', npc_character_id = ? WHERE id = ?", [$this->lydia, $id]);
        $given = [];
        $engine = new TriggerEngine(static fn (): bool => true, function (string $playthrough, int $character, string $text) use (&$given): ?string {
            $given[] = [$playthrough, $character, $text];

            return null;
        });

        $fired = $engine->forMoment(self::PLAYTHROUGH, self::SESSION, [$this->lydia], null, self::GAMETS);

        $this->assertCount(1, $fired);
        $this->assertSame([[self::PLAYTHROUGH, $this->lydia, 'Do it.']], $given);
        $this->assertSame('done', $this->connection->fetchOne('SELECT status FROM core_trigger_fire WHERE id = ?', [$fired[0]]));

        $this->connection->executeStatement('UPDATE core_trigger_rule SET cooldown_seconds = 0 WHERE id = ?', [$id]);
        $refused = (new TriggerEngine(static fn (): bool => true, static fn (): ?string => 'too_many_tasks'))
            ->forMoment(self::PLAYTHROUGH, self::SESSION, [$this->lydia], null, self::GAMETS);
        $this->assertSame(['dropped', 'too_many_tasks'], array_values($this->connection->fetchNumeric(
            'SELECT status, reason FROM core_trigger_fire WHERE id = ?',
            [$refused[0]]
        )));
    }

    /**
     * Off, then a rule moment: the waiting comment becomes an offered one-actor scene, claimed once with its roster.
     */
    public function testRuleMomentIsOfferedAndClaimedOnce(): void
    {
        $this->assertSame(['status' => 'skipped', 'reason' => 'off'], $this->director([ConfigManager::DIRECTOR_AUTO_ENABLED => false])
            ->decide(self::PLAYTHROUGH, self::SESSION, self::uuid(), self::GAMETS, $this->roster()));

        $this->rule(['trigger' => 'idle', 'action' => 'npc_comment', 'npc_character_id' => $this->hulda, 'action_text' => 'Mention the ale.']);
        $moment = self::uuid();
        $answer = $this->director()->decide(self::PLAYTHROUGH, self::SESSION, $moment, self::GAMETS, $this->roster());

        $this->assertSame(['status' => 'scene', 'moment_id' => $moment, 'roster' => ['0x2']], $answer);
        $this->assertSame(['status' => 'skipped', 'reason' => 'repeated'], $this->director()->decide(self::PLAYTHROUGH, self::SESSION, $moment, self::GAMETS, $this->roster()));
        $claimed = DirectorMoment::claim($moment, self::PLAYTHROUGH, self::SESSION);
        $this->assertNotNull($claimed);
        $this->assertSame('rule', $claimed['source']);
        $this->assertStringContainsString('Mention the ale.', $claimed['direction']);
        $this->assertNull(DirectorMoment::claim($moment, self::PLAYTHROUGH, self::SESSION));
        $this->assertSame(['status' => 'skipped', 'reason' => 'gap'], $this->director()->decide(self::PLAYTHROUGH, self::SESSION, self::uuid(), self::GAMETS, $this->roster()));
    }

    /**
     * Without rules the judge picks a pair; 'none' is stored as declined; no judge is no_judgement; the quiet check wins.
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
        $this->assertSame(1, TriggerDAO::momentBudget(self::PLAYTHROUGH)['judgements_last_hour']);
    }

    /**
     * Rules are created, replaced and deleted; deleting a rule deletes its fires.
     */
    public function testRuleStorage(): void
    {
        $id = $this->rule(['name' => 'First']);
        $this->fire($id, self::SESSION, 'npc_comment', 'Say hello.', 0);
        $rule = TriggerRuleDefinition::normalize(['name' => 'Second', 'trigger' => 'book.read', 'action' => 'scene', 'action_text' => 'Discuss the book.']);

        $this->assertTrue(TriggerRule::replace($id, $rule));
        $this->assertSame('Second', TriggerRule::find($id)['name']);
        $this->assertSame('book.read', TriggerRule::find($id)['trigger']);
        $this->assertCount(1, TriggerRule::enabledFor('book.read'));
        $this->assertArrayHasKey($id, TriggerRule::lastFired());
        $this->assertTrue(TriggerRule::delete($id));
        $this->assertFalse(TriggerRule::delete($id));
        $this->assertSame(0, (int) $this->connection->fetchOne('SELECT count(*) FROM core_trigger_fire'));
    }

    /**
     * Stores a rule from the editor fields; returns its id.
     *
     * @param array<string, mixed> $fields
     */
    private function rule(array $fields): int
    {
        $text = $fields['action_text'] ?? 'Do it.';
        unset($fields['action_text']);

        return TriggerRule::create(TriggerRuleDefinition::normalize($fields + [
            'name' => 'Rule',
            'trigger' => 'location',
            'action' => 'npc_comment',
            'action_text' => $text,
        ]));
    }

    private function fire(int $rule, string $session, string $action, string $text, int $priority): int
    {
        return (int) TriggerFire::record($rule, 0, self::PLAYTHROUGH, $session, 'rule', null, null, $action, $text, $priority, 120);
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
            null,
            new TriggerEngine(static fn (int $chance): bool => $chance >= 100),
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
