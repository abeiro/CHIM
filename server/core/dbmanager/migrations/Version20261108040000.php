<?php

/** Adds a bounded open-exchange marker to the existing dialogue request rows. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261108040000 extends AbstractMigration
{
    /** Historical requests are closed by default. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_dialogue_request ADD rechat_open BOOLEAN NOT NULL DEFAULT FALSE');
        $this->addSql('CREATE UNIQUE INDEX core_dialogue_request_open_rechat ON core_dialogue_request (rechat_open) WHERE rechat_open');
    }

    /** Removes only the exchange marker and its index. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX core_dialogue_request_open_rechat');
        $this->addSql('ALTER TABLE core_dialogue_request DROP rechat_open');
    }
}
