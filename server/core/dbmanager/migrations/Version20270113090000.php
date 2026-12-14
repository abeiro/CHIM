<?php

/**
 * Lets Dynamic Oghma rumors expire, be renewed, wait for the rumor judge, and be written by hand.
 *
 * core_oghma_update gains:
 * - expires_gamets: the game time a fact stops being read. NULL keeps the
 *   old behaviour: a fact is read for oghma.gameplay.rumors.max_age_days;
 * - the kind renew: a repeat of a live rumor extends it (expires_gamets) and
 *   may add witnesses (audience_tags). It points at its fact
 *   (parent_update_id), and a fact is renewed at most once per game day;
 * - manual facts: a rumor written by hand (source manual, kind fact) with its
 *   audience, read like a gameplay fact.
 * Unjudged rumors (status pending, or active with a severity and no verdict
 * yet) are found by a partial index; the rumor-judge worker reads it.
 *
 * Every change is additive and guarded, so a fresh install and an upgrade end the same and running it again
 * changes nothing. Existing rows keep their meaning: they have no expiry and no severity, so they are never judged.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270113090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add rumor lifetimes, renewals, unjudged rumors and manual rumors to core_oghma_update';
    }

    /**
     * Adds the column, widens the checks and adds the indexes when missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_oghma_update ADD COLUMN IF NOT EXISTS expires_gamets BIGINT NULL');

        // A renew row carries only its new expiry (and any new witnesses).
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_content');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_content '
            . 'CHECK (COALESCE(basic_text, basic_tags, advanced_text, advanced_tags, audience_tags) IS NOT NULL '
            . "OR (gameplay_kind = 'renew' AND expires_gamets IS NOT NULL))"
        );
        // Gameplay writes every kind; an author writes plain appends or rumors (facts); quest rules and the model neither.
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_gameplay');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_gameplay CHECK ('
            . "COALESCE(CASE source WHEN 'gameplay' THEN gameplay_kind IN ('knows', 'fact', 'spread', 'renew') "
            . "WHEN 'manual' THEN gameplay_kind IS NULL OR gameplay_kind = 'fact' "
            . 'ELSE gameplay_kind IS NULL END, false) '
            . "AND COALESCE(gameplay_kind IN ('spread', 'renew'), false) = (parent_update_id IS NOT NULL) "
            . 'AND (gameplay_kind IS NOT NULL OR (audience_tags IS NULL AND source_event_id IS NULL)))'
        );
        // One renewal per fact and game day.
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_oghma_update_renew_key ON core_oghma_update '
            . "(parent_update_id, (gamets / 10000000)) WHERE gameplay_kind = 'renew'"
        );
        // Finds the live rumor a repeat renews.
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_update_renew_lookup_idx ON core_oghma_update '
            . "(playthrough_id, (provenance ->> 'renew_key')) WHERE gameplay_kind = 'fact' AND jsonb_exists(provenance, 'renew_key')"
        );
        // The rumors the judge has not decided yet: pending ones, and active ones with a severity and no verdict.
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_update_unjudged_idx ON core_oghma_update (playthrough_id, update_id) '
            . "WHERE gameplay_kind = 'fact' AND status IN ('pending', 'active') AND jsonb_exists(provenance, 'severity') AND NOT jsonb_exists(provenance, 'judge')"
        );
        // Rumor reads find the facts a lifetime or a renewal keeps live.
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_update_lifetime_idx ON core_oghma_update (playthrough_id, expires_gamets) '
            . "WHERE expires_gamets IS NOT NULL AND status = 'active'"
        );
    }

    /**
     * Removes the rows only this migration allows and restores the earlier checks.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_oghma_update WHERE gameplay_kind = 'renew' OR (source = 'manual' AND gameplay_kind IS NOT NULL)");
        $this->addSql("UPDATE core_oghma_update SET status = 'suppressed' WHERE gameplay_kind IS NOT NULL AND status = 'pending'");
        $this->addSql('DROP INDEX IF EXISTS core_oghma_update_lifetime_idx');
        $this->addSql('DROP INDEX IF EXISTS core_oghma_update_unjudged_idx');
        $this->addSql('DROP INDEX IF EXISTS core_oghma_update_renew_lookup_idx');
        $this->addSql('DROP INDEX IF EXISTS core_oghma_update_renew_key');
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_gameplay');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_gameplay CHECK ('
            . "(source = 'gameplay') = (gameplay_kind IS NOT NULL) "
            . "AND (gameplay_kind IS NULL OR gameplay_kind IN ('knows', 'fact', 'spread')) "
            . "AND ((gameplay_kind = 'spread') = (parent_update_id IS NOT NULL)) "
            . "AND (gameplay_kind IS NOT NULL OR (audience_tags IS NULL AND source_event_id IS NULL)))"
        );
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_content');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_content '
            . 'CHECK (COALESCE(basic_text, basic_tags, advanced_text, advanced_tags, audience_tags) IS NOT NULL)'
        );
        $this->addSql('ALTER TABLE core_oghma_update DROP COLUMN IF EXISTS expires_gamets');
    }
}
