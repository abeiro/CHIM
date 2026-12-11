<?php

/**
 * Adds the trigger rule tables (F31) and the director moment table (F15).
 *
 * See managers/TriggerManager/README.md for what each row means.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261208230000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_trigger_rule, core_trigger_fire and core_director_moment';
    }

    /**
     * Creates the three tables and their read indexes; running it again changes nothing.
     *
     * Rules are global. A fire and a moment belong to one playthrough and one
     * load session, and go with their playthrough. A rule scoped to an NPC goes
     * with that NPC. A fire keeps its rule; a moment keeps its fire only while
     * the fire exists.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_trigger_rule ('
            . 'id SERIAL NOT NULL, '
            . 'name VARCHAR(120) NOT NULL, '
            . 'enabled BOOLEAN NOT NULL DEFAULT TRUE, '
            . 'trigger_on VARCHAR(120) NOT NULL, '
            . "conditions JSONB NOT NULL DEFAULT '[]'::jsonb, "
            . 'npc_character_id INTEGER NULL, '
            . 'location_text VARCHAR(120) NULL, '
            . 'hour_from SMALLINT NULL, '
            . 'hour_to SMALLINT NULL, '
            . 'chance SMALLINT NOT NULL DEFAULT 100, '
            . 'cooldown_seconds INTEGER NOT NULL DEFAULT 600, '
            . "cooldown_scope VARCHAR(16) NOT NULL DEFAULT 'rule', "
            . 'priority SMALLINT NOT NULL DEFAULT 0, '
            . 'action VARCHAR(32) NOT NULL, '
            . 'action_text TEXT NOT NULL, '
            . 'wait_seconds INTEGER NOT NULL DEFAULT 120, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT NOW(), '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT NOW(), '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_trigger_rule_name CHECK (CHAR_LENGTH(name) BETWEEN 1 AND 120), '
            . 'CONSTRAINT core_trigger_rule_trigger_on CHECK (CHAR_LENGTH(trigger_on) BETWEEN 1 AND 120), '
            . "CONSTRAINT core_trigger_rule_conditions CHECK (jsonb_typeof(conditions) = 'array'), "
            . 'CONSTRAINT core_trigger_rule_hours CHECK ((hour_from IS NULL AND hour_to IS NULL) OR '
            . '(hour_from BETWEEN 0 AND 23 AND hour_to BETWEEN 0 AND 23)), '
            . 'CONSTRAINT core_trigger_rule_chance CHECK (chance BETWEEN 1 AND 100), '
            . 'CONSTRAINT core_trigger_rule_cooldown CHECK (cooldown_seconds BETWEEN 0 AND 604800), '
            . "CONSTRAINT core_trigger_rule_cooldown_scope CHECK (cooldown_scope IN ('rule', 'npc', 'location')), "
            . 'CONSTRAINT core_trigger_rule_priority CHECK (priority BETWEEN -100 AND 100), '
            . "CONSTRAINT core_trigger_rule_action CHECK (action IN ('narrator_line', 'npc_comment', 'scene', 'npc_task')), "
            . 'CONSTRAINT core_trigger_rule_text CHECK (CHAR_LENGTH(action_text) BETWEEN 1 AND 1000), '
            . 'CONSTRAINT core_trigger_rule_wait CHECK (wait_seconds BETWEEN 10 AND 600), '
            . 'CONSTRAINT core_trigger_rule_npc_fk FOREIGN KEY (npc_character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_trigger_rule_trigger_idx ON core_trigger_rule (trigger_on) WHERE enabled');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_trigger_fire ('
            . 'id BIGSERIAL NOT NULL, '
            . 'rule_id INTEGER NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'cooldown_key VARCHAR(200) NOT NULL, '
            . 'character_id INTEGER NULL, '
            . 'event_id BIGINT NULL, '
            . 'action VARCHAR(32) NOT NULL, '
            . 'text TEXT NOT NULL, '
            . 'priority SMALLINT NOT NULL DEFAULT 0, '
            . "status VARCHAR(16) NOT NULL DEFAULT 'waiting', "
            . 'reason VARCHAR(200) NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'expires_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'used_at TIMESTAMP(6) WITH TIME ZONE NULL, '
            . 'PRIMARY KEY (id), '
            . "CONSTRAINT core_trigger_fire_action CHECK (action IN ('narrator_line', 'npc_comment', 'scene', 'npc_task')), "
            . "CONSTRAINT core_trigger_fire_status CHECK (status IN ('waiting', 'used', 'done', 'dropped')), "
            . 'CONSTRAINT core_trigger_fire_text CHECK (CHAR_LENGTH(text) BETWEEN 1 AND 1000), '
            . 'CONSTRAINT core_trigger_fire_time CHECK (expires_at >= created_at), '
            . 'CONSTRAINT core_trigger_fire_rule_fk FOREIGN KEY (rule_id) '
            . 'REFERENCES core_trigger_rule (id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_trigger_fire_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_trigger_fire_cooldown_idx '
            . 'ON core_trigger_fire (rule_id, cooldown_key, created_at)'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_trigger_fire_waiting_idx '
            . "ON core_trigger_fire (playthrough_id, session_id, action, expires_at) WHERE status = 'waiting'"
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_trigger_fire_recent_idx ON core_trigger_fire (created_at)');

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_director_moment ('
            . 'id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'source VARCHAR(16) NOT NULL, '
            . 'fire_id BIGINT NULL, '
            . 'judged BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'status VARCHAR(16) NOT NULL, '
            . "roster JSONB NOT NULL DEFAULT '[]'::jsonb, "
            . 'direction TEXT NULL, '
            . 'reason VARCHAR(200) NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'expires_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'claimed_at TIMESTAMP(6) WITH TIME ZONE NULL, '
            . 'PRIMARY KEY (id), '
            . "CONSTRAINT core_director_moment_source CHECK (source IN ('rule', 'judgement')), "
            . "CONSTRAINT core_director_moment_status CHECK (status IN ('offered', 'claimed', 'declined')), "
            . "CONSTRAINT core_director_moment_roster CHECK (jsonb_typeof(roster) = 'array'), "
            . 'CONSTRAINT core_director_moment_direction CHECK (direction IS NULL OR CHAR_LENGTH(direction) BETWEEN 1 AND 1000), '
            . "CONSTRAINT core_director_moment_offer CHECK (status = 'declined' OR direction IS NOT NULL), "
            . 'CONSTRAINT core_director_moment_time CHECK (expires_at >= created_at), '
            . 'CONSTRAINT core_director_moment_fire_fk FOREIGN KEY (fire_id) '
            . 'REFERENCES core_trigger_fire (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_director_moment_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_director_moment_recent_idx '
            . 'ON core_director_moment (playthrough_id, created_at)'
        );
    }

    /**
     * Drops the three tables and their indexes.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_director_moment');
        $this->addSql('DROP TABLE IF EXISTS core_trigger_fire');
        $this->addSql('DROP TABLE IF EXISTS core_trigger_rule');
    }
}
