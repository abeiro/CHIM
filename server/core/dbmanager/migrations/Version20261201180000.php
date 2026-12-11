<?php

/**
 * Keeps an author's Enabled choice for a gesture variant apart from the stock catalog row.
 *
 * core_gesture_variant now keeps only the stock default: on for a valid
 * mapped idle that is not rejected, off otherwise. An author's switch is a
 * row of core_gesture_variant_choice (by donor_identity), which overrides
 * that default and is removed when the author switches back to it. Choices an
 * author already made are moved there first, so nothing they set changes.
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201180000 extends AbstractMigration
{
    // The stock default, exactly as Version20261127124500 set it and core_gesture_variant_enabled_check admits it:
    // a valid mapped, not rejected row is on, every other row off.
    private const STOCK_DEFAULT = <<<'SQL'
        (qualification_status <> 'rejected' AND record_match <> 'absent'
        AND cue_key ~ '^[a-z][a-z0-9_]{0,47}$'
        AND donor_identity ~ '^([A-Za-z][A-Za-z0-9_]{0,63}|custom:[A-Za-z0-9][A-Za-z0-9_.:-]{0,63})$'
        AND donor_event ~ '^[A-Za-z_][A-Za-z0-9_]{0,63}$'
        AND record_editor_id IS NOT NULL AND record_editor_id ~ '^[A-Za-z_][A-Za-z0-9_]{0,63}$'
        AND plugin IS NOT NULL AND plugin ~* '^[A-Za-z0-9][A-Za-z0-9 ._-]{0,118}\.(esm|esp|esl)$'
        AND local_form_id IS NOT NULL AND local_form_id ~ '^00[0-9A-F]{6}$' AND local_form_id <> '00000000')
        SQL;

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Keep gesture Enabled choices apart from the stock catalog rows';
    }

    /**
     * Creates core_gesture_variant_choice, moves existing choices into it and puts the stock rows back to their default.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_gesture_variant_choice ('
            . 'donor_identity TEXT PRIMARY KEY, enabled BOOLEAN NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)'
        );
        $this->addSql(
            'INSERT INTO core_gesture_variant_choice (donor_identity, enabled, updated_at) '
            . 'SELECT donor_identity, enabled, updated_at FROM core_gesture_variant '
            . 'WHERE NOT is_custom AND donor_row BETWEEN 1 AND 36 AND enabled <> ' . self::STOCK_DEFAULT . ' '
            . 'ON CONFLICT (donor_identity) DO NOTHING'
        );
        $this->addSql(
            'UPDATE core_gesture_variant SET enabled = ' . self::STOCK_DEFAULT . ' '
            . 'WHERE NOT is_custom AND donor_row BETWEEN 1 AND 36 AND enabled <> ' . self::STOCK_DEFAULT
        );
    }

    /**
     * Writes each choice back onto its catalog row, then drops the choice table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'UPDATE core_gesture_variant v SET enabled = c.enabled FROM core_gesture_variant_choice c '
            . 'WHERE c.donor_identity = v.donor_identity AND (NOT c.enabled OR v.donor_identity IN ('
            . 'SELECT g.donor_identity FROM core_gesture_variant g WHERE ' . self::STOCK_DEFAULT . '))'
        );
        $this->addSql('DROP TABLE IF EXISTS core_gesture_variant_choice');
    }
}
