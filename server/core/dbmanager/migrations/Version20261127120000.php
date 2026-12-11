<?php

/**
 * Separates reviewed custom rows from existing donor rows in the gesture catalog.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127120000 extends AbstractMigration
{
    /** Describes the ownership change without changing any existing mapping. */
    public function getDescription(): string
    {
        return 'Reserve custom gesture keys and persist custom ownership';
    }

    /** Keeps all existing rows non-custom and refuses a collision in the reserved namespace. */
    public function up(Schema $schema): void
    {
        $this->addSql('LOCK TABLE public.core_gesture_variant IN ACCESS EXCLUSIVE MODE');
        $this->addSql('ALTER TABLE public.core_gesture_variant ADD COLUMN IF NOT EXISTS is_custom BOOLEAN NOT NULL DEFAULT FALSE');
        $this->addSql(<<<'SQL'
            DO $$
            BEGIN
                IF EXISTS (SELECT 1 FROM public.core_gesture_variant
                    WHERE NOT is_custom AND (donor_identity LIKE 'custom:%' OR donor_row BETWEEN 1001 AND 1128)) THEN
                    RAISE EXCEPTION 'Reserved custom gesture keys or rows already belong to existing variants';
                END IF;
                IF NOT EXISTS (SELECT 1 FROM pg_constraint
                    WHERE conrelid = 'public.core_gesture_variant'::regclass AND conname = 'core_gesture_variant_owner_check') THEN
                    ALTER TABLE public.core_gesture_variant ADD CONSTRAINT core_gesture_variant_owner_check CHECK (
                        (NOT is_custom AND donor_identity NOT LIKE 'custom:%' AND donor_row NOT BETWEEN 1001 AND 1128)
                        OR (is_custom AND donor_identity ~ '^custom:[A-Za-z0-9][A-Za-z0-9_.:-]{0,63}$'
                            AND donor_row BETWEEN 1001 AND 1128
                            AND record_match = 'equivalent' AND record_conditions IS NULL
                            AND plugin ~ '^[A-Za-z0-9][A-Za-z0-9 ._-]{0,118}\.(esm|esp|esl)$'
                            AND local_form_id ~ '^00[0-9A-F]{6}$' AND local_form_id <> '00000000'
                            AND record_editor_id ~ '^[A-Za-z_][A-Za-z0-9_]{0,63}$'
                            AND donor_event ~ '^[A-Za-z_][A-Za-z0-9_]{0,63}$'
                            AND char_length(qualification_note) <= 500)
                    );
                END IF;
            END
            $$;
            SQL);
    }

    /** Refuses to discard recorded ownership while custom variants exist. */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE public.core_gesture_variant IN ACCESS EXCLUSIVE MODE');
        $this->addSql(<<<'SQL'
            DO $$
            BEGIN
                IF EXISTS (SELECT 1 FROM public.core_gesture_variant WHERE is_custom) THEN
                    RAISE EXCEPTION 'Export and remove custom gesture variants before rolling back';
                END IF;
            END
            $$;
            SQL);
        $this->addSql('ALTER TABLE public.core_gesture_variant DROP CONSTRAINT core_gesture_variant_owner_check');
        $this->addSql('ALTER TABLE public.core_gesture_variant DROP COLUMN is_custom');
    }
}
