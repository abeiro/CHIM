<?php

/**
 * Provides application-facing reads and revision-checked edits of the relationship an author configured
 * for one directed character pair in one playthrough.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\RelationshipConfigDAO;
use Chevo\Core\Entities\Base\AbstractRelationshipConfig;

class RelationshipConfig extends AbstractRelationshipConfig
{
    // The outcome of a read or an edit.
    public const ACCEPTED = RelationshipConfigDAO::ACCEPTED;
    public const REJECTED = RelationshipConfigDAO::REJECTED;

    // What an edit accepts: text limits in characters (Unicode code points), the affinity range and the types.
    public const RELATION_DETAIL_MAX_LENGTH = RelationshipConfigDAO::RELATION_DETAIL_MAX_LENGTH;
    public const CUSTOM_INFO_MAX_LENGTH = RelationshipConfigDAO::CUSTOM_INFO_MAX_LENGTH;
    public const PRIVATE_NOTES_MAX_LENGTH = RelationshipConfigDAO::PRIVATE_NOTES_MAX_LENGTH;
    public const AFFINITY_MIN = RelationshipConfigDAO::AFFINITY_MIN;
    public const AFFINITY_MAX = RelationshipConfigDAO::AFFINITY_MAX;
    public const DEFAULT_AFFINITY = RelationshipConfigDAO::DEFAULT_AFFINITY;
    public const DEFAULT_TYPE = RelationshipConfigDAO::DEFAULT_TYPE;
    public const TYPES = RelationshipConfigDAO::TYPES;
    public const TYPE_ALIASES = RelationshipConfigDAO::TYPE_ALIASES;

    // The bounds of readForPrompt().
    public const PROMPT_MAX_TARGETS = RelationshipConfigDAO::PROMPT_MAX_TARGETS;
    public const PROMPT_MAX_PAIRS = RelationshipConfigDAO::PROMPT_MAX_PAIRS;
    public const PROMPT_PAIR_TEXT_MAX = RelationshipConfigDAO::PROMPT_PAIR_TEXT_MAX;
    public const PROMPT_TEXT_TOTAL_MAX = RelationshipConfigDAO::PROMPT_TEXT_TOTAL_MAX;
    public const PROMPT_NAME_MAX = RelationshipConfigDAO::PROMPT_NAME_MAX;
    public const SIGNAL_TEXT_MAX_LENGTH = RelationshipConfigDAO::SIGNAL_TEXT_MAX_LENGTH;
    public const EMPTY_SIGNALS = RelationshipConfigDAO::EMPTY_SIGNALS;

    /**
     * Returns the configuration of exactly this pair in exactly this playthrough, private notes included.
     *
     * A pair never configured reads as the defaults at revision 0 when the
     * playthrough and both characters exist, and as not_found otherwise.
     * 'exists' tells which of the three exist now; a stored row is returned
     * even when they do not.
     *
     * @return array<string, mixed>
     */
    public static function read(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId): array
    {
        return RelationshipConfigDAO::read($playthroughId, $sourceCharacterId, $targetCharacterId);
    }

    /**
     * Returns the same answer as read() without the private notes or the lock flag, for text that may reach a prompt.
     *
     * It grants nothing: whoever builds a prompt must still check the
     * characters, the playthrough and what the speaker may know.
     *
     * @return array<string, mixed>
     */
    public static function readPromptSafe(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId): array
    {
        return RelationshipConfigDAO::readPromptSafe($playthroughId, $sourceCharacterId, $targetCharacterId);
    }

    /**
     * Returns how the source sees each given target, as bounded unescaped prompt text, for the active playthrough only.
     *
     * The bounds and filters are RelationshipConfigDAO::readForPrompt()'s; it grants nothing about what the speaker may know.
     *
     * @return list<array{target_character_id: int, target_name: string, relation_detail: string, custom_info: string, baseline_affinity: int, baseline_type: string, truncated: bool}>
     */
    public static function readForPrompt(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterIds): array
    {
        return RelationshipConfigDAO::readForPrompt($playthroughId, $sourceCharacterId, $targetCharacterIds);
    }

    /**
     * Returns how the source sees every target it has a prompt-visible relationship with, for the active playthrough only.
     *
     * The bounds and filters are RelationshipConfigDAO::readForSource()'s; private notes are never read.
     *
     * @return list<array{target_character_id: int, target_name: string, relation_detail: string, custom_info: string, baseline_affinity: int, baseline_type: string, truncated: bool}>
     */
    public static function readForSource(mixed $playthroughId, mixed $sourceCharacterId): array
    {
        return RelationshipConfigDAO::readForSource($playthroughId, $sourceCharacterId);
    }

    /**
     * Pages how this source sees other characters in this playthrough, without private notes.
     *
     * Only stored outgoing rows are returned. An explicit removal is hidden.
     * An ordinary row at affinity 0, notes-only included, stays. affinity is
     * baseline_affinity and relation_type is baseline_type. A missing target
     * is labeled "NPC #{id}". not_found means the playthrough or the source
     * character does not exist.
     *
     * @return array<string, mixed>
     */
    public static function listOutgoing(mixed $playthroughId, mixed $sourceCharacterId, int $limit, int $offset): array
    {
        return RelationshipConfigDAO::listOutgoing($playthroughId, $sourceCharacterId, $limit, $offset);
    }

    /**
     * Returns the ten newest committed visible changes for this source, without private text.
     *
     * Existing rows are not turned into history. A scope that does not exist is not_found.
     *
     * @return array<string, mixed>
     */
    public static function listHistory(mixed $playthroughId, mixed $sourceCharacterId): array
    {
        return RelationshipConfigDAO::listHistory($playthroughId, $sourceCharacterId);
    }

    /**
     * Replaces all six authored fields of the pair if $expectedRevision is still its revision.
     *
     * Values are checked as given, without conversion: invalid ones throw
     * InvalidArgumentException. Refusals are not_found, stale_revision (also
     * for the same values), revision_exhausted and busy (retryable, nothing
     * written); the same values are accepted with changed false and nothing
     * written.
     *
     * @return array<string, mixed>
     */
    public static function update(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId, mixed $fields, mixed $expectedRevision): array
    {
        return RelationshipConfigDAO::update($playthroughId, $sourceCharacterId, $targetCharacterId, $fields, $expectedRevision);
    }

    /**
     * Tombstones the pair when $expectedRevision is still its revision.
     *
     * A stored row stays at the next revision with both baseline markers moved
     * there, so the revision is not reused and an older gameplay override cannot
     * match. A pair never stored is unchanged when the expected revision is 0.
     * Refusals are the same as update(), and busy means nothing was written.
     *
     * @return array<string, mixed>
     */
    public static function remove(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId, mixed $expectedRevision): array
    {
        return RelationshipConfigDAO::remove($playthroughId, $sourceCharacterId, $targetCharacterId, $expectedRevision);
    }

    /**
     * Tombstones every current outgoing row of one playthrough and source.
     *
     * Rows outside the list page are included. An existing tombstone is not
     * rewritten. One revision that cannot advance writes nothing. The answer
     * is removed_count, not_found or revision_exhausted.
     *
     * @return array<string, mixed>
     */
    public static function clearOutgoing(mixed $playthroughId, mixed $sourceCharacterId): array
    {
        return RelationshipConfigDAO::clearOutgoing($playthroughId, $sourceCharacterId);
    }

    /**
     * Moves the pair onto $destinationCharacterId when $expectedRevision is still its revision.
     *
     * The destination must be an existing NPC, and that directed pair must not
     * already have a row. Authored fields and signals move with
     * it. The new key starts at revision 1 and the old key is tombstoned.
     *
     * @return array<string, mixed>
     */
    public static function retarget(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId, mixed $destinationCharacterId, mixed $expectedRevision): array
    {
        return RelationshipConfigDAO::retarget(
            $playthroughId,
            $sourceCharacterId,
            $targetCharacterId,
            $destinationCharacterId,
            $expectedRevision
        );
    }

    /**
     * Returns the outgoing automatic-update lock for one source NPC in one playthrough.
     *
     * This is not a directed pair's automatic_updates_locked flag. No row reads
     * as unlocked at revision 0 when the playthrough and the source exist.
     *
     * @return array<string, mixed>
     */
    public static function readSourceLock(mixed $playthroughId, mixed $sourceCharacterId): array
    {
        return RelationshipConfigDAO::readSourceLock($playthroughId, $sourceCharacterId);
    }

    /**
     * Sets that lock when $expectedRevision is still current.
     *
     * Pair rows and their revisions are left as they are. Unlocking advances
     * this lock's own revision.
     *
     * @return array<string, mixed>
     */
    public static function updateSourceLock(mixed $playthroughId, mixed $sourceCharacterId, mixed $locked, mixed $expectedRevision): array
    {
        return RelationshipConfigDAO::updateSourceLock($playthroughId, $sourceCharacterId, $locked, $expectedRevision);
    }
}
