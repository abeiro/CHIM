<?php

/**
 * Checks scoped automatic-diary consent and sleep provenance on a disposable PostgreSQL schema.
 *
 * The legacy wait-diary migration is applied first and given a party grant. The new migration
 * then runs in that schema only. The application's own tables are not migrated.
 */
declare(strict_types=1);

namespace Chevo\Tests\SaveState;

use Chevo\Core\Entities\System\RequestedDiary;
use Chevo\Managers\Diary\DiaryConsentScope;
use Chevo\Migrations\Version20261125190000;
use Chevo\Migrations\Version20261128221500;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\Exception\IrreversibleMigration;
use InvalidArgumentException;
use LogicException;
use PHPUnit\Framework\TestCase;
use Psr\Log\NullLogger;

final class AutomaticDiaryScopeStorageTest extends TestCase
{
    private const PLAYTHROUGH = 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa1';
    private const SESSION = 'bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb1';
    private const PARTY_CONSENT = 'cccccccc-cccc-4ccc-8ccc-ccccccccccc1';
    private const PARTY_DIGEST = 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa';

    private ?PostgresTestSchema $schema = null;

    private int $characterId = 0;

    private int $connectorId = 0;

    private int $profileId = 0;

    /**
     * Builds the legacy consent table, stores one party grant, then applies the scope migration.
     */
    protected function setUp(): void
    {
        $this->schema = PostgresTestSchema::create();
        if ($this->schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHEVO_TEST_DATABASE_URL) is not available.');
        }
        $this->apply(Version20261125190000::class);
        $db = $this->schema->connection;
        $db->executeStatement(
            'INSERT INTO core_playthrough (playthrough_id, active, companion_comment_session, created_at, updated_at) '
            . 'VALUES (?, TRUE, ?, NOW(), NOW())',
            [self::PLAYTHROUGH, self::SESSION]
        );
        $this->connectorId = (int) $db->fetchOne(
            "INSERT INTO core_llm_connector (label, driver, url, model, provider) "
            . "VALUES ('Diary', 'openai', 'http://127.0.0.1:9/v1', 'stub', 'openai') RETURNING id"
        );
        $this->profileId = (int) $db->fetchOne(
            'INSERT INTO core_profiles (label, diary_connector_id) VALUES (?, ?) RETURNING id',
            ['Lydia', $this->connectorId]
        );
        $this->characterId = (int) $db->fetchOne(
            "INSERT INTO core_npc (canonical_name, metadata) VALUES ('Lydia', '{\"active\": true}'::jsonb) RETURNING character_id"
        );
        $db->executeStatement(
            'INSERT INTO core_wait_diary_consent (playthrough_id, character_id, consent_id, connector_id, destination_digest, '
            . 'displayed_label, displayed_host, granted_at) VALUES (?, ?, ?, ?, ?, ?, ?, CLOCK_TIMESTAMP())',
            [self::PLAYTHROUGH, $this->characterId, self::PARTY_CONSENT, $this->connectorId, self::PARTY_DIGEST, 'Diary', '127.0.0.1']
        );
        $this->apply(Version20261128221500::class);
    }

    /**
     * Drops the temporary schema.
     */
    protected function tearDown(): void
    {
        $this->schema?->drop();
    }

    /**
     * A populated party grant keeps its digest and is not visible as a nearby grant.
     */
    public function testLegacyPartyGrantKeepsItsDigestAndDoesNotBroaden(): void
    {
        $row = $this->connection()->fetchAssociative(
            'SELECT consent_id, destination_digest, displayed_label, displayed_host, scope FROM core_wait_diary_consent '
            . 'WHERE playthrough_id = ? AND character_id = ?',
            [self::PLAYTHROUGH, $this->characterId]
        );
        self::assertIsArray($row);
        self::assertSame(self::PARTY_CONSENT, $row['consent_id']);
        self::assertSame(self::PARTY_DIGEST, $row['destination_digest']);
        self::assertSame('Diary', $row['displayed_label']);
        self::assertSame('127.0.0.1', $row['displayed_host']);
        self::assertSame(DiaryConsentScope::PartyWait->value, $row['scope']);
        self::assertSame(1, $this->grantCount());

        $party = RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId);
        self::assertSame(self::PARTY_CONSENT, $party['consent_id'] ?? null);
        self::assertSame(self::PARTY_DIGEST, $party['destination_digest'] ?? null);
        self::assertNull(RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId, scope: DiaryConsentScope::NearbyWait));
        self::assertNull(RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId, scope: DiaryConsentScope::NearbySleep));
        $this->expectException(InvalidArgumentException::class);
        DiaryConsentScope::fromExact('party');
    }

    /**
     * The same NPC can hold three scopes, and revoking one leaves the others in place.
     */
    public function testSameNpcScopesAreIndependentAndRevokeIsScoped(): void
    {
        $nearbyWait = 'dddddddd-dddd-4ddd-8ddd-ddddddddddd1';
        $nearbySleep = 'eeeeeeee-eeee-4eee-8eee-eeeeeeeeeee1';
        $sleepDigest = str_repeat('b', 64);
        RequestedDiary::grantWaitConsent(
            self::PLAYTHROUGH, $this->characterId, $this->connectorId, self::PARTY_DIGEST, 'Diary', '127.0.0.1', $nearbyWait, DiaryConsentScope::NearbyWait
        );
        RequestedDiary::grantWaitConsent(
            self::PLAYTHROUGH, $this->characterId, $this->connectorId, $sleepDigest, 'Diary', '127.0.0.1', $nearbySleep, DiaryConsentScope::NearbySleep
        );

        self::assertSame(self::PARTY_CONSENT, RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId)['consent_id'] ?? null);
        self::assertSame(self::PARTY_DIGEST, RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId)['destination_digest'] ?? null);
        self::assertSame($nearbyWait, RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId, scope: DiaryConsentScope::NearbyWait)['consent_id'] ?? null);
        self::assertSame($nearbySleep, RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId, scope: DiaryConsentScope::NearbySleep)['consent_id'] ?? null);
        self::assertSame(3, $this->grantCount());

        self::assertFalse(RequestedDiary::revokeWaitConsent(self::PLAYTHROUGH, $this->characterId, $nearbyWait));
        self::assertTrue(RequestedDiary::revokeWaitConsent(self::PLAYTHROUGH, $this->characterId, $nearbyWait, DiaryConsentScope::NearbyWait));
        self::assertNull(RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId, scope: DiaryConsentScope::NearbyWait));
        self::assertSame(self::PARTY_CONSENT, RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId)['consent_id'] ?? null);
        self::assertSame($nearbySleep, RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId, scope: DiaryConsentScope::NearbySleep)['consent_id'] ?? null);

        self::assertTrue(RequestedDiary::revokeWaitConsent(self::PLAYTHROUGH, $this->characterId));
        self::assertNull(RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId));
        self::assertSame($nearbySleep, RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId, scope: DiaryConsentScope::NearbySleep)['consent_id'] ?? null);
    }

    /**
     * Rewriting the same connector, author or profile values keeps every scope; a real change removes them all.
     */
    public function testConnectorAuthorAndProfileChangesRemoveEveryScope(): void
    {
        $this->connection()->executeStatement(
            'UPDATE core_npc SET profile_id = ? WHERE character_id = ?',
            [$this->profileId, $this->characterId]
        );
        $this->grantAllScopes();
        self::assertSame(3, $this->grantCount());

        $this->connection()->executeStatement('UPDATE core_llm_connector SET label = label WHERE id = ?', [$this->connectorId]);
        $this->connection()->executeStatement('UPDATE core_npc SET canonical_name = canonical_name WHERE character_id = ?', [$this->characterId]);
        $this->connection()->executeStatement('UPDATE core_profiles SET diary_connector_id = diary_connector_id WHERE id = ?', [$this->profileId]);
        self::assertSame(3, $this->grantCount());

        $this->connection()->executeStatement("UPDATE core_llm_connector SET label = 'Diary changed' WHERE id = ?", [$this->connectorId]);
        self::assertSame(0, $this->grantCount());

        $this->grantAllScopes();
        $this->connection()->executeStatement("UPDATE core_npc SET canonical_name = 'Lydia of Whiterun' WHERE character_id = ?", [$this->characterId]);
        self::assertSame(0, $this->grantCount());

        $this->grantAllScopes();
        $other = (int) $this->connection()->fetchOne(
            "INSERT INTO core_llm_connector (label, driver, url, model, provider) VALUES ('Other', 'openai', 'http://127.0.0.1:9/v1', 'stub', 'openai') RETURNING id"
        );
        $this->connection()->executeStatement('UPDATE core_profiles SET diary_connector_id = ? WHERE id = ?', [$other, $this->profileId]);
        self::assertSame(0, $this->grantCount());
    }

    /**
     * A sleep entry stores after_sleep, the wait list still returns only after_wait, and one skip has one entry.
     */
    public function testProvenanceIsRecordedWithoutASecondEntryForTheSameSkip(): void
    {
        $waitEvent = $this->insertEvent('time.skip');
        $sleepEvent = $this->insertEvent('time.skip');
        $source = $this->insertEvent('dialogue');
        $waitId = 'ffffffff-ffff-4fff-8fff-fffffffffff1';
        $sleepId = 'ffffffff-ffff-4fff-8fff-fffffffffff2';

        $wait = $this->claim($waitEvent, $source, $waitId, str_repeat('c', 64), RequestedDiary::PROVENANCE_AFTER_WAIT);
        self::assertTrue($wait['claimed']);
        $this->connection()->transactional(function () use ($wait): void {
            self::assertTrue(RequestedDiary::publishWaitDiary((int) $wait['id'], 'After waiting.'));
        });
        $repeat = $this->claim($waitEvent, $source, $waitId, str_repeat('d', 64), RequestedDiary::PROVENANCE_AFTER_SLEEP);
        self::assertSame(['claimed' => false, 'id' => null, 'reason' => 'repeat'], $repeat);

        $sleep = $this->claim($sleepEvent, $source, $sleepId, str_repeat('e', 64), RequestedDiary::PROVENANCE_AFTER_SLEEP);
        self::assertTrue($sleep['claimed']);
        $this->connection()->transactional(function () use ($sleep): void {
            self::assertTrue(RequestedDiary::publishWaitDiary((int) $sleep['id'], 'After sleeping.'));
        });
        self::assertSame('after_wait', $this->provenanceOf($waitId));
        self::assertSame('after_sleep', $this->provenanceOf($sleepId));

        $waits = RequestedDiary::readWaitEntries(self::PLAYTHROUGH, self::SESSION, $this->characterId, 20);
        $sleeps = RequestedDiary::readWaitEntries(
            self::PLAYTHROUGH, self::SESSION, $this->characterId, 20, RequestedDiary::PROVENANCE_AFTER_SLEEP
        );
        self::assertSame(['After waiting.'], array_column($waits, 'text'));
        self::assertSame(['After sleeping.'], array_column($sleeps, 'text'));

        $this->expectException(InvalidArgumentException::class);
        RequestedDiary::readWaitEntries(self::PLAYTHROUGH, self::SESSION, $this->characterId, 20, 'after_party');
    }

    /**
     * An attempted rollback must preserve every grant and diary entry.
     */
    public function testRollbackRefusesToDeleteScopedGrantsAndDiaryEntries(): void
    {
        RequestedDiary::grantWaitConsent(
            self::PLAYTHROUGH, $this->characterId, $this->connectorId, str_repeat('f', 64), 'Diary', '127.0.0.1',
            'abababab-abab-4aba-8aba-abababababa1', DiaryConsentScope::NearbySleep
        );
        $event = $this->insertEvent('time.skip');
        $source = $this->insertEvent('dialogue');
        $sleep = $this->claim($event, $source, 'abababab-abab-4aba-8aba-abababababa2', str_repeat('9', 64), RequestedDiary::PROVENANCE_AFTER_SLEEP);
        $this->connection()->transactional(function () use ($sleep): void {
            RequestedDiary::publishWaitDiary((int) $sleep['id'], 'After sleeping.');
        });
        $waitEvent = $this->insertEvent('time.skip');
        $wait = $this->claim($waitEvent, $source, 'abababab-abab-4aba-8aba-abababababa3', str_repeat('8', 64), RequestedDiary::PROVENANCE_AFTER_WAIT);
        $this->connection()->transactional(function () use ($wait): void {
            RequestedDiary::publishWaitDiary((int) $wait['id'], 'After waiting.');
        });

        try {
            $this->apply(Version20261128221500::class, 'down');
            self::fail('The migration must refuse rollback.');
        } catch (IrreversibleMigration) {
            $party = RequestedDiary::readWaitConsent(self::PLAYTHROUGH, $this->characterId);
            self::assertSame(self::PARTY_CONSENT, $party['consent_id']);
            self::assertSame(self::PARTY_DIGEST, $party['destination_digest']);
            self::assertSame(2, $this->grantCount());
            self::assertSame(['after_sleep', 'after_wait'], $this->connection()->fetchFirstColumn('SELECT source FROM core_npc_diary ORDER BY id'));
        }
    }

    /**
     * Runs one migration's up or down SQL in the temporary schema.
     */
    private function apply(string $class, string $direction = 'up'): void
    {
        require_once dirname(__DIR__, 2) . '/core/dbmanager/migrations/' . substr(strrchr($class, '\\'), 1) . '.php';
        $migration = new $class($this->connection(), new NullLogger());
        $direction === 'up' ? $migration->up(new Schema()) : $migration->down(new Schema());
        foreach ($migration->getSql() as $query) {
            $this->connection()->executeStatement($query->getStatement(), $query->getParameters(), $query->getTypes());
        }
    }

    /**
     * Returns the temporary connection.
     */
    private function connection(): Connection
    {
        if ($this->schema === null) {
            throw new LogicException('The test schema was not created.');
        }

        return $this->schema->connection;
    }

    /**
     * Counts the consent rows of the fixture author.
     */
    private function grantCount(): int
    {
        return (int) $this->connection()->fetchOne(
            'SELECT COUNT(*) FROM core_wait_diary_consent WHERE playthrough_id = ? AND character_id = ?',
            [self::PLAYTHROUGH, $this->characterId]
        );
    }

    /**
     * Stores party_wait, nearby_wait and nearby_sleep for the fixture author.
     */
    private function grantAllScopes(): void
    {
        $n = 0;
        foreach (DiaryConsentScope::cases() as $scope) {
            $n++;
            RequestedDiary::grantWaitConsent(
                self::PLAYTHROUGH,
                $this->characterId,
                $this->connectorId,
                self::PARTY_DIGEST,
                'Diary',
                '127.0.0.1',
                sprintf('11111111-1111-4111-8111-11111111110%d', $n),
                $scope
            );
        }
    }

    /**
     * Inserts one event the diary row can point at and returns its id.
     */
    private function insertEvent(string $eventType): int
    {
        return (int) $this->connection()->fetchOne(
            'INSERT INTO core_context_event (playthrough_id, event_type, gamets, gametm, recorded_at, characters_present, party, '
            . 'payload, context_metadata, updated_at) VALUES (?, ?, 10, 1, NOW(), \'[]\'::jsonb, \'[]\'::jsonb, '
            . '\'{}\'::jsonb, \'{}\'::jsonb, NOW()) RETURNING id',
            [self::PLAYTHROUGH, $eventType]
        );
    }

    /**
     * Claims one diary inside a transaction and returns the claim result.
     *
     * @return array{claimed: bool, id: ?int, reason: ?string}
     */
    private function claim(int $eventId, int $sourceId, string $waitId, string $sourceDigest, string $provenance): array
    {
        return $this->connection()->transactional(fn (): array => RequestedDiary::claimWaitDiary([
            'playthrough_id' => self::PLAYTHROUGH,
            'character_id' => $this->characterId,
            'wait_id' => $waitId,
            'wait_event_id' => $eventId,
            'session_id' => self::SESSION,
            'consent_id' => self::PARTY_CONSENT,
            'destination_digest' => self::PARTY_DIGEST,
            'connector_id' => $this->connectorId,
            'source_digest' => $sourceDigest,
            'cooldown_seconds' => 0,
            'provenance' => $provenance,
        ], [['event_id' => $sourceId, 'gamets' => 10, 'gametm' => 1, 'text' => 'A line.']]));
    }

    /**
     * Returns the provenance stored for one skip.
     */
    private function provenanceOf(string $waitId): string
    {
        return (string) $this->connection()->fetchOne(
            'SELECT source FROM core_npc_diary WHERE playthrough_id = ? AND character_id = ? AND wait_id = ?',
            [self::PLAYTHROUGH, $this->characterId, $waitId]
        );
    }
}
