<?php

/** Preserve player routines and rewind only the ones an NPC manages. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270102083000 extends AbstractMigration {
    /** Existing editor entries belong to the player. */
    public function up(Schema $schema): void {
        // Some installations still enforce a database list. Preserve its existing choices.
        $this->addSql(<<<'SQL'
            DO $$
            DECLARE allowed text;
            BEGIN
                SELECT pg_get_expr(conbin, conrelid) INTO allowed FROM pg_constraint
                WHERE conrelid = 'core_action_receipt'::regclass AND conname = 'core_action_receipt_action';
                IF allowed IS NOT NULL THEN
                    ALTER TABLE core_action_receipt DROP CONSTRAINT core_action_receipt_action;
                    EXECUTE format('ALTER TABLE core_action_receipt ADD CONSTRAINT core_action_receipt_action CHECK ((%s)
                        OR action IN (''create_task'',''resolve_task'',''create_schedule'',''update_schedule'',''cancel_schedule'',''resume_schedule''))', allowed);
                END IF;
            END $$;
            SQL);
        $this->addSql("ALTER TABLE core_npc_schedule ADD origin TEXT NOT NULL DEFAULT 'author'
            CHECK (origin IN ('author','dialogue','background'))");
        $this->addSql("ALTER TABLE core_npc_schedule_save_mark ADD routines JSONB NOT NULL DEFAULT '[]'");
    }

    /** Refuse to discard ownership and retained history. */
    public function down(Schema $schema): void {
        $this->throwIrreversibleMigrationException('Removing schedule ownership would discard NPC history.');
    }
}
