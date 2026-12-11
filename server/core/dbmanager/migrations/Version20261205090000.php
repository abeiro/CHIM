<?php

/**
 * Adds Gameplay Dynamic Oghma: gameplay rows in core_oghma_update, the contact days and the worker's cursor.
 *
 * Gameplay Dynamic Oghma writes into the same append table as Quest Dynamic
 * Oghma, with source 'gameplay' and a kind:
 * - knows: a name tag on an NPC article level (someone met or knows that NPC);
 * - fact: a short line that only its audience (audience_tags) may read;
 * - spread: more audience tags for one fact (parent_update_id), added as game
 *   time passes (a rumor reaching a hold).
 * A row points at the context event that caused it (source_event_id) or, for
 * a death the game reported without an event, at its milestone, and goes with
 * it on a rewind. A knows edge is stored once per article, level and tag.
 *
 * core_oghma_gameplay_contact holds one row per pair of NPCs, kind of contact
 * (talk or party) and game day, so "talked on three days" is a count, and a
 * rewind removes the days that did not happen with their events.
 *
 * core_oghma_gameplay_state holds the worker's cursors for each playthrough.
 *
 * Every change is additive and guarded, so a fresh install and an upgrade end the same and running it again
 * changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261205090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add Gameplay Dynamic Oghma rows to core_oghma_update, core_oghma_gameplay_contact and core_oghma_gameplay_state';
    }

    /**
     * Adds the columns, constraints and tables when missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_oghma_update ADD COLUMN IF NOT EXISTS gameplay_kind TEXT NULL');
        $this->addSql('ALTER TABLE core_oghma_update ADD COLUMN IF NOT EXISTS audience_tags TEXT NULL');
        $this->addSql('ALTER TABLE core_oghma_update ADD COLUMN IF NOT EXISTS parent_update_id BIGINT NULL');
        $this->addSql('ALTER TABLE core_oghma_update ADD COLUMN IF NOT EXISTS source_event_id BIGINT NULL');

        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_source');
        $this->addSql(
            "ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_source CHECK (source IN ('rule', 'manual', 'model', 'gameplay'))"
        );
        // A spread row carries only audience tags.
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_content');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_content '
            . 'CHECK (COALESCE(basic_text, basic_tags, advanced_text, advanced_tags, audience_tags) IS NOT NULL)'
        );
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_gameplay');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_gameplay CHECK ('
            . "(source = 'gameplay') = (gameplay_kind IS NOT NULL) "
            . "AND (gameplay_kind IS NULL OR gameplay_kind IN ('knows', 'fact', 'spread')) "
            . "AND ((gameplay_kind = 'spread') = (parent_update_id IS NOT NULL)) "
            . "AND (gameplay_kind IS NOT NULL OR (audience_tags IS NULL AND source_event_id IS NULL)))"
        );
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_parent_fk');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_parent_fk FOREIGN KEY (parent_update_id) '
            . 'REFERENCES core_oghma_update (update_id) ON DELETE CASCADE'
        );
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_event_fk');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_event_fk FOREIGN KEY (source_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
        );
        // One knows edge per article, level and tag; a suppressed one stays and keeps it from coming back.
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_oghma_update_knows_key ON core_oghma_update '
            . "(playthrough_id, topic, COALESCE(basic_tags, ''), COALESCE(advanced_tags, '')) WHERE gameplay_kind = 'knows'"
        );
        // Each spread step of a fact (the hold, the factions, ...) is written once.
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_oghma_update_spread_key ON core_oghma_update '
            . "(parent_update_id, (provenance ->> 'step')) WHERE gameplay_kind = 'spread'"
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_update_event_idx ON core_oghma_update (source_event_id) WHERE source_event_id IS NOT NULL'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_update_fact_idx ON core_oghma_update (playthrough_id, gamets) '
            . "WHERE gameplay_kind = 'fact' AND status = 'active'"
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_oghma_gameplay_contact ('
            . 'playthrough_id UUID NOT NULL, '
            . 'a_character_id INT NOT NULL, '
            . 'b_character_id INT NOT NULL, '
            . 'kind TEXT NOT NULL, '
            . 'game_day BIGINT NOT NULL, '
            . 'source_event_id BIGINT NOT NULL, '
            . 'CONSTRAINT core_oghma_gameplay_contact_pkey PRIMARY KEY (playthrough_id, a_character_id, b_character_id, kind, game_day), '
            . "CONSTRAINT core_oghma_gameplay_contact_kind CHECK (kind IN ('talk', 'party')), "
            . 'CONSTRAINT core_oghma_gameplay_contact_pair CHECK (a_character_id > 0 AND a_character_id < b_character_id), '
            . 'CONSTRAINT core_oghma_gameplay_contact_day CHECK (game_day >= 0), '
            . 'CONSTRAINT core_oghma_gameplay_contact_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_oghma_gameplay_contact_event_fk FOREIGN KEY (source_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_gameplay_contact_event_idx ON core_oghma_gameplay_contact (source_event_id)'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_oghma_gameplay_state ('
            . 'playthrough_id UUID NOT NULL, '
            . 'last_event_id BIGINT NOT NULL DEFAULT 0, '
            . 'last_milestone_id BIGINT NOT NULL DEFAULT 0, '
            . 'last_relationship_change_id BIGINT NOT NULL DEFAULT 0, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_oghma_gameplay_state_pkey PRIMARY KEY (playthrough_id), '
            . 'CONSTRAINT core_oghma_gameplay_state_cursor CHECK (last_event_id >= 0 AND last_milestone_id >= 0 AND last_relationship_change_id >= 0), '
            . 'CONSTRAINT core_oghma_gameplay_state_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
    }

    /**
     * Removes the gameplay rows, tables, columns and constraints, restoring the quest-only shape.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_oghma_gameplay_state');
        $this->addSql('DROP TABLE IF EXISTS core_oghma_gameplay_contact');
        $this->addSql("DELETE FROM core_oghma_update WHERE source = 'gameplay'");
        $this->addSql('DROP INDEX IF EXISTS core_oghma_update_fact_idx');
        $this->addSql('DROP INDEX IF EXISTS core_oghma_update_event_idx');
        $this->addSql('DROP INDEX IF EXISTS core_oghma_update_spread_key');
        $this->addSql('DROP INDEX IF EXISTS core_oghma_update_knows_key');
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_event_fk');
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_parent_fk');
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_gameplay');
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_content');
        $this->addSql(
            'ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_content '
            . 'CHECK (COALESCE(basic_text, basic_tags, advanced_text, advanced_tags) IS NOT NULL)'
        );
        $this->addSql('ALTER TABLE core_oghma_update DROP CONSTRAINT IF EXISTS core_oghma_update_source');
        $this->addSql("ALTER TABLE core_oghma_update ADD CONSTRAINT core_oghma_update_source CHECK (source IN ('rule', 'manual', 'model'))");
        $this->addSql('ALTER TABLE core_oghma_update DROP COLUMN IF EXISTS source_event_id');
        $this->addSql('ALTER TABLE core_oghma_update DROP COLUMN IF EXISTS parent_update_id');
        $this->addSql('ALTER TABLE core_oghma_update DROP COLUMN IF EXISTS audience_tags');
        $this->addSql('ALTER TABLE core_oghma_update DROP COLUMN IF EXISTS gameplay_kind');
    }
}
