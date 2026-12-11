<?php

/**
 * Creates the reference and NPC registration tables in memory for tests.
 */
declare(strict_types=1);

namespace Chevo\Tests\ReferenceResolver\Support;

use Chevo\Core\DbManager\Database;
use Chevo\Core\Entities\Base\AbstractNpc;
use Chevo\Core\Entities\Base\AbstractNpcActor;
use Chevo\Core\Entities\Base\AbstractNpcBiographyApplication;
use Chevo\Core\Entities\Base\AbstractNpcBiographyTemplate;
use Chevo\Core\Entities\Base\AbstractNpcProfileRule;
use Chevo\Core\Entities\Base\AbstractGameFile;
use Chevo\Core\Entities\Base\AbstractProfile;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\DriverManager;
use Doctrine\ORM\EntityManager;
use Doctrine\ORM\ORMSetup;
use Doctrine\ORM\Tools\SchemaTool;

final class ReferenceDatabase
{
    /**
     * Boots the application database layer on fresh tables and returns the raw connection for seeding.
     */
    public static function boot(): Connection
    {
        Database::registerTypes();
        $configuration = ORMSetup::createAttributeMetadataConfiguration([__DIR__ . '/../../../core/entities/base'], true);
        $configuration->enableNativeLazyObjects(true);
        $connection = DriverManager::getConnection(['driver' => 'pdo_sqlite', 'memory' => true], $configuration);
        $entityManager = new EntityManager($connection, $configuration);
        (new SchemaTool($entityManager))->createSchema([
            $entityManager->getClassMetadata(AbstractGameFile::class),
            $entityManager->getClassMetadata(AbstractNpc::class),
            $entityManager->getClassMetadata(AbstractNpcActor::class),
            $entityManager->getClassMetadata(AbstractNpcBiographyApplication::class),
            $entityManager->getClassMetadata(AbstractNpcBiographyTemplate::class),
            $entityManager->getClassMetadata(AbstractProfile::class),
            $entityManager->getClassMetadata(AbstractNpcProfileRule::class),
        ]);
        Database::bootWith($entityManager);

        return $connection;
    }

    /**
     * Stores one actor link the way the NPC import would.
     */
    public static function addActor(Connection $connection, int $characterId, string $plugin, string $refId, string $name): void
    {
        $connection->insert('core_npc_actor', [
            'character_id' => $characterId,
            'plugin' => $plugin,
            'refid' => $refId,
            'name' => $name,
        ]);
    }
}
