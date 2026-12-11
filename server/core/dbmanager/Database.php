<?php

/**
 * Sets up database access once per process: creates the shared Doctrine EntityManager
 * and hands it to every DAO, so application code only works with entity classes.
 */
declare(strict_types=1);

namespace Chevo\Core\DbManager;

use Chevo\Core\DbManager\Dao\ActionMetadataDAO;
use Chevo\Core\DbManager\Dao\ActionOfferCaptureDAO;
use Chevo\Core\DbManager\Dao\ActionReceiptDAO;
use Chevo\Core\DbManager\Dao\ApiBadgeDAO;
use Chevo\Core\DbManager\Dao\AssistantDAO;
use Chevo\Core\DbManager\Dao\BglDAO;
use Chevo\Core\DbManager\Dao\BglLetterDAO;
use Chevo\Core\DbManager\Dao\BookDAO;
use Chevo\Core\DbManager\Dao\ComeCloserIssuedDAO;
use Chevo\Core\DbManager\Dao\UseSoulGazeClaimDAO;
use Chevo\Core\DbManager\Dao\CompanionReadingDAO;
use Chevo\Core\DbManager\Dao\DirectorSceneNoteDAO;
use Chevo\Core\DbManager\Dao\DirectorScenePlanDAO;
use Chevo\Core\DbManager\Dao\TriggerDAO;
use Chevo\Core\DbManager\Dao\ContextEventDAO;
use Chevo\Core\DbManager\Dao\PrismaHistoryReadDAO;
use Chevo\Core\DbManager\Dao\ConfigSettingDAO;
use Chevo\Core\DbManager\Dao\DialogueRequestDAO;
use Chevo\Core\DbManager\Dao\DialogueResponseDAO;
use Chevo\Core\DbManager\Dao\PluginDAO;
use Chevo\Core\DbManager\Dao\PluginDataDAO;
use Chevo\Core\DbManager\Dao\PluginGameDAO;
use Chevo\Core\DbManager\Dao\PluginEventDAO;
use Chevo\Core\DbManager\Dao\FactionDAO;
use Chevo\Core\DbManager\Dao\GestureVariantAdminDAO;
use Chevo\Core\DbManager\Dao\GestureVariantDAO;
use Chevo\Core\DbManager\Dao\ItemDescriptionCustomDAO;
use Chevo\Core\DbManager\Dao\ItemDescriptionDAO;
use Chevo\Core\DbManager\Dao\ItemDescriptionAdminDAO;
use Chevo\Core\DbManager\Dao\QuestAuthoringDAO;
use Chevo\Core\DbManager\Dao\VanillaQuestDecisionDAO;
use Chevo\Core\DbManager\Dao\QuestMilestoneDAO;
use Chevo\Core\DbManager\Dao\OghmaGameplayDAO;
use Chevo\Core\DbManager\Dao\OghmaUpdateDAO;
use Chevo\Core\DbManager\Dao\OghmaUpdateRuleDAO;
use Chevo\Core\DbManager\Dao\InteractCompositionDAO;
use Chevo\Core\DbManager\Dao\InteractRunDAO;
use Chevo\Core\DbManager\Dao\IttConnectorDAO;
use Chevo\Core\DbManager\Dao\LlmConnectorDAO;
use Chevo\Core\DbManager\Dao\LlmRequestLogDAO;
use Chevo\Core\DbManager\Dao\LocationDAO;
use Chevo\Core\DbManager\Dao\LocationCatalogReadDAO;
use Chevo\Core\DbManager\Dao\EventTypeReadDAO;
use Chevo\Core\DbManager\Dao\HomeSummaryReadDAO;
use Chevo\Core\DbManager\Dao\EventCalendarReadDAO;
use Chevo\Core\DbManager\Dao\RequestOutcomeReadDAO;
use Chevo\Core\DbManager\Dao\DialogueWordsReadDAO;
use Chevo\Core\DbManager\Dao\MemoryDAO;
use Chevo\Core\DbManager\Dao\MemoryRecordDAO;
use Chevo\Core\DbManager\Dao\NpcTaskDAO;
use Chevo\Core\DbManager\Dao\NpcActorDAO;
use Chevo\Core\DbManager\Dao\NpcFavoriteDAO;
use Chevo\Core\DbManager\Dao\NpcBiographyImportDAO;
use Chevo\Core\DbManager\Dao\NpcBiographyApplicationDAO;
use Chevo\Core\DbManager\Dao\NpcBiographyGenerationDAO;
use Chevo\Core\DbManager\Dao\NpcBiographyTemplateDAO;
use Chevo\Core\DbManager\Dao\NpcDynamicBiographyDAO;
use Chevo\Core\DbManager\Dao\NpcGreetingDAO;
use Chevo\Core\DbManager\Dao\NpcDAO;
use Chevo\Core\DbManager\Dao\OghmaArticleDAO;
use Chevo\Core\DbManager\Dao\OghmaCatalogStateDAO;
use Chevo\Core\DbManager\Dao\OghmaCustomDAO;
use Chevo\Core\DbManager\Dao\OghmaSubjectDAO;
use Chevo\Core\DbManager\Dao\PhysicalObservationDAO;
use Chevo\Core\DbManager\Dao\PlayerDiaryDAO;
use Chevo\Core\DbManager\Dao\PlaythroughDAO;
use Chevo\Core\DbManager\Dao\PlaythroughCopyDAO;
use Chevo\Core\DbManager\Dao\GameFileDAO;
use Chevo\Core\DbManager\Dao\LoadOrderReadDAO;
use Chevo\Core\DbManager\Dao\ProfileDAO;
use Chevo\Core\DbManager\Dao\ProfileSettingsPresetDAO;
use Chevo\Core\DbManager\Dao\QueuedMessageDAO;
use Chevo\Core\DbManager\Dao\RelationshipConfigDAO;
use Chevo\Core\DbManager\Dao\ReplyRatingDAO;
use Chevo\Core\DbManager\Dao\RequestedDiaryDAO;
use Chevo\Core\DbManager\Dao\ServerDAO;
use Chevo\Core\DbManager\Dao\SkyrimStatSnapshotDAO;
use Chevo\Core\DbManager\Dao\SttConnectorDAO;
use Chevo\Core\DbManager\Dao\TtsConnectorDAO;
use Chevo\Core\DbManager\Dao\SoulgazeImageDAO;
use Chevo\Core\DbManager\Dao\NpcPerceptionDAO;
use Chevo\Core\DbManager\Dao\VisionDescriptionDAO;
use Chevo\Core\DbManager\Dao\WorkerUnitDAO;
use Chevo\Core\DbManager\Types\PreciseDateTimeType;
use Doctrine\DBAL\DriverManager;
use Doctrine\ORM\EntityManager;
use Doctrine\ORM\EntityManagerInterface;
use Doctrine\DBAL\Types\Type;
use Doctrine\ORM\ORMSetup;
use Chevo\Lib\DiagnosticEvents;
use InvalidArgumentException;
use LogicException;
use Throwable;

final class Database
{
    // Every DAO that needs the shared EntityManager. A new DAO is added here and nowhere else.
    private const DAOS = [
        ActionMetadataDAO::class,
        ActionOfferCaptureDAO::class,
        ActionReceiptDAO::class,
        ApiBadgeDAO::class,
        AssistantDAO::class,
        BglDAO::class,
        BglLetterDAO::class,
        BookDAO::class,
        ComeCloserIssuedDAO::class,
        UseSoulGazeClaimDAO::class,
        CompanionReadingDAO::class,
        ContextEventDAO::class,
        PrismaHistoryReadDAO::class,
        ConfigSettingDAO::class,
        DialogueRequestDAO::class,
        DialogueResponseDAO::class,
        DirectorSceneNoteDAO::class,
        DirectorScenePlanDAO::class,
        TriggerDAO::class,
        PluginDAO::class,
        PluginDataDAO::class,
        PluginGameDAO::class,
        PluginEventDAO::class,
        GestureVariantAdminDAO::class,
        GestureVariantDAO::class,
        ItemDescriptionCustomDAO::class,
        ItemDescriptionDAO::class,
        ItemDescriptionAdminDAO::class,
        QuestAuthoringDAO::class,
        VanillaQuestDecisionDAO::class,
        QuestMilestoneDAO::class,
        OghmaUpdateDAO::class,
        OghmaGameplayDAO::class,
        OghmaUpdateRuleDAO::class,
        InteractCompositionDAO::class,
        InteractRunDAO::class,
        IttConnectorDAO::class,
        LlmConnectorDAO::class,
        LlmRequestLogDAO::class,
        LocationDAO::class,
        LocationCatalogReadDAO::class,
        EventTypeReadDAO::class,
        HomeSummaryReadDAO::class,
        EventCalendarReadDAO::class,
        RequestOutcomeReadDAO::class,
        DialogueWordsReadDAO::class,
        MemoryDAO::class,
        MemoryRecordDAO::class,
        NpcTaskDAO::class,
        FactionDAO::class,
        NpcActorDAO::class,
        NpcFavoriteDAO::class,
        NpcBiographyImportDAO::class,
        NpcBiographyApplicationDAO::class,
        NpcBiographyGenerationDAO::class,
        NpcBiographyTemplateDAO::class,
        NpcDynamicBiographyDAO::class,
        NpcGreetingDAO::class,
        NpcDAO::class,
        OghmaArticleDAO::class,
        OghmaCatalogStateDAO::class,
        OghmaCustomDAO::class,
        OghmaSubjectDAO::class,
        PhysicalObservationDAO::class,
        PlayerDiaryDAO::class,
        PlaythroughDAO::class,
        PlaythroughCopyDAO::class,
        GameFileDAO::class,
        LoadOrderReadDAO::class,
        ProfileDAO::class,
        ProfileSettingsPresetDAO::class,
        QueuedMessageDAO::class,
        RelationshipConfigDAO::class,
        ReplyRatingDAO::class,
        RequestedDiaryDAO::class,
        ServerDAO::class,
        SkyrimStatSnapshotDAO::class,
        SttConnectorDAO::class,
        TtsConnectorDAO::class,
        SoulgazeImageDAO::class,
        NpcPerceptionDAO::class,
        VisionDescriptionDAO::class,
        WorkerUnitDAO::class,
    ];

    // Column types the entities use beyond Doctrine's own, by name.
    private const TYPES = [
        PreciseDateTimeType::NAME => PreciseDateTimeType::class,
    ];

    private const CONFIG_FILE = __DIR__ . '/../../config/config.inc.php';
    private const REQUIRED_SETTINGS = ['host', 'port', 'database', 'username', 'password'];

    private static ?EntityManagerInterface $entityManager = null;

    /**
     * Connects with the settings in config/config.inc.php and configures every DAO.
     *
     * Calling it again in the same process does nothing, so every entry point can
     * call it without checking whether another part already did.
     *
     * @throws InvalidArgumentException When a database setting is missing.
     */
    public static function boot(): void
    {
        if (self::$entityManager !== null) {
            return;
        }

        try {
            self::bootWith(self::createEntityManager(require self::CONFIG_FILE));
        } catch (Throwable $exception) {
            DiagnosticEvents::failure(DiagnosticEvents::DB_BOOT_FAILED);
            throw $exception;
        }
        // Manager initialization is lazy. Reachability is recorded by the database probe.
        DiagnosticEvents::recover(DiagnosticEvents::DB_BOOT_RECOVERED);
    }

    /**
     * Configures every DAO with an EntityManager created elsewhere, such as an in-memory database in tests.
     *
     * This replaces any EntityManager set up before.
     */
    public static function bootWith(EntityManagerInterface $entityManager): void
    {
        self::registerTypes();
        self::$entityManager = $entityManager;

        foreach (self::DAOS as $daoClass) {
            $daoClass::configure($entityManager);
        }
    }

    /**
     * Returns the shared EntityManager, for tools that need Doctrine itself, such as migrations.
     *
     * @throws LogicException When boot() has not been called.
     */
    public static function getEntityManager(): EntityManagerInterface
    {
        return self::$entityManager ?? throw new LogicException(
            'Database::boot() must be called before the database is used.'
        );
    }

    /**
     * Makes the project's own column types known to Doctrine.
     *
     * Doctrine keeps types in one list for the whole process, so this runs once.
     * Tests that build their own schema call it before creating tables.
     */
    public static function registerTypes(): void
    {
        foreach (self::TYPES as $name => $typeClass) {
            if (!Type::hasType($name)) {
                Type::addType($name, $typeClass);
            }
        }
    }

    /**
     * Builds the Doctrine EntityManager for the application's PostgreSQL database.
     *
     * @param array<string, mixed> $config
     * @throws InvalidArgumentException When a database setting is missing.
     */
    private static function createEntityManager(array $config): EntityManagerInterface
    {
        foreach (self::REQUIRED_SETTINGS as $setting) {
            if (!array_key_exists($setting, $config)) {
                throw new InvalidArgumentException("Database configuration is missing '{$setting}'.");
            }
        }

        self::registerTypes();
        $ormConfiguration = ORMSetup::createAttributeMetadataConfiguration([__DIR__ . '/../entities'], false);
        $ormConfiguration->enableNativeLazyObjects(true);
        $connection = DriverManager::getConnection([
            'driver' => 'pdo_pgsql',
            'host' => $config['host'],
            'port' => $config['port'],
            'dbname' => $config['database'],
            'user' => $config['username'],
            'password' => $config['password'],
            'sslmode' => 'disable',
        ], $ormConfiguration);

        return new EntityManager($connection, $ormConfiguration);
    }
}
