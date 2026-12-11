<?php

/**
 * Adds the queue of deferred extension events, delivered by the extension-events worker.
 *
 * One row is one event for one extension. Delivered rows are deleted; rows
 * that failed too often keep failed_at and their last error.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261103140000 extends AbstractMigration
{
    /**
     * Creates core_extension_events and the index the worker reads it by.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_extension_events ('
            . 'id BIGSERIAL NOT NULL, '
            . 'extension_id TEXT NOT NULL, '
            . 'hook TEXT NOT NULL, '
            . "payload JSONB NOT NULL DEFAULT '{}', "
            . 'attempts INTEGER NOT NULL DEFAULT 0, '
            . 'last_error TEXT DEFAULT NULL, '
            . 'available_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'failed_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (id)'
            . ')'
        );
        $this->addSql('CREATE INDEX core_extension_events_due_idx ON public.core_extension_events (available_at)');
    }

    /**
     * Drops core_extension_events.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_extension_events');
    }
}
