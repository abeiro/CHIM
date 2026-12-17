<?php

/**
 * Triggers: a saved NPC script (NpcScriptLibrary) that starts, with its arguments, when something happens in one
 * playthrough (npc_trigger_add, npc_trigger_list, npc_trigger_remove), and the npc-plan worker's pass that watches for
 * it (check).
 *
 * Events and where they are seen:
 * - enter {place}: a location event of the player (core_context_event) at that catalogue place, or of its name;
 * - dialogue {text}: a line the player said or typed (a dialogue event the player speaks) containing the text;
 * - time {hour, minute?}: the game clock passed that time of day, read once per worker run;
 * - combat_start, combat_end: the player's Actor.IsInCombat changes, checked in game by a condition watch;
 * - sees {npc}: Actor.HasLOS(player) of that NPC turns true, checked in game the same way.
 * The two event kinds keep a cursor on core_context_event ids. A watch checks every second; it first waits for the
 * condition not to hold, so a fight already running when the trigger is added does not count as a start. After a load
 * the watch starts again from that arming step.
 *
 * Firing starts the script through NpcScripts::run as a normal script row, named after the saved script and the
 * trigger. A firing the caps refuse (5 active scripts, or the same trigger's script still running), a cooldown that has
 * not passed, or arguments the program no longer accepts is skipped and logged (npc_trigger_skipped) and kept as the
 * trigger's last_result; nothing is queued. A trigger with once becomes spent after its first firing that started.
 *
 * A plugin ships triggers in its "content.triggers" file (PluginScripts), and they are added to each playthrough with
 * the plugin as owner (plugin_id, plugin_key). They count toward the caps and fire like any other. While the plugin is
 * disabled they are hidden (plugin_hidden): left out of the list, the pass and the caps. Removing one switches it off
 * (status 'off') instead of deleting it, so the plugin does not add it again.
 */
declare(strict_types=1);

namespace Chim\Managers\NpcPlanManager;

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\Playthrough;
use Chim\Lib\Logger;
use Chim\Managers\GameRpc\GameCallFailedException;
use Chim\Managers\GameRpc\GameRpcClient;
use Chim\Managers\GameRpc\GameRpcException;
use Chim\Managers\WorldManager\WorldManager;
use Chim\Workers\NpcPlan\NpcPlanWorker;
use Chim\Workers\Supervisor\WorkerWake;
use Doctrine\DBAL\Connection;
use InvalidArgumentException;

final class NpcScriptTriggers
{
    public const EVENTS = ['enter', 'time', 'combat_start', 'combat_end', 'sees', 'dialogue'];
    // Active triggers one playthrough may have.
    public const MAX_ACTIVE = 20;
    // Active combat_start, combat_end and sees triggers one playthrough may have. Each holds one of the game's 16
    // condition watches, which scripts share, so triggers must leave most of them free.
    public const MAX_WATCHED = 6;
    private const WATCH_EVENTS = ['combat_start', 'combat_end', 'sees'];
    // Context event ids are taken at insert but seen at commit; the cursor stays this many ids back and remembers the
    // ids it already matched, so a row that commits late is still read.
    private const CURSOR_MARGIN = 50;
    private const WATCH_POLL_MS = 1000;
    private const WATCH_SECONDS = 3600;
    // How long a watch that failed (an NPC not loaded, a refused call) waits before it is sent again, in seconds.
    private const WATCH_RETRY_SECONDS = 30;
    private const TIMEOUT_MS = 2000;

    /** Uses the application connection; the game client is needed by the worker pass and to let a watch go. */
    public function __construct(private readonly Connection $connection, private readonly ?GameRpcClient $game = null)
    {
    }

    /** Builds the trigger service on the application database. */
    public static function create(): self
    {
        Database::boot();
        $config = require __DIR__ . '/../../config/config.inc.php';

        return new self(Database::getEntityManager()->getConnection(), GameRpcClient::fromConfig($config));
    }

    /**
     * Checks and stores a trigger of the active playthrough. The saved script must take the arguments now.
     *
     * @return array{trigger_id: string, event: string, when: string, script: string, once: bool, cooldown_minutes: int}
     */
    public function add(mixed $event, mixed $filter, mixed $script, mixed $args, mixed $once, mixed $cooldown): array
    {
        $playthrough = Playthrough::findActiveId() ?? throw new InvalidArgumentException('No playthrough is active; triggers belong to a loaded game.');

        return $this->addTo($playthrough, $event, $filter, $script, $args, $once, $cooldown);
    }

    /**
     * add() for one playthrough. $plugin {id, key} marks a trigger a plugin ships (PluginScripts::install).
     *
     * @param array{id: string, key: string}|null $plugin
     * @return array{trigger_id: string, event: string, when: string, script: string, once: bool, cooldown_minutes: int}
     */
    public function addTo(string $playthrough, mixed $event, mixed $filter, mixed $script, mixed $args, mixed $once, mixed $cooldown, ?array $plugin = null): array
    {
        if (!is_string($event) || !in_array($event, self::EVENTS, true)) {
            throw new InvalidArgumentException('event must be one of ' . implode(', ', self::EVENTS) . '.');
        }
        $filter ??= [];
        if (!is_array($filter) || ($filter !== [] && array_is_list($filter))) {
            throw new InvalidArgumentException('filter must be an object.');
        }
        $once ??= false;
        $cooldown ??= 0;
        if (!is_bool($once)) {
            throw new InvalidArgumentException('once must be true or false.');
        }
        if (!is_int($cooldown) || $cooldown < 0 || $cooldown > 10080) {
            throw new InvalidArgumentException('cooldown_minutes must be a whole number of game minutes from 0 to 10080.');
        }
        $library = new NpcScriptLibrary($this->connection);
        $saved = $library->show($script);
        $bound = $library->program($saved['name'], $args);
        (new NpcScriptValidator($this->connection, $playthrough))->normalize($bound['program']);
        [$checked, $when] = self::filter($event, $filter, $this->connection, $playthrough);
        $newest = (int) $this->connection->fetchOne('SELECT COALESCE(max(id), 0) FROM core_context_event');
        // floor: events before the trigger existed never fire it, even inside the cursor margin.
        $state = in_array($event, ['enter', 'dialogue'], true) ? ['cursor' => $newest, 'floor' => $newest, 'seen' => []] : [];
        $triggerId = $this->connection->transactional(function () use ($playthrough, $saved, $event, $checked, $args, $once, $cooldown, $state, $plugin): string {
            // Locks the playthrough row, so the trigger counts below hold until the insert.
            $this->connection->fetchOne('SELECT 1 FROM core_playthrough WHERE playthrough_id = ? FOR UPDATE', [$playthrough]);
            if ($this->countActive($playthrough) >= self::MAX_ACTIVE) {
                throw new InvalidArgumentException('Already ' . self::MAX_ACTIVE . ' triggers are active. Remove one first (npc_trigger_list lists them).');
            }
            if (in_array($event, self::WATCH_EVENTS, true) && (int) $this->connection->fetchOne(
                "SELECT count(*) FROM core_npc_script_trigger WHERE playthrough_id = ? AND status = 'active' AND NOT plugin_hidden AND event IN ('combat_start', 'combat_end', 'sees')",
                [$playthrough]
            ) >= self::MAX_WATCHED) {
                throw new InvalidArgumentException('Already ' . self::MAX_WATCHED . ' combat or sees triggers are active; each keeps a game watch busy. Remove one first.');
            }

            return (string) $this->connection->fetchOne(
                'INSERT INTO core_npc_script_trigger (trigger_id, playthrough_id, def_id, event, filter, args, once, cooldown_minutes, state, plugin_id, plugin_key) '
                . 'VALUES (gen_random_uuid(), ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) RETURNING trigger_id',
                [$playthrough, $saved['def_id'], $event, self::json((object) $checked), self::json((object) ($args ?? [])), $once ? 'true' : 'false', $cooldown,
                    self::json((object) $state), $plugin['id'] ?? null, $plugin['key'] ?? null]
            );
        });
        (new WorkerWake())->signal(NpcPlanWorker::NAME);
        Logger::log(Logger::INFO, 'NpcScript', "npc_trigger_added trigger={$triggerId} event={$event} script={$saved['name']}" . ($plugin === null ? '' : " plugin={$plugin['id']}"));

        return ['trigger_id' => $triggerId, 'event' => $event, 'when' => $when, 'script' => $saved['name'], 'once' => $once, 'cooldown_minutes' => $cooldown];
    }

    /**
     * The active playthrough's triggers, active ones first; a plugin's names its plugin. A disabled plugin's are left out.
     *
     * @return list<array<string, mixed>>
     */
    public function list(): array
    {
        $playthrough = Playthrough::findActiveId() ?? throw new InvalidArgumentException('No playthrough is active.');

        return array_map(static fn (array $row): array => [
            'trigger_id' => $row['trigger_id'], 'event' => $row['event'], 'filter' => array_diff_key(json_decode((string) $row['filter'], true), ['condition' => true]),
            'script' => $row['name'], 'args' => json_decode((string) $row['args'], true), 'once' => (bool) $row['once'],
            'cooldown_minutes' => (int) $row['cooldown_minutes'], 'status' => $row['status'], 'fired' => (int) $row['fired'], 'last_result' => $row['last_result'],
            'plugin' => $row['plugin_id'],
        ], $this->connection->fetchAllAssociative(
            'SELECT t.*, d.name FROM core_npc_script_trigger t JOIN core_npc_script_def d USING (def_id) WHERE t.playthrough_id = ? AND NOT t.plugin_hidden '
            . "ORDER BY t.status = 'active' DESC, t.created_at LIMIT 50",
            [$playthrough]
        ));
    }

    /**
     * Removes a trigger of the active playthrough and lets its condition watch go when the game answers. A plugin's
     * trigger is switched off instead (status 'off'), so the plugin does not add it again; its saved script stays.
     *
     * @return array{trigger_id: string, removed: bool, switched_off?: bool}
     */
    public function remove(mixed $triggerId): array
    {
        $playthrough = Playthrough::findActiveId() ?? throw new InvalidArgumentException('No playthrough is active.');
        if (!is_string($triggerId) || preg_match('/\A[0-9a-f-]{36}\z/i', trim($triggerId)) !== 1) {
            throw new InvalidArgumentException('trigger_id must be an id from npc_trigger_list.');
        }
        $id = strtolower(trim($triggerId));
        $state = $this->connection->fetchOne("UPDATE core_npc_script_trigger SET status = 'off', last_result = 'switched off by the player', updated_at = now() "
            . 'WHERE trigger_id = ? AND playthrough_id = ? AND plugin_id IS NOT NULL AND NOT plugin_hidden RETURNING state', [$id, $playthrough]);
        $switchedOff = $state !== false;
        if (!$switchedOff) {
            $state = $this->connection->fetchOne('DELETE FROM core_npc_script_trigger WHERE trigger_id = ? AND playthrough_id = ? AND plugin_id IS NULL RETURNING state',
                [$id, $playthrough]);
        }
        if ($state === false) {
            throw new InvalidArgumentException('This playthrough has no trigger with that id.');
        }
        $this->releaseWatch(json_decode((string) $state, true) + ['playthrough_id' => $playthrough]);
        Logger::log(Logger::INFO, 'NpcScript', "npc_trigger_removed trigger={$triggerId}" . ($switchedOff ? ' switched_off=yes' : ''));

        return ['trigger_id' => $id, 'removed' => true] + ($switchedOff ? ['switched_off' => true] : []);
    }

    /** Active triggers of a playthrough; the worker keeps running while there are any. */
    public function countActive(string $playthroughId): int
    {
        return (int) $this->connection->fetchOne(
            "SELECT count(*) FROM core_npc_script_trigger WHERE playthrough_id = ? AND status = 'active' AND NOT plugin_hidden", [$playthroughId]
        );
    }

    /**
     * The worker's pass over the playthrough's active triggers against one clock reading: each looks for its event and
     * fires when it happened.
     *
     * @param array{playthrough_id: string, session_id: string, gamets: int} $scope
     * @return int Triggers that started a script.
     */
    public function check(array $scope): int
    {
        $started = 0;
        $rows = $this->connection->fetchAllAssociative(
            'SELECT t.*, d.name FROM core_npc_script_trigger t JOIN core_npc_script_def d USING (def_id) '
            . "WHERE t.playthrough_id = ? AND t.status = 'active' AND NOT t.plugin_hidden ORDER BY t.created_at LIMIT " . self::MAX_ACTIVE,
            [$scope['playthrough_id']]
        );
        foreach ($rows as $row) {
            $row['filter'] = json_decode((string) $row['filter'], true, 32, JSON_THROW_ON_ERROR);
            $row['state'] = json_decode((string) $row['state'], true, 32, JSON_THROW_ON_ERROR);
            $before = $row;
            try {
                $what = match ($row['event']) {
                    'enter', 'dialogue' => $this->scanEvents($row),
                    'time' => $this->clockPassed($row, $scope),
                    default => $this->watched($row, $scope),
                };
            } catch (GameRpcException) {
                // The game did not answer about a watch; the next run asks again.
                $what = null;
            }
            if ($what !== null && $this->fire($row, $scope, $what)) {
                $started++;
            }
            if ($row !== $before) {
                $updated = $this->connection->executeStatement(
                    'UPDATE core_npc_script_trigger SET state = ?, status = ?, fired = ?, last_fired_gamets = ?, last_result = ?, updated_at = now() '
                    . "WHERE trigger_id = ? AND status <> 'off' AND NOT plugin_hidden",
                    [self::json((object) $row['state']), $row['status'], $row['fired'], $row['last_fired_gamets'], $row['last_result'], $row['trigger_id']]
                );
                if ((int) $updated === 0) {
                    // Removed, switched off or hidden during this pass: a watch started meanwhile has no row left to be let go from.
                    $this->releaseWatch($row['state'] + ['playthrough_id' => $scope['playthrough_id']]);
                }
            }
        }

        return $started;
    }

    /**
     * The event's filter, checked and resolved, and a sentence saying when it fires. Without a connection a place or
     * NPC is checked only as a name (a plugin's "content.triggers", checked when its manifest is read).
     *
     * @param array<string, mixed> $filter
     * @return array{0: array<string, mixed>, 1: string}
     */
    public static function filter(string $event, array $filter, ?Connection $connection, string $playthrough): array
    {
        $player = ['form' => NpcScriptValidator::PLAYER, 'label' => 'player'];
        switch ($event) {
            case 'enter':
                try {
                    $place = (new NpcPlanValidator($connection))->normalize([['type' => 'travel', 'place' => $filter['place'] ?? null]], $playthrough)[0]['place'];
                } catch (InvalidArgumentException $error) {
                    throw new InvalidArgumentException(preg_replace('/^Step 1:/', 'filter:', $error->getMessage()) ?? $error->getMessage());
                }

                return [['place' => $place['name'], 'location_id' => $place['location_id']], "when the player enters {$place['name']}"];
            case 'dialogue':
                $text = $filter['text'] ?? null;
                if (!is_string($text) || trim($text) === '' || mb_strlen($text) > 200) {
                    throw new InvalidArgumentException('filter.text must be the words to find in the player\'s line (1 to 200 characters).');
                }

                return [['text' => trim($text)], 'when the player says something containing "' . trim($text) . '"'];
            case 'time':
                $hour = $filter['hour'] ?? null;
                $minute = $filter['minute'] ?? 0;
                if (!is_int($hour) || $hour < 0 || $hour > 23 || !is_int($minute) || $minute < 0 || $minute > 59) {
                    throw new InvalidArgumentException('filter must be {hour: 0-23, minute?: 0-59} of game time.');
                }

                return [['hour' => $hour, 'minute' => $minute], sprintf('every day when the game clock passes %02d:%02d', $hour, $minute)];
            case 'sees':
                $node = ['type' => 'papyrus', 'script' => 'Actor', 'function' => 'HasLOS', 'self' => ['actor' => $filter['npc'] ?? null], 'args' => [['ref' => 'player']]];
                try {
                    $self = (new NpcScriptValidator($connection, $playthrough))->normalize([$node])['program'][0]['self'];
                } catch (InvalidArgumentException $error) {
                    throw new InvalidArgumentException(preg_replace('/^program\[0\]\.self\.actor:/', 'filter.npc:', $error->getMessage()) ?? $error->getMessage());
                }

                return [['npc' => $self['label'], 'condition' => self::call('HasLOS', $self['form'], [$player['form']])], "when {$self['label']} sees the player"];
            default:
                $condition = self::call('IsInCombat', $player['form'], []);

                return [['condition' => $condition], $event === 'combat_start' ? 'when the player gets into a fight' : 'when the player\'s fight ends'];
        }
    }

    /**
     * enter and dialogue: the first matching event not matched before, read from CURSOR_MARGIN ids behind the cursor
     * (never before the trigger existed). The cursor moves to it, or to the newest event read.
     *
     * @param array<string, mixed> $row
     */
    private function scanEvents(array &$row): ?string
    {
        $newest = (int) $this->connection->fetchOne('SELECT COALESCE(max(id), 0) FROM core_context_event');
        $cursor = (int) ($row['state']['cursor'] ?? $newest);
        $floor = (int) ($row['state']['floor'] ?? $cursor);
        $seen = array_map('intval', $row['state']['seen'] ?? []);
        $from = max($floor, $cursor - self::CURSOR_MARGIN);
        $skip = '{' . implode(',', $seen) . '}';
        if ($row['event'] === 'enter') {
            $match = $this->connection->fetchAssociative(
                "SELECT id, payload->>'name' AS what FROM core_context_event WHERE id > ? AND id <= ? AND id <> ALL(?::bigint[]) AND playthrough_id = ? "
                . "AND event_type = 'location' AND (location_id = ? OR lower(payload->>'name') = lower(?)) ORDER BY id LIMIT 1",
                [$from, $newest, $skip, $row['playthrough_id'], $row['filter']['location_id'], $row['filter']['place']]
            );
        } else {
            $match = $this->connection->fetchAssociative(
                "SELECT id, payload->>'text' AS what FROM core_context_event WHERE id > ? AND id <= ? AND id <> ALL(?::bigint[]) AND playthrough_id = ? "
                . "AND event_type = 'dialogue' AND characters_present @> '[{\"player\": true, \"role\": \"speaker\"}]'::jsonb AND payload->>'text' ILIKE ? "
                . 'ORDER BY id LIMIT 1',
                [$from, $newest, $skip, $row['playthrough_id'], '%' . addcslashes($row['filter']['text'], '%_\\') . '%']
            );
        }
        if ($match === false) {
            $row['state']['cursor'] = max($cursor, $newest);

            return null;
        }
        $row['state']['cursor'] = max($cursor, (int) $match['id']);
        // Only ids inside the margin can be read again, so the newest few matches are enough to remember.
        $row['state']['seen'] = array_slice([...array_filter($seen, fn (int $id): bool => $id > $row['state']['cursor'] - self::CURSOR_MARGIN), (int) $match['id']], -20);

        return $row['event'] === 'enter' ? 'entered ' . ($match['what'] ?? $row['filter']['place']) : 'the player said "' . mb_substr((string) $match['what'], 0, 80) . '"';
    }

    /**
     * time: true when the game clock passed the time of day since the last reading in the same load. The first
     * reading, a new load (session) and a clock that went back only remember the time.
     *
     * @param array<string, mixed> $row
     */
    private function clockPassed(array &$row, array $scope): ?string
    {
        $perDay = 1440;
        $now = $scope['gamets'] * $perDay / WorldManager::GAMETS_PER_DAY;
        $last = ($row['state']['session_id'] ?? null) === $scope['session_id'] ? ($row['state']['minutes'] ?? null) : null;
        $row['state']['minutes'] = $now;
        $row['state']['session_id'] = $scope['session_id'];
        if ($last === null || $now <= $last) {
            return null;
        }
        $at = $row['filter']['hour'] * 60 + $row['filter']['minute'];

        return floor(($now - $at) / $perDay) > floor(($last - $at) / $perDay) ? sprintf('the clock passed %02d:%02d', $row['filter']['hour'], $row['filter']['minute']) : null;
    }

    /**
     * combat_start, combat_end and sees: a condition watch in the game, first waiting for the opposite of the firing
     * state (arm), then for the firing state (fire). A met fire watch is the event.
     *
     * @param array<string, mixed> $row
     */
    private function watched(array &$row, array $scope): ?string
    {
        if ($this->game === null) {
            return null;
        }
        $state = &$row['state'];
        if (($state['session_id'] ?? null) !== $scope['session_id']) {
            // A new load: its watches are gone, so arming starts again.
            $state = ['session_id' => $scope['session_id'], 'phase' => 'arm', 'n' => $state['n'] ?? 0];
        }
        $ids = ['playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id']];
        if (isset($state['watch_id'])) {
            try {
                $result = $this->game->call('script.watch.status', $ids + ['watch_id' => $state['watch_id']], self::TIMEOUT_MS);
            } catch (GameCallFailedException) {
                $result = ['state' => 'not_held'];
            }
            if (($result['state'] ?? null) === 'running') {
                return null;
            }
            $this->releaseWatch($state + $ids);
            unset($state['watch_id']);
            if (($result['state'] ?? null) === 'met') {
                if ($state['phase'] === 'fire') {
                    $state['phase'] = 'arm';

                    return match ($row['event']) {
                        'sees' => "{$row['filter']['npc']} saw the player",
                        'combat_start' => 'the player got into a fight',
                        default => 'the player\'s fight ended',
                    };
                }
                $state['phase'] = 'fire';
            } elseif (($result['reason'] ?? null) !== 'timeout') {
                $state['retry_at'] = time() + self::WATCH_RETRY_SECONDS;
                Logger::log(Logger::DEBUG, 'NpcScript', "npc_trigger_watch_failed trigger={$row['trigger_id']} reason=" . ($result['reason'] ?? $result['state'] ?? '-'));
            }
        }
        if (time() < ($state['retry_at'] ?? 0)) {
            return null;
        }
        // combat_end fires when the fight condition stops holding; the others when theirs starts to hold.
        $fireWhenTrue = $row['event'] !== 'combat_end';
        $wantTrue = $state['phase'] === 'fire' ? $fireWhenTrue : !$fireWhenTrue;
        $watchId = 'trigger:' . substr($row['trigger_id'], 0, 8) . ':w' . (++$state['n']);
        $state['watch_id'] = $watchId;
        unset($state['retry_at']);
        try {
            $this->game->call('script.watch.start', $ids + [
                'watch_id' => $watchId, 'condition' => $wantTrue ? $row['filter']['condition'] : ['not' => $row['filter']['condition']],
                'poll_ms' => self::WATCH_POLL_MS, 'timeout_s' => self::WATCH_SECONDS,
            ], self::TIMEOUT_MS);
        } catch (GameCallFailedException $error) {
            // busy (every watch slot taken) or a refused condition: sent again later.
            unset($state['watch_id']);
            $state['retry_at'] = time() + ($error->errorCode === 'busy' ? 2 : self::WATCH_RETRY_SECONDS);
        }

        return null;
    }

    /**
     * Starts the trigger's saved script as a normal script, unless the cooldown has not passed or the script cannot
     * start now (the caps, its last run still going, arguments the program no longer takes): then the firing is skipped.
     *
     * @param array<string, mixed> $row
     */
    private function fire(array &$row, array $scope, string $what): bool
    {
        $label = substr($row['trigger_id'], 0, 8);
        $last = $row['last_fired_gamets'] === null ? null : (int) $row['last_fired_gamets'];
        if ($last !== null && $row['cooldown_minutes'] > 0 && $scope['gamets'] >= $last
            && $scope['gamets'] < $last + NpcPlanValidator::gametsOf((int) $row['cooldown_minutes'])) {
            return $this->skipped($row, $what, 'cooldown');
        }
        try {
            $bound = (new NpcScriptLibrary($this->connection))->program($row['name'], json_decode((string) $row['args'], true));
            $script = (new NpcScripts($this->connection))->run($bound['program'], null, mb_substr($bound['name'], 0, 40) . " t{$label}", false, false, "trigger:{$label}");
        } catch (InvalidArgumentException $error) {
            return $this->skipped($row, $what, $error->getMessage());
        }
        $row['fired'] = (int) $row['fired'] + 1;
        $row['last_fired_gamets'] = $scope['gamets'];
        $row['last_result'] = "started script {$script['script_id']}: {$what}";
        if ($row['once']) {
            $row['status'] = 'spent';
            $this->releaseWatch($row['state'] + ['playthrough_id' => $scope['playthrough_id']]);
        }
        Logger::log(Logger::INFO, 'NpcScript', "npc_trigger_fired trigger={$row['trigger_id']} script={$script['script_id']} event={$row['event']}");

        return true;
    }

    /**
     * Records a firing that started nothing.
     *
     * @param array<string, mixed> $row
     */
    private function skipped(array &$row, string $what, string $reason): bool
    {
        $row['last_result'] = "skipped ({$what}): {$reason}";
        Logger::log(Logger::INFO, 'NpcScript', "npc_trigger_skipped trigger={$row['trigger_id']} event={$row['event']} reason=" . mb_substr($reason, 0, 200));

        return false;
    }

    /**
     * Lets a trigger's condition watch go, when it has one; a game that does not answer drops it with its load.
     * NpcScriptLibrary::delete uses it for the triggers a deleted script takes with it.
     *
     * @param array<string, mixed> $state The trigger's state, with playthrough_id.
     */
    public function releaseWatch(array $state): void
    {
        if (!isset($state['watch_id'], $state['session_id'], $state['playthrough_id']) || $this->game === null) {
            return;
        }
        try {
            $this->game->call('script.watch.release', ['playthrough_id' => $state['playthrough_id'], 'session_id' => $state['session_id'],
                'watch_id' => $state['watch_id']], self::TIMEOUT_MS);
        } catch (GameRpcException) {
            // Gone with the load, or let go when it times out.
        }
    }

    /**
     * Every trigger of a playthrough for the Automations page, active ones first: the list() fields plus the owner's
     * entry key, the game time it last fired and when it was made. A disabled plugin's are left out.
     *
     * @return list<array<string, mixed>>
     */
    public function overview(string $playthroughId): array
    {
        return array_map(static fn (array $row): array => [
            'trigger_id' => $row['trigger_id'], 'event' => $row['event'], 'filter' => array_diff_key(json_decode((string) $row['filter'], true) ?? [], ['condition' => true]),
            'script' => $row['name'], 'args' => json_decode((string) $row['args'], true), 'once' => (bool) $row['once'],
            'cooldown_minutes' => (int) $row['cooldown_minutes'], 'status' => $row['status'], 'fired' => (int) $row['fired'],
            'last_fired_gamets' => $row['last_fired_gamets'] === null ? null : (int) $row['last_fired_gamets'], 'last_result' => $row['last_result'],
            'plugin' => $row['plugin_id'], 'plugin_key' => $row['plugin_key'], 'created_at' => $row['created_at'],
        ], $this->connection->fetchAllAssociative(
            'SELECT t.*, d.name FROM core_npc_script_trigger t JOIN core_npc_script_def d USING (def_id) WHERE t.playthrough_id = ? AND NOT t.plugin_hidden '
            . "ORDER BY t.status = 'active' DESC, t.created_at LIMIT 200",
            [$playthroughId]
        ));
    }

    /**
     * Switches a trigger of the active playthrough off or on (the Automations page). Off keeps the row, of the
     * assistant or a plugin, and lets its watch go. On starts it again from now within add()'s caps: an event cursor
     * moves to the newest event and any other state is dropped, so nothing that happened while it was off fires it.
     *
     * @return array{trigger_id: string, status: string}
     */
    public function switchTo(mixed $triggerId, bool $on): array
    {
        $playthrough = Playthrough::findActiveId() ?? throw new InvalidArgumentException('No playthrough is active.');
        if (!is_string($triggerId) || preg_match('/\A[0-9a-f-]{36}\z/i', trim($triggerId)) !== 1) {
            throw new InvalidArgumentException('trigger_id must be an id from npc_trigger_list.');
        }
        $id = strtolower(trim($triggerId));
        if (!$on) {
            $state = $this->connection->fetchOne("UPDATE core_npc_script_trigger SET status = 'off', last_result = 'switched off by the player', updated_at = now() "
                . "WHERE trigger_id = ? AND playthrough_id = ? AND status <> 'off' AND NOT plugin_hidden RETURNING state", [$id, $playthrough]);
            if ($state !== false) {
                $this->releaseWatch(json_decode((string) $state, true) + ['playthrough_id' => $playthrough]);
            }
        } else {
            $this->connection->transactional(function () use ($id, $playthrough): void {
                $this->connection->fetchOne('SELECT 1 FROM core_playthrough WHERE playthrough_id = ? FOR UPDATE', [$playthrough]);
                $row = $this->connection->fetchAssociative("SELECT event, state FROM core_npc_script_trigger WHERE trigger_id = ? AND playthrough_id = ? AND status <> 'active' "
                    . 'AND NOT plugin_hidden', [$id, $playthrough]);
                if ($row === false) {
                    return;
                }
                if ($this->countActive($playthrough) >= self::MAX_ACTIVE) {
                    throw new InvalidArgumentException('Already ' . self::MAX_ACTIVE . ' triggers are active. Switch one off first.');
                }
                if (in_array($row['event'], self::WATCH_EVENTS, true) && (int) $this->connection->fetchOne(
                    "SELECT count(*) FROM core_npc_script_trigger WHERE playthrough_id = ? AND status = 'active' AND NOT plugin_hidden AND event IN ('combat_start', 'combat_end', 'sees')",
                    [$playthrough]
                ) >= self::MAX_WATCHED) {
                    throw new InvalidArgumentException('Already ' . self::MAX_WATCHED . ' combat or sees triggers are active; each keeps a game watch busy. Switch one off first.');
                }
                $newest = (int) $this->connection->fetchOne('SELECT COALESCE(max(id), 0) FROM core_context_event');
                $state = isset(json_decode((string) $row['state'], true)['cursor']) ? ['cursor' => $newest, 'floor' => $newest, 'seen' => []] : [];
                $this->connection->executeStatement("UPDATE core_npc_script_trigger SET status = 'active', state = ?, last_result = 'switched on by the player', "
                    . 'updated_at = now() WHERE trigger_id = ?', [self::json((object) $state), $id]);
            });
            (new WorkerWake())->signal(NpcPlanWorker::NAME);
        }
        $status = $this->connection->fetchOne('SELECT status FROM core_npc_script_trigger WHERE trigger_id = ? AND playthrough_id = ? AND NOT plugin_hidden', [$id, $playthrough]);
        if ($status === false) {
            throw new InvalidArgumentException('This playthrough has no trigger with that id.');
        }
        Logger::log(Logger::INFO, 'NpcScript', "npc_trigger_switched trigger={$id} status={$status}");

        return ['trigger_id' => $id, 'status' => (string) $status];
    }

    /**
     * A one-call condition as the game evaluates it.
     *
     * @param array<string, string> $self
     * @param list<mixed> $args
     * @return array<string, mixed>
     */
    private static function call(string $function, array $self, array $args): array
    {
        return ['left' => ['call' => ['script' => 'Actor', 'function' => $function, 'self' => $self, 'args' => $args]]];
    }

    /** JSON for a jsonb column; objects stay objects. */
    private static function json(mixed $value): string
    {
        return json_encode($value, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES | JSON_PRESERVE_ZERO_FRACTION);
    }
}
