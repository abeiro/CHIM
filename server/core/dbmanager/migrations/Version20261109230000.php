<?php

/** Stores the last load session used to reject stale automatic comments before generation. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261109230000 extends AbstractMigration
{
    /** Leaves existing playthroughs unchanged until they next load. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_playthrough ADD COLUMN IF NOT EXISTS companion_comment_session UUID DEFAULT NULL');
    }

    /** Removes only the transient session witness. */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_playthrough DROP COLUMN IF EXISTS companion_comment_session');
    }
}
