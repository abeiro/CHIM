<?php

/** Keep profile pictures separate from the player's authored biography revision. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270307090000 extends AbstractMigration
{
    /** A deleted gallery picture always falls back to the next available portrait. */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_playthrough
            ADD COLUMN player_portrait_image_id VARCHAR(36) REFERENCES core_soulgaze_image(image_id) ON DELETE SET NULL,
            ADD COLUMN player_portrait_override_id VARCHAR(36) REFERENCES core_soulgaze_image(image_id) ON DELETE SET NULL,
            ADD COLUMN player_portrait_signature VARCHAR(256) NOT NULL DEFAULT '',
            ADD COLUMN player_portrait_refresh BOOLEAN NOT NULL DEFAULT FALSE");
        $this->addSql("ALTER TABLE core_soulgaze_image DROP CONSTRAINT core_soulgaze_image_source_check,
            ADD CONSTRAINT core_soulgaze_image_source_check CHECK (source IN
            ('scene','capture','portrait','action','upload','reimagine','animate','perception','player'))");
    }

    /** Keep the pictures as uploads on rollback. */
    public function down(Schema $schema): void
    {
        $this->addSql("UPDATE core_soulgaze_image SET source = 'upload' WHERE source = 'player'");
        $this->addSql("ALTER TABLE core_soulgaze_image DROP CONSTRAINT core_soulgaze_image_source_check,
            ADD CONSTRAINT core_soulgaze_image_source_check CHECK (source IN
            ('scene','capture','portrait','action','upload','reimagine','animate','perception'))");
        $this->addSql('ALTER TABLE core_playthrough DROP COLUMN player_portrait_image_id,
            DROP COLUMN player_portrait_override_id, DROP COLUMN player_portrait_signature, DROP COLUMN player_portrait_refresh');
    }
}
