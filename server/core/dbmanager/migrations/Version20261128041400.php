<?php

/** Records one learned relationship change per immutable checkpoint. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128041400 extends AbstractMigration
{
    /** Describes the recorded history in the migration status list. */
    public function getDescription(): string
    {
        return 'Records learned relationship changes alongside save checkpoints.';
    }

    /** Adds history without rewriting the checkpoints referenced by existing saves. */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_relationship_checkpoint_change (
                token UUID PRIMARY KEY REFERENCES core_relationship_checkpoint(token) ON DELETE CASCADE,
                parent_token UUID CHECK (parent_token <> token),
                source_character_id INTEGER NOT NULL CHECK (source_character_id > 0),
                target_kind TEXT NOT NULL CHECK (target_kind IN ('player', 'npc')),
                target_character_id INTEGER,
                source TEXT NOT NULL CHECK (source = 'dialogue_evaluation'),
                before_affinity SMALLINT NOT NULL CHECK (before_affinity BETWEEN -100 AND 100),
                after_affinity SMALLINT NOT NULL CHECK (after_affinity BETWEEN -100 AND 100),
                before_type VARCHAR(50) NOT NULL,
                after_type VARCHAR(50) NOT NULL,
                CHECK ((target_kind = 'player' AND target_character_id IS NULL)
                    OR (target_kind = 'npc' AND target_character_id IS NOT NULL
                        AND target_character_id > 0 AND target_character_id <> source_character_id)),
                CHECK (before_affinity <> after_affinity OR before_type <> after_type)
            )
            SQL);
    }

    /** Removes recorded changes while preserving the save checkpoint data itself. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_relationship_checkpoint_change');
    }
}
