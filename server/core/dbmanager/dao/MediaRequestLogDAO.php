<?php

/**
 * Provides the Doctrine persistence bridge for the log of speech, transcription and vision calls.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager\Dao;

use Chim\Core\Entities\Base\AbstractMediaRequestLog;
use DateTimeImmutable;
use Doctrine\DBAL\Types\Types;
use Doctrine\ORM\EntityManager;
use Doctrine\ORM\EntityManagerInterface;

class MediaRequestLogDAO
{
    private static ?self $instance = null;

    private function __construct(private EntityManagerInterface $entityManager)
    {
    }

    /**
     * Configures the shared DAO instance with the application EntityManager.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$instance = new self($entityManager);
    }

    /**
     * Stores a new log entry and assigns its ID.
     */
    public static function add(AbstractMediaRequestLog $entry): void
    {
        $entityManager = self::getInstance()->manager();
        $entityManager->persist($entry);
        $entityManager->flush();
        // The entry is never read back in this request; detaching keeps long workers from holding every one.
        $entityManager->detach($entry);
    }

    /**
     * Deletes up to $limit entries created before $cutoff, oldest first, and returns how many went.
     */
    public static function pruneBefore(DateTimeImmutable $cutoff, int $limit = 1000): int
    {
        return (int) self::getInstance()->manager()->getConnection()->executeStatement(
            'DELETE FROM core_media_request_log WHERE id IN (SELECT id FROM core_media_request_log'
            . ' WHERE created_at < :cutoff ORDER BY created_at LIMIT ' . max(1, min(10000, $limit)) . ')',
            ['cutoff' => $cutoff],
            ['cutoff' => Types::DATETIMETZ_IMMUTABLE]
        );
    }

    /**
     * Returns an open EntityManager, reopening it on the same connection after a failed flush elsewhere.
     */
    private function manager(): EntityManagerInterface
    {
        if (!$this->entityManager->isOpen()) {
            $this->entityManager = new EntityManager($this->entityManager->getConnection(), $this->entityManager->getConfiguration());
        }

        return $this->entityManager;
    }

    private static function getInstance(): self
    {
        return self::$instance ?? throw new \LogicException(
            'Database::boot() must be called before writing the media request log.'
        );
    }
}
