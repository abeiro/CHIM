<?php

/**
 * Reads and writes imported action definitions, kept in the definition, import_version and origin columns of
 * core_action_custom, one row per owner and action. Reads go through core_action_combined.
 *
 * A source is written as a whole: an import of one file replaces that owner's definitions in one transaction.
 * A definition is updated only when the file's import_version is higher than the stored one; a row the file no
 * longer lists is deleted. The user's overrides, policy and revision sit in the same row and an import never
 * changes them; deleting an action or a whole source deletes its edits with it. A built-in's row holds no
 * definition, so nothing here can delete it.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager\Dao;

use Doctrine\DBAL\Connection;
use Doctrine\DBAL\ParameterType;
use Doctrine\ORM\EntityManagerInterface;
use LogicException;

final class ActionImportDAO
{
    private static ?EntityManagerInterface $entityManager = null;

    /**
     * Configures the shared DAO with the application's EntityManager.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$entityManager = $entityManager;
    }

    /**
     * Reads every imported definition, ordered by owner and action id. Definition JSON is decoded.
     *
     * @return list<array{owner: string, id: string, import_version: int, origin: string, definition: array<string, mixed>, updated_at: string}>
     * @throws LogicException When configure() has not been called.
     */
    public static function readAll(): array
    {
        $rows = self::connection()->fetchAllAssociative(
            'SELECT owner, action_id, import_version, origin, definition::text AS definition, updated_at '
            . 'FROM core_action_combined WHERE definition IS NOT NULL ORDER BY owner, action_id'
        );
        $decoded = [];
        foreach ($rows as $row) {
            $definition = json_decode((string) ($row['definition'] ?? ''), true);
            if (!is_array($definition)) {
                continue;
            }
            $decoded[] = [
                'owner' => (string) $row['owner'],
                'id' => (string) $row['action_id'],
                'import_version' => (int) $row['import_version'],
                'origin' => (string) $row['origin'],
                'definition' => $definition,
                'updated_at' => (string) $row['updated_at'],
            ];
        }

        return $decoded;
    }

    /**
     * Replaces one owner's definitions with a checked file, all or nothing.
     *
     * A listed action is inserted when new and updated only when its import_version is higher than
     * the stored one. Stored actions of this owner the file does not list are deleted with their
     * user edits. Returns the action ids by what happened to them.
     *
     * @param list<array{id: string, import_version: int, definition: array<string, mixed>}> $rows
     * @return array{added: list<string>, updated: list<string>, kept: list<string>, removed: list<string>}
     */
    public static function replaceOwner(string $owner, string $origin, array $rows): array
    {
        return self::connection()->transactional(static function (Connection $connection) use ($owner, $origin, $rows): array {
            $stored = [];
            foreach ($connection->fetchAllAssociative(
                'SELECT action_id, import_version FROM core_action_custom WHERE owner = :owner AND definition IS NOT NULL FOR UPDATE',
                ['owner' => $owner]
            ) as $row) {
                $stored[(string) $row['action_id']] = (int) $row['import_version'];
            }
            $result = ['added' => [], 'updated' => [], 'kept' => [], 'removed' => []];
            $listed = [];
            foreach ($rows as $row) {
                $listed[$row['id']] = true;
                $encoded = json_encode((object) $row['definition'], JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
                if (!array_key_exists($row['id'], $stored)) {
                    // An edit left from an earlier import of the same action is kept and applies again.
                    $connection->executeStatement(
                        'INSERT INTO core_action_custom (owner, action_id, import_version, origin, definition) '
                        . 'VALUES (:owner, :id, :version, :origin, CAST(:definition AS jsonb)) '
                        . 'ON CONFLICT (owner, action_id) DO UPDATE SET import_version = EXCLUDED.import_version, '
                        . 'origin = EXCLUDED.origin, definition = EXCLUDED.definition, updated_at = CURRENT_TIMESTAMP',
                        ['owner' => $owner, 'id' => $row['id'], 'version' => $row['import_version'], 'origin' => $origin, 'definition' => $encoded],
                        ['version' => ParameterType::INTEGER]
                    );
                    $result['added'][] = $row['id'];
                    continue;
                }
                if ($row['import_version'] <= $stored[$row['id']]) {
                    $result['kept'][] = $row['id'];
                    continue;
                }
                $connection->executeStatement(
                    'UPDATE core_action_custom SET import_version = :version, origin = :origin, definition = CAST(:definition AS jsonb), '
                    . 'updated_at = CURRENT_TIMESTAMP WHERE owner = :owner AND action_id = :id',
                    ['owner' => $owner, 'id' => $row['id'], 'version' => $row['import_version'], 'origin' => $origin, 'definition' => $encoded],
                    ['version' => ParameterType::INTEGER]
                );
                $result['updated'][] = $row['id'];
            }
            foreach (array_keys($stored) as $id) {
                if (!isset($listed[$id])) {
                    self::deleteRow($connection, $owner, $id);
                    $result['removed'][] = $id;
                }
            }

            return $result;
        });
    }

    /**
     * Deletes one imported action and its user edits. Returns false when it was not stored.
     */
    public static function deleteAction(string $owner, string $id): bool
    {
        return self::connection()->transactional(static fn (Connection $connection): bool => self::deleteRow($connection, $owner, $id));
    }

    /**
     * Deletes every action of one owner and their user edits. Returns how many actions were deleted.
     */
    public static function deleteOwner(string $owner): int
    {
        return (int) self::connection()->executeStatement(
            'DELETE FROM core_action_custom WHERE owner = :owner AND definition IS NOT NULL',
            ['owner' => $owner]
        );
    }

    /**
     * Deletes one imported row, with the user's edits it holds, inside the caller's transaction.
     */
    private static function deleteRow(Connection $connection, string $owner, string $id): bool
    {
        return $connection->executeStatement(
            'DELETE FROM core_action_custom WHERE owner = :owner AND action_id = :id AND definition IS NOT NULL',
            ['owner' => $owner, 'id' => $id]
        ) > 0;
    }

    /**
     * Returns the connection behind the shared EntityManager.
     */
    private static function connection(): Connection
    {
        return (self::$entityManager ?? throw new LogicException('Database::boot() must be called first.'))->getConnection();
    }
}
