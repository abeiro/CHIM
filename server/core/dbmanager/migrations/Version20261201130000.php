<?php

/**
 * Adds core_oghma_update_rule: dynamic Oghma rules an author writes or overrides beside the bundled package.
 *
 * A row whose rule_id is a bundled rule's ID replaces that rule, or turns it
 * off when its status is "disabled"; any other row is an authored addition.
 * The rule column holds the same JSON object as one entry of the package's
 * rules.json, checked by OghmaUpdateRules before it is written. The bundled
 * package itself is never changed, so a newer package keeps every authored
 * row, and deleting a row returns to the bundled rule.
 *
 * Created only when missing; no existing row is touched, so a fresh install
 * and an upgrade end the same.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201130000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_oghma_update_rule for authored and overridden dynamic Oghma rules';
    }

    /**
     * Creates the table when missing; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_oghma_update_rule ('
            . 'rule_id TEXT NOT NULL, '
            . 'rule JSONB NOT NULL, '
            . "status TEXT NOT NULL DEFAULT 'active', "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_oghma_update_rule_pkey PRIMARY KEY (rule_id), '
            . "CONSTRAINT core_oghma_update_rule_status CHECK (status IN ('active', 'disabled')), "
            . "CONSTRAINT core_oghma_update_rule_object CHECK (jsonb_typeof(rule) = 'object' AND rule->>'id' = rule_id)"
            . ')'
        );
    }

    /**
     * Drops the table. Bundled rules are unaffected; authored rows are lost.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_oghma_update_rule');
    }
}
