<?php

/**
 * Settles a staged automatic history row when its checkpoint first becomes authoritative.
 *
 * Finish records the candidate against the baseline it saw. An authored edit can move one
 * baseline before that exposed offer is applied or adopted. This rewrites the staged row
 * from the baselines current at that moment. It does not read or rewrite a checkpoint that
 * is already on the applied lineage.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\RelationshipBatchDAO;
use Chevo\Core\DbManager\Dao\RelationshipChangeDAO;
use Chevo\Core\DbManager\Dao\RelationshipCheckpointDAO;
use Chevo\Core\Entities\Relationships\RelationshipCheckpoint;
use Chevo\Core\Entities\Relationships\RelationshipPair;
use Chevo\Core\Entities\Relationships\RelationshipState;
use Doctrine\DBAL\Connection;

final class RelationshipCheckpointHistory
{
    /**
     * Rewrites the rows staged for this checkpoint, or removes one whose components no longer differ.
     *
     * The caller already holds the session row (apply) or the load's session lock (save adoption).
     * For each staged target, in source then target order, this takes the same locks as publication:
     * the NPC endpoints, the outgoing advisory lock, the source-lock row, then the pair row.
     * The source lock is not used to accept or refuse the offer. A missing endpoint, or a parent
     * checkpoint that cannot be read, leaves the staged rows untouched.
     */
    public static function settle(Connection $connection, string $playthrough, string $token): void
    {
        $changes = new RelationshipChangeDAO($connection);
        $staged = $changes->staged($playthrough, $token);
        if ($staged === []) {
            return;
        }
        $checkpoints = new RelationshipCheckpointDAO($connection);
        $child = $checkpoints->read($playthrough, $token);
        if ($child === null) {
            return;
        }
        $parentToken = $connection->fetchOne(
            'SELECT parent_token FROM core_relationship_checkpoint '
            . 'WHERE token = ? AND playthrough_id = ? AND version = 1',
            [$token, $playthrough]
        );
        if ($parentToken === false) {
            return;
        }
        $parent = $parentToken === null
            ? new RelationshipCheckpoint([], 0)
            : $checkpoints->read($playthrough, (string) $parentToken);
        if ($parent === null) {
            return;
        }

        $batches = new RelationshipBatchDAO($connection);
        foreach ($staged as $row) {
            $target = $row['target_character_id'] === null ? null : (int) $row['target_character_id'];
            $pair = new RelationshipPair((int) $row['source_character_id'], $target === null ? 'player' : 'npc', $target);
            $afterState = $child->pairs[$pair->key()] ?? null;
            if (!$afterState instanceof RelationshipState) {
                continue;
            }
            // Endpoints, outgoing advisory lock, source-lock row, then the pair. The flag is not a qualification check.
            if ($batches->sourceAutomaticLock($playthrough, $pair) === null) {
                continue;
            }
            $baseline = $batches->baseline($playthrough, $pair);
            if ($baseline === null) {
                continue;
            }
            $beforeState = $parent->pairs[$pair->key()] ?? new RelationshipState(0, null, 0, 0);
            $change = self::visible(
                $beforeState->effective(
                    $baseline['affinity'],
                    $baseline['type'],
                    $baseline['affinity_revision'],
                    $baseline['type_revision']
                ),
                $afterState->effective(
                    $baseline['affinity'],
                    $baseline['type'],
                    $baseline['affinity_revision'],
                    $baseline['type_revision']
                )
            );
            $gameTime = $row['game_time'];
            $significance = $row['significance'] ?? null;
            $changes->replaceStaged(
                $playthrough,
                $token,
                $pair->source,
                $pair->targetId,
                $change,
                $row['reason'] === null ? null : (string) $row['reason'],
                $gameTime === null ? null : (int) $gameTime,
                $significance === null ? null : (int) $significance
            );
        }
    }

    /**
     * Describes one automatic row from the two effective views.
     *
     * Affinity and type are separate. Both before and after are the effective values, including
     * a component that did not move. Kind is affinity when affinity moved, so a combined change
     * stays one row. Kind is type only when type alone moved. Null means neither moved.
     *
     * @param array{affinity: int, type: string} $before
     * @param array{affinity: int, type: string} $after
     * @return array{kind: string, before_affinity: int, after_affinity: int, before_type: string, after_type: string}|null
     */
    public static function visible(array $before, array $after): ?array
    {
        $affinityChanged = $before['affinity'] !== $after['affinity'];
        $typeChanged = $before['type'] !== $after['type'];
        if (!$affinityChanged && !$typeChanged) {
            return null;
        }

        return [
            'kind' => $affinityChanged ? 'affinity' : 'type',
            'before_affinity' => $before['affinity'],
            'after_affinity' => $after['affinity'],
            'before_type' => $before['type'],
            'after_type' => $after['type'],
        ];
    }
}
