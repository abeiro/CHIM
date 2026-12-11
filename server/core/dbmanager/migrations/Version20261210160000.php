<?php

/**
 * Adds what extension API 1.6 keeps about talking to the game: pushes and their results, and scoped NPC overrides.
 *
 * core_extension_request holds every push an extension sends to the game
 * (game()->notify, comment, startTurn, runAction, sendModEvent, overrides),
 * one row each. The rows give the per-extension rates, the action cooldowns,
 * the delayed pushes the extension-events worker sends later, the pending
 * turns the game asks for with dialogue.extension_turn, and the pending
 * actions the game answers on /api/v1/extensions/action-result.
 *
 * core_extension_override holds the overrides (mute, busy, listen_distance,
 * comment_cooldown) that are on for an NPC in one load session, whether the
 * server began them or the game reported them. A new load session makes the
 * older rows meaningless; they are removed with their playthrough.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261210160000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add extension game pushes and NPC overrides';
    }

    /**
     * Creates core_extension_request and core_extension_override with their indexes.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_extension_request ('
            . 'request_id UUID PRIMARY KEY, '
            . 'extension_id TEXT NOT NULL, '
            . "kind TEXT NOT NULL CHECK (kind IN ('notify', 'comment', 'turn', 'action', 'mod_event', 'override')), "
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'character_id INTEGER DEFAULT NULL, '
            . 'action TEXT DEFAULT NULL, '
            . "params JSONB NOT NULL DEFAULT '{}', "
            . "status TEXT NOT NULL CHECK (status IN ('scheduled', 'sent', 'dropped', 'used', 'succeeded', 'failed', 'skipped', 'unknown', 'expired')), "
            . 'detail TEXT DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'due_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'completed_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_extension_request_rate ON core_extension_request (extension_id, kind, created_at)');
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_extension_request_cooldown ON core_extension_request (extension_id, action, character_id, created_at) '
            . "WHERE kind = 'action'"
        );
        $this->addSql("CREATE INDEX IF NOT EXISTS core_extension_request_due ON core_extension_request (due_at) WHERE status = 'scheduled'");
        $this->addSql('CREATE INDEX IF NOT EXISTS core_extension_request_playthrough ON core_extension_request (playthrough_id)');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_extension_override ('
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'scope_id TEXT NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . "override_key TEXT NOT NULL CHECK (override_key IN ('mute', 'busy', 'listen_distance', 'comment_cooldown')), "
            . 'value TEXT NOT NULL, '
            . "source TEXT NOT NULL CHECK (source IN ('server', 'game')), "
            . 'extension_id TEXT DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (session_id, scope_id, character_id, override_key)'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_extension_override_playthrough ON core_extension_override (playthrough_id)');
    }

    /**
     * Drops both tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_extension_override');
        $this->addSql('DROP TABLE IF EXISTS core_extension_request');
    }
}
