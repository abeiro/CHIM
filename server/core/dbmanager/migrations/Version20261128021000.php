<?php

/**
 * Records one claim of a delivered use_soulgaze queue message.
 *
 * The row is written when vision/describe accepts that message, before the
 * provider is called. A second claim of the same message inserts nothing.
 * The issued-cooldown table and the receipt table are not changed here.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128021000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Claim each delivered use_soulgaze queue message once';
    }

    /**
     * Creates the claim table. Running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_use_soulgaze_claim ('
            . 'message_id BIGINT NOT NULL, '
            . 'claimed_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT NOW(), '
            . 'description_sha256 VARCHAR(64), '
            . 'CONSTRAINT core_use_soulgaze_claim_pkey PRIMARY KEY (message_id), '
            . 'CONSTRAINT core_use_soulgaze_claim_message CHECK (message_id >= 1)'
            . ')'
        );
    }

    /**
     * Removes the claim table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_use_soulgaze_claim');
    }
}
