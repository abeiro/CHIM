<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Keeps the originating request of each queued message, as JSON, for logging and tracking.
 */
final class Version20261027190000 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_message_queue '
            . 'ADD COLUMN request_payload JSONB DEFAULT NULL'
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_message_queue DROP COLUMN request_payload');
    }
}
