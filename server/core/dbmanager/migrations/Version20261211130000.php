<?php

/**
 * Lets a recorded checkpoint change name an extension as its source, beside dialogue evaluation.
 *
 * core()->relationship() offers a change toward the player through the same save checkpoints
 * the relationships worker uses (extension API 1.7.2); its history row says it came from an extension.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261211130000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow extension as a relationship checkpoint change source';
    }

    /**
     * Widens the source check.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_relationship_checkpoint_change '
            . 'DROP CONSTRAINT IF EXISTS core_relationship_checkpoint_change_source_check, '
            . "ADD CONSTRAINT core_relationship_checkpoint_change_source_check CHECK (source IN ('dialogue_evaluation', 'extension'))"
        );
    }

    /**
     * Restores the dialogue-only check; extension rows are removed first, their checkpoints stay.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_relationship_checkpoint_change WHERE source = 'extension'");
        $this->addSql(
            'ALTER TABLE core_relationship_checkpoint_change '
            . 'DROP CONSTRAINT IF EXISTS core_relationship_checkpoint_change_source_check, '
            . "ADD CONSTRAINT core_relationship_checkpoint_change_source_check CHECK (source = 'dialogue_evaluation')"
        );
    }
}
