<?php

/**
 * Stores the author's Enabled choice for one shipped gesture variant.
 *
 * The stock row in core_gesture_variant is never written: the choice is a
 * row of core_gesture_variant_choice, kept while it differs from the stock
 * default and removed when the author switches back to that default. The
 * write locks the catalog so the validity check and the choice agree. Custom
 * rows live in the reserved donor band and are excluded here.
 */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Chevo\Core\DbManager\Editor\EditError;
use Chevo\Core\Entities\System\GestureVariant;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\ParameterType;
use Doctrine\DBAL\Platforms\PostgreSQLPlatform;
use Doctrine\ORM\EntityManagerInterface;
use LogicException;

final class GestureVariantAdminDAO
{
    // The donor list seeded by the catalog migration. The ownership check reserves 1001–1128 for custom rows.
    private const SHIPPED_DONOR_ROW_MIN = 1;

    private const SHIPPED_DONOR_ROW_MAX = 36;

    private static ?EntityManagerInterface $entityManager = null;

    /**
     * Uses the same configured connection as the gesture catalog reads.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$entityManager = $entityManager;
    }

    /**
     * Applies a user toggle without changing the record or its qualification.
     *
     * "chosen" says whether the variant now differs from its stock default, so lists as Manual.
     *
     * @return array{key: string, enabled: bool, chosen: bool}
     */
    public static function setEnabled(string $key, bool $enabled): array
    {
        return self::transaction(static function (Connection $connection) use ($key, $enabled): array {
            $row = $connection->fetchAssociative(
                'SELECT cue_key, donor_identity, donor_event, record_match, record_editor_id, plugin, local_form_id, '
                . 'qualification_status, enabled FROM core_gesture_variant WHERE donor_identity = ? AND NOT is_custom '
                . 'AND donor_row BETWEEN ? AND ?',
                [$key, self::SHIPPED_DONOR_ROW_MIN, self::SHIPPED_DONOR_ROW_MAX]
            );
            if ($row === false) {
                throw EditError::notFound('Unknown gesture variant.');
            }
            if ($enabled && !GestureVariant::canEnableMapping($row)) {
                throw EditError::conflict('This variant does not have a valid idle mapping that can be enabled.');
            }
            $chosen = $enabled !== (bool) $row['enabled'];
            if ($chosen) {
                $connection->executeStatement(
                    'INSERT INTO core_gesture_variant_choice (donor_identity, enabled, updated_at) VALUES (?, ?, NOW()) '
                    . 'ON CONFLICT (donor_identity) DO UPDATE SET enabled = EXCLUDED.enabled, updated_at = NOW() '
                    . 'WHERE core_gesture_variant_choice.enabled <> EXCLUDED.enabled',
                    [$key, $enabled],
                    [ParameterType::STRING, ParameterType::BOOLEAN]
                );
            } else {
                $connection->executeStatement('DELETE FROM core_gesture_variant_choice WHERE donor_identity = ?', [$key]);
            }

            return ['key' => $key, 'enabled' => $enabled, 'chosen' => $chosen];
        });
    }

    /**
     * Holds a write lock across the eligibility check and the choice write.
     */
    private static function transaction(callable $work): mixed
    {
        $connection = (self::$entityManager ?? throw new LogicException(
            'Database::boot() must be called before updating gesture variants.'
        ))->getConnection();
        if ($connection->isTransactionActive()) {
            throw new LogicException('Gesture catalog updates need their own transaction.');
        }
        if (!$connection->getDatabasePlatform() instanceof PostgreSQLPlatform) {
            throw new LogicException('Gesture catalog updates require PostgreSQL.');
        }

        return $connection->transactional(static function (Connection $connection) use ($work): mixed {
            $connection->executeStatement('LOCK TABLE core_gesture_variant, core_gesture_variant_choice IN SHARE ROW EXCLUSIVE MODE');

            return $work($connection);
        });
    }
}
