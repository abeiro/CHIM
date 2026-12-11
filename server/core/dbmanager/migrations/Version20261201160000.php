<?php

/**
 * Records where each authored dynamic Oghma rule came from.
 *
 * A rule row is either written in the rule form (manual) or stored from an
 * uploaded rules file (import); the pages show those as Manual and Custom
 * beside the Stock (bundled) rules. Existing rows were all written before
 * this was kept and are marked manual. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201160000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Record whether an authored dynamic Oghma rule was written by hand or imported';
    }

    /**
     * Adds core_oghma_update_rule.origin (manual or import), manual for the rows already stored.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_oghma_update_rule ADD COLUMN IF NOT EXISTS origin TEXT NOT NULL DEFAULT 'manual'");
        $this->addSql(
            'ALTER TABLE core_oghma_update_rule DROP CONSTRAINT IF EXISTS core_oghma_update_rule_origin, '
            . "ADD CONSTRAINT core_oghma_update_rule_origin CHECK (origin IN ('manual', 'import'))"
        );
    }

    /**
     * Removes the origin column.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_oghma_update_rule DROP CONSTRAINT IF EXISTS core_oghma_update_rule_origin');
        $this->addSql('ALTER TABLE core_oghma_update_rule DROP COLUMN IF EXISTS origin');
    }
}
