<?php

/** Partitions live exchanges by the plugin's conversation UUID. Older clients share one unnamed slot. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270102085000 extends AbstractMigration
{
    /** Keep any already open legacy exchange through the upgrade. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_dialogue_request ADD COLUMN IF NOT EXISTS conversation_id UUID');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_dialogue_request_conversation_idx ON core_dialogue_request (conversation_id)');
        $this->addSql('DROP INDEX IF EXISTS core_dialogue_request_open_rechat');
        $this->addSql('CREATE UNIQUE INDEX core_dialogue_request_open_rechat ON core_dialogue_request (conversation_id) WHERE rechat_open');
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_dialogue_request_legacy_rechat ON core_dialogue_request (rechat_open) WHERE rechat_open AND conversation_id IS NULL');
    }

    /** Close scoped exchanges before restoring the original singleton constraint. */
    public function down(Schema $schema): void
    {
        $this->addSql('UPDATE core_dialogue_request SET rechat_open = FALSE WHERE rechat_open AND conversation_id IS NOT NULL');
        $this->addSql('DROP INDEX IF EXISTS core_dialogue_request_open_rechat');
        $this->addSql('DROP INDEX IF EXISTS core_dialogue_request_legacy_rechat');
        $this->addSql('ALTER TABLE core_dialogue_request DROP COLUMN conversation_id');
        $this->addSql('CREATE UNIQUE INDEX core_dialogue_request_open_rechat ON core_dialogue_request (rechat_open) WHERE rechat_open');
    }
}
