<?php

/**
 * Adds the global vanilla gesture catalog (core_gesture_variant) with the 36 donor variants, all disabled.
 *
 * The donor is Dwemer-Dynamics/HerikaServer 47eaae92c63b1e94ced94fb2139e865acffa9583,
 * lib/data_functions.php, the active array of GetAnimationHex. The stock records
 * come from an offline scan of Skyrim Special Edition's Skyrim.esm; which record
 * wins in a load order and how the behavior graph plays it are not checked yet,
 * so every variant is pending and disabled until it has been tried in the game.
 *
 * Rows are only added when their donor_identity is missing. Running this again,
 * or upgrading a database that already has the table, never overwrites what an
 * author changed (enabled, qualification, a record found later). down() refuses
 * once any variant was qualified, rejected or enabled, so that work is not lost.
 * See core/entities/GESTURE_CATALOG.md.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261122203000 extends AbstractMigration
{
    private const NOTE_PLAIN = 'Verify winning record, speech overlap and natural exit.';
    private const NOTE_PROP = 'Verify prop or activity requirements and whether it can run alone during speech.';
    private const NOTE_EVENT_ONLY = 'Event match only. Verify dialogue conditions and return to normal.';
    private const NOTE_ABSENT = 'Find a winning IDLE or prove an equivalent. No stock match.';
    private const NOTE_APPLAUSE = 'Verify individual record conditions, playback and natural exit.';

    // Row, donor identity, donor event, cue, record match, record EditorID, Skyrim.esm local FormID, record conditions, note.
    private const VARIANTS = [
        [1, 'ArmsCrossed', 'IdleExamine', 'arms_crossed', 'editor_id', 'IdleExamine', '00075C3D', 2, self::NOTE_PLAIN],
        [2, 'PointClose', 'IdlePointClose', 'point_hand', 'editor_id', 'IdlePointClose', '000FFA0C', 0, self::NOTE_PLAIN],
        [3, 'HandsBehindBack', 'IdleHandsBehindBack', 'hands_behind_back', 'editor_id', 'IdleHandsBehindBack', '000B240A', 0, self::NOTE_PLAIN],
        [4, 'ApplauseSarcastic', 'IdleApplaudSarcastic', 'applause_sarcastic', 'editor_id', 'IdleApplaudSarcastic', '000E9312', 2,
            'Donor marks continuous. Verify loop exit and record conditions.'],
        [5, 'WaveHand', 'IdleWave', 'wave_hand', 'editor_id', 'IdleWave', '0003EA32', 0, self::NOTE_PLAIN],
        [6, 'Nervous', 'IdleNervous', 'nervous', 'editor_id', 'IdleNervous', '0010ACB1', 0, self::NOTE_PLAIN],
        [7, 'ArmsRaised', 'IdleSurrender', 'hands_up', 'editor_id', 'IdleSurrender', '00105D47', 0,
            'Potential held pose. Verify natural return while speaking and after interruption.'],
        [8, 'NervousDialogue', 'IdleDialogueMovingTalkA', 'nervous_talk', 'absent', null, null, null, self::NOTE_ABSENT],
        [9, 'NervousDialogue1', 'IdleDialogueMovingTalkB', 'nervous_talk', 'absent', null, null, null, self::NOTE_ABSENT],
        [10, 'NervousDialogue2', 'IdleDialogueMovingTalkC', 'nervous_talk', 'absent', null, null, null, self::NOTE_ABSENT],
        [11, 'NervousDialogue3', 'IdleDialogueMovingTalkD', 'nervous_talk', 'absent', null, null, null, self::NOTE_ABSENT],
        [12, 'Cheer', 'SpectatorCheer', 'cheer', 'editor_id', 'SpectatorCheer', '00066374', 1, self::NOTE_PLAIN],
        [13, 'ComeThisWay', 'IdleComeThisWay', 'come_this_way', 'editor_id', 'IdleComeThisWay', '000F6CCF', 0, self::NOTE_PLAIN],
        [14, 'SarcasticMove', 'IdleDialogueExpressiveStart', 'sarcastic_move', 'event_only', 'TalkingExpressive', '0002A060', 1, self::NOTE_EVENT_ONLY],
        [15, 'Applause1', 'IdleApplaud2', 'applause', 'editor_id', 'IdleApplaud2', '000D8730', 2, self::NOTE_APPLAUSE],
        [16, 'Applause2', 'IdleApplaud3', 'applause', 'editor_id', 'IdleApplaud3', '000D8731', 2, self::NOTE_APPLAUSE],
        [17, 'Applause3', 'IdleApplaud4', 'applause', 'editor_id', 'IdleApplaud4', '000D8732', 2, self::NOTE_APPLAUSE],
        [18, 'Applause4', 'IdleApplaud5', 'applause', 'editor_id', 'IdleApplaud5', '000D8733', 2, self::NOTE_APPLAUSE],
        [19, 'DrinkPotion', 'IdleDrinkPotion', 'drink_potion', 'editor_id', 'IdleDrinkPotion', '000D33B0', 0,
            'Donor cautions against concurrent speech. Verify prop and speech interaction.'],
        [20, 'PointFar', 'IdlePointFar_01', 'point_far', 'editor_id', 'IdlePointFar_01', '000B8F1E', 0, self::NOTE_PLAIN],
        [21, 'PointFar2', 'IdlePointFar_02', 'point_far', 'editor_id', 'IdlePointFar_02', '000B8F1F', 0, self::NOTE_PLAIN],
        [22, 'GiveSomething', 'IdleGive', 'give_something', 'editor_id', 'IdleGive', '000B5E20', 0, self::NOTE_PROP],
        [23, 'TakeSomething', 'IdleTake', 'take_something', 'editor_id', 'IdleTake', '000B5E1F', 0, self::NOTE_PROP],
        [24, 'Salute', 'IdleSalute', 'salute', 'editor_id', 'IdleSalute', '000B240C', 0, self::NOTE_PLAIN],
        [25, 'CleanSweat', 'IdleWipeBrow', 'clean_sweat', 'editor_id', 'IdleWipeBrow', '000977EC', 0, self::NOTE_PLAIN],
        [26, 'NoteRead', 'IdleNoteRead', 'note_read', 'editor_id', 'IdleNoteRead', '00089975', 2, self::NOTE_PROP],
        [27, 'LookFar', 'IdleLookFar', 'look_far', 'editor_id', 'IdleLookFar', '00075C62', 2, self::NOTE_PLAIN],
        [28, 'Laugh', 'IdleLaugh', 'laugh', 'editor_id', 'IdleLaugh', '00075C5F', 0, self::NOTE_PLAIN],
        [29, 'CleanSword', 'IdleCleanSword', 'clean_sword', 'editor_id', 'IdleCleanSword', '0003EA33', 3, self::NOTE_PROP],
        [30, 'WarmArms', 'IdleWarmArms', 'warm_arms', 'editor_id', 'IdleWarmArms', '00019793', 2, self::NOTE_PLAIN],
        [31, 'Positive', 'LooseDialogueResponsePositive', 'positive_response', 'editor_id', 'LooseDialogueResponsePositive', '00058B45', 0, self::NOTE_PLAIN],
        [32, 'Negative', 'LooseDialogueResponseNegative', 'negative_response', 'editor_id', 'LooseDialogueResponseNegative', '00058B46', 0, self::NOTE_PLAIN],
        [33, 'HappyDialogue', 'IdleDialogueHappyStart', 'happy_talk', 'event_only', 'TalkingHappy', '00058E96', 3, self::NOTE_EVENT_ONLY],
        [34, 'AngryDialogue', 'IdleDialogueAngryStart', 'angry_talk', 'event_only', 'TalkingAngry', '0005654C', 3, self::NOTE_EVENT_ONLY],
        [35, 'Agitated', 'IdleCiceroAgitated', 'agitated', 'editor_id', 'IdleCiceroAgitated', '00103655', 0, self::NOTE_PLAIN],
        [36, 'HandOnChinGesture', 'IdleDialogueHandOnChinGesture', 'hand_on_chin', 'absent', null, null, null, self::NOTE_ABSENT],
    ];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the global vanilla gesture catalog core_gesture_variant with 36 disabled donor variants';
    }

    /**
     * Creates the table, its checks and indexes when missing, then adds the donor variants that are missing.
     *
     * The checks keep a variant without a stock record from being enabled, and
     * an enabled variant from being anything but qualified.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_gesture_variant ('
            . 'id BIGSERIAL NOT NULL, cue_key TEXT NOT NULL, donor_identity TEXT NOT NULL, donor_row SMALLINT NOT NULL, '
            . 'donor_event TEXT NOT NULL, record_match TEXT NOT NULL, record_editor_id TEXT DEFAULT NULL, '
            . 'plugin TEXT DEFAULT NULL, local_form_id TEXT DEFAULT NULL, record_conditions SMALLINT DEFAULT NULL, '
            . "qualification_status TEXT NOT NULL DEFAULT 'pending', qualification_note TEXT NOT NULL DEFAULT '', "
            . 'enabled BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (id), '
            . "CONSTRAINT core_gesture_variant_cue_check CHECK (cue_key ~ '^[a-z][a-z0-9_]{0,47}$'), "
            . 'CONSTRAINT core_gesture_variant_row_check CHECK (donor_row > 0), '
            . "CONSTRAINT core_gesture_variant_match_check CHECK (record_match IN ('editor_id', 'event_only', 'equivalent', 'absent')), "
            . "CONSTRAINT core_gesture_variant_status_check CHECK (qualification_status IN ('pending', 'qualified', 'rejected')), "
            . "CONSTRAINT core_gesture_variant_form_check CHECK (local_form_id IS NULL OR local_form_id ~ '^[0-9A-F]{8}$'), "
            . 'CONSTRAINT core_gesture_variant_conditions_check CHECK (record_conditions IS NULL OR record_conditions >= 0), '
            . "CONSTRAINT core_gesture_variant_record_check CHECK ((record_match = 'absent') = (local_form_id IS NULL) "
            . 'AND (plugin IS NULL) = (local_form_id IS NULL) AND (record_editor_id IS NULL) = (local_form_id IS NULL)), '
            . "CONSTRAINT core_gesture_variant_enabled_check CHECK (NOT enabled OR (qualification_status = 'qualified' "
            . "AND record_match <> 'absent' AND local_form_id IS NOT NULL))"
            . ')'
        );
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_gesture_variant_donor_idx ON core_gesture_variant (donor_identity)');
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_gesture_variant_row_idx ON core_gesture_variant (donor_row)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_gesture_variant_cue_idx ON core_gesture_variant (cue_key)');

        $values = [];
        $parameters = [];
        foreach (self::VARIANTS as [$row, $donor, $event, $cue, $match, $editorId, $formId, $conditions, $note]) {
            $values[] = '(?, ?, ?, ?, ?, ?, ?, ?, ?, ?)';
            array_push(
                $parameters,
                $cue,
                $donor,
                $row,
                $event,
                $match,
                $editorId,
                $formId === null ? null : 'Skyrim.esm',
                $formId,
                $conditions,
                $note
            );
        }
        // An existing donor_identity keeps every column as the author left it.
        $this->addSql(
            'INSERT INTO core_gesture_variant (cue_key, donor_identity, donor_row, donor_event, record_match, '
            . 'record_editor_id, plugin, local_form_id, record_conditions, qualification_note) VALUES '
            . implode(', ', $values)
            . ' ON CONFLICT (donor_identity) DO NOTHING',
            $parameters
        );
    }

    /**
     * Drops the catalog, but refuses once any variant was qualified, rejected or enabled.
     */
    public function down(Schema $schema): void
    {
        $exists = $this->connection->fetchOne("SELECT to_regclass('core_gesture_variant') IS NOT NULL");
        $authored = $exists
            ? (int) $this->connection->fetchOne(
                "SELECT COUNT(*) FROM core_gesture_variant WHERE enabled OR qualification_status <> 'pending'"
            )
            : 0;
        $this->abortIf($authored > 0, "{$authored} gesture variants carry in-game qualification; export them before undoing this migration.");
        $this->addSql('DROP TABLE IF EXISTS core_gesture_variant');
    }
}
