<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Stores global application configuration values.
 */
final class Version20261029090000 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_config_setting ('
            . 'config_key TEXT NOT NULL, '
            . 'config_value JSONB NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (config_key), '
            . 'CONSTRAINT core_config_setting_key_check CHECK (char_length(config_key) BETWEEN 1 AND 128)'
            . ')'
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_config_setting');
    }
}
