<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Records whether a queued message announces itself to connected clients when it completes.
 */
final class Version20261027180000 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_message_queue '
            . 'ADD COLUMN notify_clients BOOLEAN NOT NULL DEFAULT TRUE'
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_message_queue DROP COLUMN notify_clients');
    }
}
