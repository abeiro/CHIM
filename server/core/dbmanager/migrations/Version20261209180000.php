<?php

/**
 * Adds core_ai_quest_asset_sync: what the quest-assets worker last told the game, per playthrough.
 *
 * See managers/QuestEngine/QuestAssetSync.php. A row only says which call the
 * game already acknowledged in one load session, so a lost or deleted row just
 * repeats an idempotent call.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261209180000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_ai_quest_asset_sync';
    }

    /**
     * Creates the table; running it again changes nothing. Rows go with their playthrough.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_ai_quest_asset_sync ('
            . 'playthrough_id UUID NOT NULL, '
            . 'unit VARCHAR(64) NOT NULL, '
            . 'signature CHAR(40) NOT NULL, '
            . 'synced_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_ai_quest_asset_sync_pkey PRIMARY KEY (playthrough_id, unit), '
            . 'CONSTRAINT core_ai_quest_asset_sync_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
    }

    /**
     * Drops the table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_ai_quest_asset_sync');
    }
}
