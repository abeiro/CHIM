<?php

/**
 * Creates core_stt_connector, the speech-to-text connectors that the stt.connector_id setting chooses from.
 *
 * The table has the same shape as the ITT connector table: driver, label,
 * url, JSONB metadata (model, language, timeout_seconds) and an optional API
 * badge, set to NULL when the badge is deleted. No connector is seeded and
 * none is selected, so speech input stays off until one is created and
 * chosen. The plain CREATE TABLE fails on an existing table of the same name
 * instead of accepting a table of another shape; the migration ledger keeps
 * it from running twice.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105210000 extends AbstractMigration
{
    /**
     * Creates the STT connector table and its API badge foreign key.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_stt_connector ('
            . 'id SERIAL NOT NULL, driver TEXT DEFAULT NULL, label TEXT DEFAULT NULL, '
            . 'metadata JSONB DEFAULT NULL, api_badge_id INTEGER DEFAULT NULL, '
            . 'url TEXT DEFAULT NULL, PRIMARY KEY (id), '
            . 'CONSTRAINT core_stt_connector_api_badge_fk FOREIGN KEY (api_badge_id) '
            . 'REFERENCES public.core_api_badge (id) ON DELETE SET NULL'
            . ')'
        );
    }

    /**
     * Drops only the STT connector table; the stt.connector_id setting it points at is left as it is.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_stt_connector');
    }
}
