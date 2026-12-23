<?php

/**
 * Exposes relationship load and output proof operations on the shared connection.
 *
 * It is also the application-facing class of the mapped session row. Every
 * operation keeps the DAO's locks and atomic SQL; nothing here saves through Doctrine.
 */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Core\DbManager\Dao\RelationshipSessionDAO;
use Chim\Core\DbManager\Dao\RelationshipCheckpointDAO;
use Chim\Core\DbManager\Dao\RelationshipBatchDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\Base\AbstractRelationshipSession;
use Chim\Core\Entities\Relationships\RelationshipLoadRequest;
use Chim\Core\Entities\Relationships\RelationshipPair;
use Chim\Core\Entities\Relationships\RelationshipProposal;
use Chim\Core\Entities\Relationships\RelationshipState;
use Chim\Core\Entities\Relationships\RelationshipCheckpoint;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\SentimentManager\SentimentManager;
use Chim\Workers\Relationships\RelationshipReceiptAdmission;
use InvalidArgumentException;

final class RelationshipSession extends AbstractRelationshipSession
{
    /**
     * Replaces or revokes qualification inside the existing legacy load transaction.
     *
     * relationships.never_clear_data is read only for a request that can qualify.
     */
    public static function load(string $playthrough, ?string $session, ?RelationshipLoadRequest $request): ?array
    {
        $neverClear = $request !== null && $request->state !== 'invalid'
            && (new ConfigManager())->get(ConfigManager::RELATIONSHIP_NEVER_CLEAR_DATA) === true;

        return self::dao()->load($playthrough, $session, $request, $neverClear);
    }

    /** Shows the learned changes on the branch currently applied by the active relationship grant. */
    public static function currentHistory(): array
    {
        return (new RelationshipCheckpointDAO(Database::getEntityManager()->getConnection()))->currentHistory();
    }

    /**
     * Reads how one NPC currently sees the player in the loaded save, for the editor's read-only view.
     *
     * Only the checkpoint the active playthrough has applied counts, the same branch dialogue and
     * Relationship Logs use; an offer not yet applied by the game never shows. A player pair has no
     * authored row, so its baseline is always affinity 0, neutral, revision 0, as in dialogue. Status
     * is applied (a learned state exists), neutral (nothing learned, or the checkpoint cannot be read)
     * or not_loaded (this playthrough is not the loaded one). Tokens, evidence, reasons and prompts are
     * never part of the answer.
     *
     * @return array{outcome: string, exists: array{playthrough: bool, source_character: bool}, attitude?: array{status: string, affinity: ?int, type: ?string}}
     */
    public static function currentPlayerAttitude(string $playthrough, int $source): array
    {
        if (!RelationshipLoadRequest::isUuid($playthrough)) {
            throw new InvalidArgumentException('The playthrough ID must be a lowercase UUID.');
        }
        $pair = new RelationshipPair($source, 'player', null);
        $snapshot = (new RelationshipCheckpointDAO(Database::getEntityManager()->getConnection()))
            ->playerAttitudeSnapshot($playthrough, $source);
        $exists = ['playthrough' => $snapshot['playthrough'], 'source_character' => $snapshot['source_character']];
        if (in_array(false, $exists, true)) {
            return ['outcome' => 'not_found', 'exists' => $exists];
        }
        if (!$snapshot['active']) {
            return ['outcome' => 'accepted', 'exists' => $exists, 'attitude' => ['status' => 'not_loaded', 'affinity' => null, 'type' => null]];
        }
        $state = $snapshot['checkpoint']?->pairs[$pair->key()] ?? null;
        if ($state === null) {
            return ['outcome' => 'accepted', 'exists' => $exists, 'attitude' => ['status' => 'neutral', 'affinity' => 0, 'type' => 'neutral']];
        }

        return ['outcome' => 'accepted', 'exists' => $exists, 'attitude' => ['status' => 'applied'] + $state->effective(0, 'neutral', 0, 0)];
    }

    /** Serializes the receipt against replacement of its exact grant. */
    public static function matches(string $playthrough, string $session, string $grant): bool
    {
        return self::dao()->matches($playthrough, $session, $grant);
    }

    /** Records and retrieves the exact delivered segments for this exchange. */
    public static function recordProof(
        string $playthrough,
        RelationshipPair $pair,
        string $grant,
        string $exchange,
        int $message,
        int $event,
        string $side,
        string $textHash,
        array $origin,
        bool $firstSettlement
    ): array {
        $dao = new RelationshipBatchDAO(Database::getEntityManager()->getConnection());
        // The session lock is already held. Endpoints and the outgoing lock come before the pair row.
        $automaticLock = $dao->sourceAutomaticLock($playthrough, $pair);
        $baseline = $dao->baseline($playthrough, $pair);
        if ($automaticLock === null || $automaticLock['locked'] || $baseline === null || $baseline['locked']) {
            return [];
        }
        // Every settled segment must attest to the same authored baseline.
        $origin['affinity_baseline_revision'] = $baseline['affinity_revision'];
        $origin['type_baseline_revision'] = $baseline['type_revision'];

        return self::dao()->recordProof($grant, $exchange, $message, $event, $side, $textHash, $origin, $firstSettlement);
    }

    /** Promotes an applied offer and admits only intact acknowledged proofs for this grant. */
    public static function acceptDialogue(string $playthrough, string $sessionId, array $echo): ?array
    {
        $dao = new RelationshipBatchDAO(Database::getEntityManager()->getConnection());
        $session = $dao->lockSession($playthrough);
        if ($session === null || $session['session_id'] !== $sessionId || $session['grant_id'] !== $echo['grant']) {
            return null;
        }
        $applied = $session['applied_token'];
        $session = $dao->promote($session, $echo['token']);
        if ($session === null) {
            return null;
        }
        // The checkpoint the game just applied, for relationship.settled once this transaction is committed.
        $settled = $session['applied_token'] !== $applied && is_string($session['applied_token'])
            ? ['token' => $session['applied_token'], 'parent' => is_string($applied) ? $applied : null]
            : null;
        $session = self::eligibleOffer($dao, $playthrough, $session);
        $config = new ConfigManager();
        $chance = $config->get(ConfigManager::RELATIONSHIP_UPDATE_CHANCE);
        $seen = [];
        foreach (array_unique($echo['evidence_ids']) as $id) {
            $proofs = $dao->proofs($session['grant_id'], $id);
            $evidence = RelationshipReceiptAdmission::capture($playthrough, $id, $proofs);
            $automaticLock = $evidence === null ? null : $dao->sourceAutomaticLock($playthrough, $evidence['pair']);
            $baseline = $evidence === null ? null : $dao->baseline($playthrough, $evidence['pair']);
            // An exchange left out by relationships.update_chance, by a source or pair lock, or because the NPC's feelings
            // toward the player are learned by Sentiment Relationships, is acknowledged and not queued.
            if ($automaticLock === null || $automaticLock['locked'] || !$dao->matchesProofBaseline($baseline, $evidence)
                || self::leftToSentiments($evidence['pair'], $config)
                || !self::sampled($session['grant_id'], $id, $chance)
                || $dao->admit($session['grant_id'], $id)) {
                $seen[] = $id;
            }
        }

        return $session + ['seen' => $seen, 'settled' => $settled];
    }

    /**
     * Whether a pair is learned by Sentiment Relationships instead: an NPC -> player pair whose source NPC has
     * relationships.sentiments.enabled (its own setting, else its profile's, NPC defaults, then Global). NPC -> NPC
     * pairs always stay with this system.
     */
    public static function leftToSentiments(RelationshipPair $pair, ConfigManager $config): bool
    {
        return $pair->targetKind === 'player' && SentimentManager::enabledFor($config, $pair->source);
    }

    /**
     * Decides once per exchange whether it is queued, from its grant and ID, so a repeated echo gets the same answer.
     *
     * 100 (the default) queues every exchange and 0 none; in between, about that percent of exchanges.
     */
    public static function sampled(string $grant, string $exchange, mixed $chance): bool
    {
        $chance = is_int($chance) ? max(0, min(100, $chance)) : 100;

        return $chance === 100 || ($chance > 0 && hexdec(substr(hash('sha256', $grant . '|' . $exchange), 0, 8)) % 100 < $chance);
    }

    /** Returns only the effective outgoing pair for the still-current applied token. */
    public static function effective(
        string $playthrough, string $sessionId, string $grant, string $token, RelationshipPair $pair
    ): ?array {
        $connection = Database::getEntityManager()->getConnection();
        $dao = new RelationshipBatchDAO($connection);
        $session = $dao->lockSession($playthrough);
        if ($session === null || $session['session_id'] !== $sessionId || $session['grant_id'] !== $grant
            || $session['applied_token'] !== $token
        ) {
            return null;
        }
        $checkpoint = (new RelationshipCheckpointDAO($connection))->read($playthrough, $token);
        $state = $checkpoint?->pairs[$pair->key()] ?? null;
        $base = $state === null ? null : $dao->baseline($playthrough, $pair);
        if ($base === null) {
            return null;
        }

        return $state->effective($base['affinity'], $base['type'], $base['affinity_revision'], $base['type_revision']);
    }


    /** Rechecks the exact grant and offer inside message completion, before anything is announced. */
    public static function publication(string $playthrough, string $sessionId, array $payload): array
    {
        $dao = new RelationshipBatchDAO(Database::getEntityManager()->getConnection());
        $session = $dao->lockActive($playthrough) ? $dao->lockSession($playthrough) : null;
        if ($session === null || $session['session_id'] !== $sessionId
            || $session['grant_id'] !== $payload['relationship_origin']['grant']
        ) {
            unset($payload['relationship_origin'], $payload['relationship_offer'], $payload['relationship_acknowledged']);
            return $payload;
        }
        if (isset($payload['relationship_offer'])) {
            $session = self::eligibleOffer($dao, $playthrough, $session);
            if ($session['offered_token'] !== $payload['relationship_offer']['token']
                || $session['applied_token'] !== $payload['relationship_offer']['parent']
            ) {
                unset($payload['relationship_offer']);
            } else {
                $dao->expose($session['grant_id'], $session['offered_token']);
            }
        }

        return $payload;
    }

    /**
     * Offers a change to how $source sees the player for the loaded save, in the caller's active-playthrough transaction.
     *
     * It is the same store dialogue evaluation writes: a new checkpoint child of the applied one, offered to the
     * game, which applies it after the next fully spoken reply and keeps it with the save. Until then the applied
     * state, and every read of it, stays as it was. $delta moves the affinity within -100 to 100; $type, when given,
     * is neutral or an automatic type (grateful, suspicious) and replaces the learned type. Without $type a learned
     * type is kept, and dropped as dialogue evaluation drops it when the affinity crosses zero.
     *
     * Returns the affinity and type the NPC will have once applied, or null when nothing can be offered now: no
     * qualified load, an offer already waiting for the game, the NPC missing or locked against automatic changes,
     * or the applied checkpoint unreadable. An unchanged result offers nothing and returns the current state.
     *
     * @return array{affinity: int, type: string}|null
     * @throws InvalidArgumentException When $type is not neutral or an automatic type.
     */
    public static function offerPluginChange(string $playthrough, int $source, int $delta, ?string $type): ?array
    {
        if ($type !== null && $type !== RelationshipConfig::DEFAULT_TYPE && !in_array($type, RelationshipProposal::AUTOMATIC_TYPES, true)) {
            throw new InvalidArgumentException('The type toward the player is neutral, grateful or suspicious.');
        }
        $connection = Database::getEntityManager()->getConnection();
        $dao = new RelationshipBatchDAO($connection);
        // The same lock order as RelationshipWorkState::finish(): playthrough, session, outgoing lock, pair.
        $session = $dao->lockActive($playthrough) ? $dao->lockSession($playthrough) : null;
        if ($session === null || $session['offered_token'] !== null) {
            return null;
        }
        $pair = new RelationshipPair($source, 'player', null);
        $automaticLock = $dao->sourceAutomaticLock($playthrough, $pair);
        $baseline = $dao->baseline($playthrough, $pair);
        if ($automaticLock === null || $automaticLock['locked'] || $baseline === null || $baseline['locked']) {
            return null;
        }
        $checkpoints = new RelationshipCheckpointDAO($connection);
        $parent = is_string($session['applied_token']) ? $session['applied_token'] : null;
        $checkpoint = $parent === null ? new RelationshipCheckpoint([], 0) : $checkpoints->read($playthrough, $parent);
        if ($checkpoint === null) {
            return null;
        }
        [$affinityRevision, $typeRevision] = [$baseline['affinity_revision'], $baseline['type_revision']];
        $state = $checkpoint->pairs[$pair->key()] ?? new RelationshipState(0, null, $affinityRevision, $typeRevision);
        $before = $state->effective($baseline['affinity'], $baseline['type'], $affinityRevision, $typeRevision);
        $affinity = max(-100, min(100, $before['affinity'] + $delta));
        $nextType = $type ?? $before['type'];
        if ($type === null && (($nextType === 'grateful' && $affinity <= 0) || ($nextType === 'suspicious' && $affinity >= 0))) {
            $nextType = $baseline['type'];
        }
        $override = $nextType === $baseline['type'] ? null : $nextType;
        $next = new RelationshipState($affinity - $baseline['affinity'], $override, $affinityRevision, $typeRevision);
        $after = $next->effective($baseline['affinity'], $baseline['type'], $affinityRevision, $typeRevision);
        if ($after === $before) {
            return $before;
        }
        $pairs = $checkpoint->pairs;
        $pairs[$pair->key()] = $next;
        $token = $connection->fetchOne('SELECT gen_random_uuid()');
        if (!is_string($token) || $checkpoints->store($playthrough, $token, new RelationshipCheckpoint($pairs, 0), $parent) !== 'inserted') {
            return null;
        }
        $checkpoints->recordChange($token, $parent, $pair, $before, $after, 'plugin');
        $dao->offerWithoutExchange($session['grant_id'], $token);

        return $after;
    }

    /** Drops an obsolete offer while retaining its immutable issued checkpoint. */
    private static function eligibleOffer(RelationshipBatchDAO $dao, string $playthrough, array $session): array
    {
        // An offer without an exchange (a plugin's change) has no evidence or author revision to recheck.
        if ($session['offered_token'] === null || (bool) $session['offered_exposed'] || $session['offered_exchange'] === null) {
            return $session;
        }
        $exchange = $session['offered_exchange'];
        $source = RelationshipReceiptAdmission::capture($playthrough, $exchange, $dao->proofs($session['grant_id'], $exchange));
        $automaticLock = $source === null ? null : $dao->sourceAutomaticLock($playthrough, $source['pair']);
        $baseline = $source === null ? null : $dao->baseline($playthrough, $source['pair']);
        $offeredLock = $dao->offeredSourceLockRevision($session['grant_id'], $exchange);
        // A lock or unlock after the offer, or a lock that is on now, retires an offer that has not been exposed.
        $lockStale = $automaticLock === null || $automaticLock['locked']
            || $automaticLock['revision'] !== ($offeredLock ?? 0);
        if ($baseline === null || $baseline['locked'] || $lockStale
            || $baseline['revision'] !== $dao->offeredRevision($session['grant_id'], $exchange)) {
            return $dao->withdrawOffer($session);
        }

        return $session;
    }


    /** Uses the same connection as Playthrough's load and receipt transactions. */
    private static function dao(): RelationshipSessionDAO
    {
        return new RelationshipSessionDAO(Database::getEntityManager()->getConnection());
    }
}
