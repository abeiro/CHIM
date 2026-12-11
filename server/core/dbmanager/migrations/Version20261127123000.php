<?php

/** Allows an explicit opt-in for a valid idle mapping while preserving qualification. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127123000 extends AbstractMigration
{
    public function getDescription(): string
    {
        return 'Allow valid enabled gesture mappings regardless of pending qualification';
    }

    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_gesture_variant DROP CONSTRAINT core_gesture_variant_enabled_check');
        $this->addSql(<<<'SQL'
            ALTER TABLE public.core_gesture_variant ADD CONSTRAINT core_gesture_variant_enabled_check CHECK (
                NOT enabled OR (
                    qualification_status <> 'rejected' AND record_match <> 'absent'
                    AND cue_key ~ '^[a-z][a-z0-9_]{0,47}$'
                    AND donor_identity ~ '^([A-Za-z][A-Za-z0-9_]{0,63}|custom:[A-Za-z0-9][A-Za-z0-9_.:-]{0,63})$'
                    AND donor_event ~ '^[A-Za-z_][A-Za-z0-9_]{0,63}$'
                    AND record_editor_id IS NOT NULL AND record_editor_id ~ '^[A-Za-z_][A-Za-z0-9_]{0,63}$'
                    AND plugin IS NOT NULL AND plugin ~* '^[A-Za-z0-9][A-Za-z0-9 ._-]{0,118}\.(esm|esp|esl)$'
                    AND local_form_id IS NOT NULL AND local_form_id ~ '^00[0-9A-F]{6}$' AND local_form_id <> '00000000'
                )
            )
            SQL);
    }

    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_gesture_variant DROP CONSTRAINT core_gesture_variant_enabled_check');
        $this->addSql(<<<'SQL'
            ALTER TABLE public.core_gesture_variant ADD CONSTRAINT core_gesture_variant_enabled_check CHECK (
                NOT enabled OR (qualification_status = 'qualified' AND record_match <> 'absent' AND local_form_id IS NOT NULL)
            )
            SQL);
    }
}
