<?php

/**
 * Enables every existing gesture row that the enabled check already admits.
 *
 * The predicate matches Version20261127123000. Absent and rejected rows stay
 * disabled, the column default stays false, and created_at, updated_at,
 * qualification and record fields are left as stored.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127124500 extends AbstractMigration
{
    private const VALID_MAPPING = <<<'SQL'
        qualification_status <> 'rejected' AND record_match <> 'absent'
        AND cue_key ~ '^[a-z][a-z0-9_]{0,47}$'
        AND donor_identity ~ '^([A-Za-z][A-Za-z0-9_]{0,63}|custom:[A-Za-z0-9][A-Za-z0-9_.:-]{0,63})$'
        AND donor_event ~ '^[A-Za-z_][A-Za-z0-9_]{0,63}$'
        AND record_editor_id IS NOT NULL AND record_editor_id ~ '^[A-Za-z_][A-Za-z0-9_]{0,63}$'
        AND plugin IS NOT NULL AND plugin ~* '^[A-Za-z0-9][A-Za-z0-9 ._-]{0,118}\.(esm|esp|esl)$'
        AND local_form_id IS NOT NULL AND local_form_id ~ '^00[0-9A-F]{6}$' AND local_form_id <> '00000000'
        SQL;

    public function getDescription(): string
    {
        return 'Enable existing valid mapped gesture variants without rewriting absent rows';
    }

    public function up(Schema $schema): void
    {
        $this->addSql(
            'UPDATE public.core_gesture_variant SET enabled = TRUE WHERE NOT enabled AND '
            . self::VALID_MAPPING
        );
    }

    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261127124500 cannot be reverted: this one-time enable does not keep the previous enabled choice.'
        );
    }
}
