<?php

/**
 * Adds the key/value storage of extensions and the record of the SQL migrations each extension applied.
 *
 * core_extension_store holds small values an extension keeps by key, outside
 * the save timeline. core_extension_migrations lists the files of an
 * extension's migrations/ folder already run, so install and upgrade run
 * only the new ones and a full uninstall can undo them.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261103160000 extends AbstractMigration
{
    /**
     * Creates core_extension_store and core_extension_migrations.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_extension_store ('
            . 'extension_id TEXT NOT NULL, '
            . 'store_key TEXT NOT NULL, '
            . "value JSONB NOT NULL DEFAULT 'null', "
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (extension_id, store_key)'
            . ')'
        );
        $this->addSql(
            'CREATE TABLE public.core_extension_migrations ('
            . 'extension_id TEXT NOT NULL, '
            . 'name TEXT NOT NULL, '
            . 'applied_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (extension_id, name)'
            . ')'
        );
    }

    /**
     * Drops both tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_extension_migrations');
        $this->addSql('DROP TABLE public.core_extension_store');
    }
}
