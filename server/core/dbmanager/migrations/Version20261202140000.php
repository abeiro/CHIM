<?php

/**
 * Caps every playthrough at 128 offline narrator rows, retired ones included.
 *
 * Retired rows stay stored (so an older save's narrator can be shown again) and do not count towards the 32
 * active narrators; this hard total keeps them from growing without bound. The insert trigger now refuses a
 * row past either limit. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202140000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Cap offline narrator rows at 128 per playthrough, retired ones included';
    }

    /**
     * Replaces the insert limit with the active and total caps.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_narrator_authored_limit() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . 'BEGIN '
            . 'IF (SELECT COUNT(*) FROM core_narrator_authored WHERE playthrough_id = NEW.playthrough_id) >= 128 '
            . 'OR (NOT NEW.retired AND (SELECT COUNT(*) FROM core_narrator_authored WHERE playthrough_id = NEW.playthrough_id AND NOT retired) >= 32) THEN '
            . "RAISE EXCEPTION 'narrator limit' USING ERRCODE = 'check_violation'; "
            . 'END IF; '
            . 'RETURN NEW; '
            . 'END $$'
        );
    }

    /**
     * Restores the active-only limit of Version20261202130100.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_narrator_authored_limit() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . 'BEGIN '
            . 'IF NOT NEW.retired AND (SELECT COUNT(*) FROM core_narrator_authored WHERE playthrough_id = NEW.playthrough_id AND NOT retired) >= 32 THEN '
            . "RAISE EXCEPTION 'narrator limit' USING ERRCODE = 'check_violation'; "
            . 'END IF; '
            . 'RETURN NEW; '
            . 'END $$'
        );
    }
}
