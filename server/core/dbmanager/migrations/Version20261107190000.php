<?php

/** Stores the current companion reading and its turn fence for each playthrough. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261107190000 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE public.core_companion_reading ('
            . 'playthrough_id UUID PRIMARY KEY REFERENCES public.core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'state JSONB NOT NULL)');
    }

    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_companion_reading');
    }
}
