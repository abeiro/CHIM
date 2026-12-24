<?php

/** Claims exact acknowledged relationship work and commits one durable offer. */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Core\DbManager\Dao\RelationshipBatchDAO;
use Chim\Core\DbManager\Dao\RelationshipChangeDAO;
use Chim\Core\DbManager\Dao\RelationshipCheckpointDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\Relationships\RelationshipCheckpoint;
use Chim\Core\Entities\Relationships\RelationshipPair;
use Chim\Core\Entities\Relationships\RelationshipProposal;
use Chim\Core\Entities\Relationships\RelationshipState;
use Chim\Workers\Relationships\RelationshipReceiptAdmission;
use Chim\Managers\ConfigManager\ConfigManager;
use Doctrine\DBAL\ArrayParameterType;
use Doctrine\DBAL\ParameterType;

final class RelationshipWorkState
{
    /** Counts ready work without any provider action; none while evaluation is paused, which keeps the work stored. */
    public static function pendingUnits(): int
    {
        if ((new ConfigManager())->get(ConfigManager::RELATIONSHIP_EVALUATION_ENABLED) === false) {
            return 0;
        }

        return self::dao()->pending();
    }

    /** Captures one exact batch, control revision, connector and author baseline. */
    public static function claim(?\Closure $beforeCharge = null): ?array
    {
        if (self::pendingUnits() === 0) {
            return null;
        }
        $control = Playthrough::captureWorkerControl();
        $claimed = Playthrough::withCurrentWorkerCapture($control, function () use ($control, $beforeCharge): ?array {
            $playthrough = $control['playthrough_id'];
            $dao = self::dao();
            if (!is_string($playthrough) || !$dao->lockActive($playthrough)) {
                return null;
            }
            $session = $dao->lockSession($playthrough);
            $connector = self::connector();
            // A pause set after the pending check claims nothing and keeps the work stored.
            [$enabled] = (new ConfigManager())->getLocked(ConfigManager::RELATIONSHIP_EVALUATION_ENABLED);
            if ($session === null || $session['offered_token'] !== null || $connector === null || $enabled === false) {
                return null;
            }
            $grant = $session['grant_id'];
            $checkpoint = self::checkpoint($playthrough, $session['applied_token']);
            if ($checkpoint === null) {
                return null;
            }
            $skipped = [];
            while (count($skipped) <= RelationshipBatchDAO::MAX_PENDING) {
                $ready = $dao->lockReady($grant, $skipped);
                if ($ready === null) {
                    return null;
                }
                $exchange = $ready['exchange_id'];
                if ($ready['attempts'] >= 3) {
                    $dao->dispose($grant, $exchange);
                    return null;
                }
                $evidence = RelationshipReceiptAdmission::capture($playthrough, $exchange, $dao->proofs($grant, $exchange));
                // Endpoints, then the outgoing advisory lock, then the source lock row, then the pair row.
                $automaticLock = $evidence === null ? null : $dao->sourceAutomaticLock($playthrough, $evidence['pair']);
                $baseline = $evidence === null ? null : $dao->baseline($playthrough, $evidence['pair']);
                $pairCapped = $evidence !== null
                    && !isset($checkpoint->pairs[$evidence['pair']->key()])
                    && count($checkpoint->pairs) >= RelationshipCheckpoint::MAX_PAIRS;
                if (!$dao->matchesProofBaseline($baseline, $evidence) || $automaticLock === null || $pairCapped) {
                    $dao->dispose($grant, $exchange);
                    return null;
                }
                // Leave a locked source queued and look at a later batch. It is not charged and no model call starts.
                if ($automaticLock['locked']) {
                    $skipped[] = $exchange;
                    continue;
                }
                if ($beforeCharge !== null && !$beforeCharge($connector)) {
                    return null;
                }
                $batch = $dao->charge($grant, $exchange);
                if ($batch === null) {
                    return null;
                }
                $state = $checkpoint->pairs[$evidence['pair']->key()] ?? new RelationshipState(0, null, 0, 0);
                $effective = $state->effective($baseline['affinity'], $baseline['type'], $baseline['affinity_revision'], $baseline['type_revision']);

                return compact('session', 'batch', 'connector', 'evidence', 'baseline', 'automaticLock', 'effective');
            }

            return null;
        });
        $item = $claimed['result'] ?? null;
        if ($item === null) {
            return null;
        }

        return [
            'claim' => $item['batch']['claim_id'],
            'connector' => $item['connector'],
            'lines' => $item['evidence']['lines'],
            'affinity' => $item['effective']['affinity'],
            'type' => $item['effective']['type'],
            'witness' => [
                'control' => $control,
                'session' => $item['session'],
                'exchange' => $item['batch']['exchange_id'],
                'baseline' => $item['baseline'],
                'automatic_lock' => $item['automaticLock'],
                'proofs' => $item['evidence']['proofs'],
                'pair' => $item['evidence']['pair'],
            ],
        ];
    }

    /** Rechecks the captured source and records a proposal or a bounded retry. */
    public static function finish(string $claim, int $connectorId, array $witness, ?RelationshipProposal $proposal): bool
    {
        $result = Playthrough::withCurrentWorkerCapture($witness['control'], function () use ($claim, $connectorId, $witness, $proposal): bool {
            $playthrough = $witness['control']['playthrough_id'];
            $dao = self::dao();
            if (!$dao->lockActive($playthrough)) {
                return false;
            }
            $session = $dao->lockSession($playthrough);
            $grant = $witness['session']['grant_id'];
            $exchange = $witness['exchange'];
            if ($session !== $witness['session'] || !$dao->owns($grant, $exchange, $claim)) {
                return false;
            }
            $pair = $witness['pair'];
            // The connector is resolved before the outgoing lock, matching claim().
            $connector = self::connector();
            $automaticLock = $dao->sourceAutomaticLock($playthrough, $pair);
            $baseline = $dao->baseline($playthrough, $pair);
            $proofs = $dao->proofs($grant, $exchange);
            if ($baseline !== $witness['baseline'] || $automaticLock !== ($witness['automatic_lock'] ?? null)
                || $proofs !== $witness['proofs'] || $connector !== $connectorId
                || RelationshipReceiptAdmission::capture($playthrough, $exchange, $proofs) === null
            ) {
                $dao->dispose($grant, $exchange);
                return false;
            }
            if ($proposal === null) {
                $dao->retry($grant, $exchange);
                return true;
            }
            $checkpoint = self::checkpoint($playthrough, $session['applied_token']);
            if ($checkpoint === null || $automaticLock === null) {
                $dao->dispose($grant, $exchange);
                return false;
            }
            $pairs = $checkpoint->pairs;
            $state = $pairs[$pair->key()] ?? new RelationshipState(0, null, 0, 0);
            $next = $state->apply($proposal, $baseline['affinity'], $baseline['type'],
                $baseline['affinity_revision'], $baseline['type_revision'], $baseline['locked'] || $automaticLock['locked']);
            if ($next === $state) {
                $dao->dispose($grant, $exchange);
                return true;
            }
            $pairs[$pair->key()] = $next;
            $db = Database::getEntityManager()->getConnection();
            $token = $db->fetchOne('SELECT gen_random_uuid()');
            $parent = is_string($session['applied_token']) ? $session['applied_token'] : null;
            $checkpoints = new RelationshipCheckpointDAO($db);
            $stored = is_string($token)
                ? $checkpoints->store($playthrough, $token, new RelationshipCheckpoint($pairs, 0), $parent)
                : null;
            if ($stored === null) {
                return false;
            }
            // The same transaction as the new checkpoint. A replay of that exact token does not stage a second row.
            if ($stored === 'inserted') {
                $before = $state->effective(
                    $baseline['affinity'], $baseline['type'], $baseline['affinity_revision'], $baseline['type_revision']
                );
                $after = $next->effective(
                    $baseline['affinity'], $baseline['type'], $baseline['affinity_revision'], $baseline['type_revision']
                );
                $checkpoints->recordChange($token, $parent, $pair, $before, $after);
                self::stageCheckpointHistory($playthrough, $pair, $state, $next, $baseline, $proofs, $token, $proposal);
            }
            $dao->offer($grant, $exchange, $token, $baseline['revision'], $automaticLock['revision']);

            return true;
        });

        return ($result['result'] ?? false) === true;
    }

    /**
     * Stages one visible row for the pair this candidate changes.
     *
     * Affinity and type that move together stay one row, kind affinity, so the read does not show the
     * same target twice. The values are the baselines at finish. The first apply or save adoption
     * settles them again. A validated public sentence and its signed significance are stored with
     * that row and stay hidden until the row is settled. Event text is not read. Game time is
     * the latest gamets of this playthrough's proof events.
     *
     * @param array{affinity: int, type: string, affinity_revision: int, type_revision: int} $baseline
     * @param list<array<string, mixed>> $proofs
     */
    private static function stageCheckpointHistory(
        string $playthrough,
        RelationshipPair $pair,
        RelationshipState $beforeState,
        RelationshipState $afterState,
        array $baseline,
        array $proofs,
        string $token,
        RelationshipProposal $proposal,
    ): void {
        $before = $beforeState->effective(
            $baseline['affinity'],
            $baseline['type'],
            $baseline['affinity_revision'],
            $baseline['type_revision']
        );
        $after = $afterState->effective(
            $baseline['affinity'],
            $baseline['type'],
            $baseline['affinity_revision'],
            $baseline['type_revision']
        );
        $change = RelationshipCheckpointHistory::visible($before, $after);
        if ($change === null) {
            return;
        }
        $reason = $proposal->reason;
        (new RelationshipChangeDAO(Database::getEntityManager()->getConnection()))->record(
            $playthrough,
            $pair->source,
            $pair->targetId,
            $change['kind'],
            $change['before_affinity'],
            $change['after_affinity'],
            $change['before_type'],
            $change['after_type'],
            $reason,
            self::evidenceGameTime($playthrough, $proofs),
            $token,
            false,
            $reason === null ? null : $proposal->significance
        );
    }

    /**
     * Returns the newest game time on this playthrough for the proof events, or null when none remain.
     *
     * @param list<array<string, mixed>> $proofs
     */
    private static function evidenceGameTime(string $playthrough, array $proofs): ?int
    {
        $ids = [];
        foreach ($proofs as $proof) {
            $id = (int) ($proof['event_id'] ?? 0);
            if ($id > 0) {
                $ids[] = $id;
            }
        }
        if ($ids === []) {
            return null;
        }
        $value = Database::getEntityManager()->getConnection()->fetchOne(
            'SELECT MAX(gamets) FROM core_context_event WHERE playthrough_id = ? AND id IN (?)',
            [$playthrough, $ids],
            [ParameterType::STRING, ArrayParameterType::INTEGER]
        );

        return is_numeric($value) && (int) $value >= 0 ? (int) $value : null;
    }

    /** Resolves only the captured token or an empty, explicitly tokenless branch. */
    private static function checkpoint(string $playthrough, ?string $token): ?RelationshipCheckpoint
    {
        return $token === null ? new RelationshipCheckpoint([], 0)
            : (new RelationshipCheckpointDAO(Database::getEntityManager()->getConnection()))->read($playthrough, $token);
    }

    /** Uses the relationship connector, then the large tasks model, then Characters & World, then the default background connector. */
    private static function connector(): ?int
    {
        [$own, $large, $characters, $default, $single] = (new ConfigManager())->getLocked(
            ConfigManager::RELATIONSHIP_EVALUATION_CONNECTOR_ID,
            ConfigManager::LLM_BACKGROUND_LARGE,
            ConfigManager::LLM_CHARACTER,
            ConfigManager::LLM_DEFAULT,
            ConfigManager::SINGLE_MODEL_MODE
        );
        $id = $own ?? $large ?? $characters ?? $default ?? ConfigManager::singleModelDefault($single);

        return is_int($id) && $id > 0 ? $id : null;
    }

    /** Uses the same connection as the current Playthrough transaction. */
    private static function dao(): RelationshipBatchDAO
    {
        return new RelationshipBatchDAO(Database::getEntityManager()->getConnection());
    }
}
