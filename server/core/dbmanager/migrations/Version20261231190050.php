<?php

/** Keep creator drafts separate from actor links and biography revisions. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231190050 extends AbstractMigration
{
    /** A draft becomes immutable when its first placement is requested. */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS core_character_creation (
            character_id INT PRIMARY KEY REFERENCES core_npc(character_id) ON DELETE CASCADE,
            recipe JSONB NOT NULL, revision INT NOT NULL DEFAULT 1,
            creation_key UUID UNIQUE, requested_session UUID, playthrough_id UUID, base_formid VARCHAR(8), spawn_name VARCHAR(255),
            bound_rid VARCHAR(8), bound_session UUID
        )');
    }

    /** Removing placement keys would orphan actors in existing saves. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Preserve character placement identities.');
    }
}
