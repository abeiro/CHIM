<?php

/**
 * Lets a profile choose its own chat connector for any chat mode: core_profile_chat_mode.
 *
 * Each row is one profile's choice for one chat mode. A mode the profile leaves out uses the chat mode's own
 * connector. Deleting the profile or the chat mode removes its rows. A connector named here cannot be deleted while
 * the row exists (ConnectorReferences reports it first). Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270306090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Profiles can choose a chat connector per chat mode (core_profile_chat_mode)';
    }

    /**
     * Creates core_profile_chat_mode.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_profile_chat_mode (
                profile_id INTEGER NOT NULL REFERENCES core_profiles (id) ON DELETE CASCADE,
                mode_key TEXT NOT NULL REFERENCES core_chat_mode (mode_key) ON DELETE CASCADE,
                connector_id INTEGER NOT NULL REFERENCES core_llm_connector (id) ON DELETE RESTRICT,
                PRIMARY KEY (profile_id, mode_key)
            )
            SQL);
        $this->addSql('CREATE INDEX IF NOT EXISTS core_profile_chat_mode_connector ON core_profile_chat_mode (connector_id)');
    }

    /**
     * Drops the table; profiles then use the chat modes' own connectors again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_profile_chat_mode');
    }
}
