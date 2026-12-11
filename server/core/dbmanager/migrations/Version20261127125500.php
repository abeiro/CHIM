<?php

/**
 * Maps five former absent stock IDLEs found in an official Dawnguard.esm master.
 *
 * Each record's editor ID and animation event are the row's existing donor
 * event, and each record has zero conditions. Only an untouched non-custom
 * pending absent seed row with that identity and event is updated. A mapped
 * row, a custom row, or any other authored qualification is left as stored.
 * Qualification stays pending. Gameplay is not verified.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127125500 extends AbstractMigration
{
    private const NOTE_ABSENT = 'Find a winning IDLE or prove an equivalent. No stock match.';

    private const NOTE_UNVERIFIED = 'Dawnguard.esm stock IDLE, zero conditions. Gameplay unverified.';

    public function getDescription(): string
    {
        return 'Map five untouched absent Dawnguard idle seeds and leave authored rows unchanged';
    }

    public function up(Schema $schema): void
    {
        $this->addSql(
            'UPDATE public.core_gesture_variant AS variant SET '
            . "record_match = 'editor_id', record_editor_id = variant.donor_event, plugin = 'Dawnguard.esm', "
            . 'local_form_id = seed.local_form_id, record_conditions = 0, enabled = TRUE, '
            . 'qualification_note = ?, updated_at = CURRENT_TIMESTAMP '
            . 'FROM (VALUES '
            . "('NervousDialogue', 'IdleDialogueMovingTalkA', 8::smallint, 'nervous_talk', '00018EFB'), "
            . "('NervousDialogue1', 'IdleDialogueMovingTalkB', 9::smallint, 'nervous_talk', '00018EFC'), "
            . "('NervousDialogue2', 'IdleDialogueMovingTalkC', 10::smallint, 'nervous_talk', '00018EFD'), "
            . "('NervousDialogue3', 'IdleDialogueMovingTalkD', 11::smallint, 'nervous_talk', '00018EFE'), "
            . "('HandOnChinGesture', 'IdleDialogueHandOnChinGesture', 36::smallint, 'hand_on_chin', '0000D287')"
            . ') AS seed(donor_identity, donor_event, donor_row, cue_key, local_form_id) '
            . 'WHERE NOT variant.is_custom AND variant.qualification_status = \'pending\' '
            . "AND variant.record_match = 'absent' AND NOT variant.enabled "
            . 'AND variant.plugin IS NULL AND variant.record_editor_id IS NULL '
            . 'AND variant.local_form_id IS NULL AND variant.record_conditions IS NULL '
            . 'AND variant.qualification_note = ? '
            . 'AND variant.donor_identity = seed.donor_identity AND variant.donor_event = seed.donor_event '
            . 'AND variant.donor_row = seed.donor_row AND variant.cue_key = seed.cue_key',
            [self::NOTE_UNVERIFIED, self::NOTE_ABSENT]
        );
    }

    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261127125500 cannot be reverted: rolling it back would erase later authored edits of these gesture rows.'
        );
    }
}
