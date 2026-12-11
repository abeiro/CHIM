<?php

/**
 * Connects the relay's live sockets to LocalNarrationPairing, inside notify-server only.
 *
 * notify-server owns one broker for the life of the process. It gives every accepted socket a
 * witness from newWitness(), hands a socket that asks for it a proof from proofFor() over that
 * same socket, and routes its internal /narration/ requests here. The broker keeps the points
 * LocalNarrationPairing trusts its caller for:
 * - A witness is 128 random bits, so it is never issued twice, not even after a restart.
 * - A proof is an HMAC of one witness and an expiry under a random secret made when the process
 *   starts. Nothing is stored when it is issued, so a WebSocket that is not paired, public or
 *   proxied included, adds no state here. A proof from another socket, another daemon, an old
 *   socket or past its expiry is refused, and it is checked before the code, so a bad proof never
 *   uses up a code.
 * - Pairing needs a proof whose socket is still live and the code shown in the browser, and
 *   neither ever crosses the WebSocket: the socket only asks for a proof, and the code reaches the
 *   relay through the internal HTTP listener.
 * - A closed socket loses its pairing through socketClosed(), which the relay calls as it removes
 *   the socket, and a send target is only given out while its socket is live. Nothing per socket
 *   is kept here: the pairing's own index, bounded by its session limit, is the only record.
 * - A call (probe, snapshot, stage or status) is a grant kept here, never on the wire: startCall()
 *   records which session and socket it is for, and callAnswered() rechecks, as the answer arrives,
 *   that it comes from that exact socket with its type, id and nonce, before the deadline, while
 *   that session is still live and paired with that socket. A wrong socket, type or nonce is
 *   ignored and leaves the call waiting; an answered, expired or forgotten call is gone, so a late
 *   answer cannot count for another. Each session has one call waiting at most.
 * - Only the native wire's own fields cross, either way (CHIM NarratorWeb): a frame is rebuilt from
 *   its route's exact fields and an answer from its type's exact fields, and anything else, history
 *   or tokens included, is refused as bad_reply. A guard may only be staged by the session and
 *   socket whose snapshot returned it, and an operation's status only read by the session and
 *   socket that staged it; both go with that session or socket, and nothing else of a snapshot is
 *   kept but whether it offered prompt texts and whether it supports reading other narrators' history. A snapshot is the game's projection exactly: ordinary entries with all six settings, a
 *   name that is the settings' name, and selected null or the id of the one entry marked selected.
 *   Staged settings hold all six settings, as a snapshot entry does. Either may also hold the
 *   optional welcome settings, welcome_enabled (a boolean) and welcome_cooldown (whole minutes, 1 to
 *   1440), each on its own; a game that predates them sends and expects neither. The optional book
 *   settings, book_mode ("auto" or "stop") and book_lines_per_batch (a whole number from 1 to 9007199254740991),
 *   follow the same rule, as do the optional automatic line settings: random_enabled and bored_enabled
 *   (booleans), random_chance and bored_chance (whole percents, 1 to 100) and random_cooldown (whole turns, 0 to 10).
 *   So do the optional quest comment settings: quest_comment_enabled (a boolean), quest_comment_chance (whole percent,
 *   0 to 100) and quest_comment_cooldown (whole minutes, 1 to 60). So does the optional books_only_narrator (a boolean).
 *   So do the optional prompt texts of NarratorCheckpoints::CONTEXT_SETTINGS (prompt_head, goals, oghma_knowledge_tags,
 *   welcome_prompt, random_prompt, bored_prompt and quest_comment_prompt): each a string within its byte limit, an
 *   empty one included, and never null. A snapshot may say so with its optional top-level prompt_texts, which is
 *   only ever true; a snapshot without it may hold no prompt text, and its guard stages none (bad_request), so a
 *   game that would drop them is never asked to approve them.
 *   So does the optional read_all_history (a boolean). A snapshot may say so with its optional top-level
 *   read_all_history_supported, which is only ever true; a snapshot without it may hold no such setting, and its
 *   guard stages none (bad_request). The broker passes the flag and the boolean on and does not merge them.
 *   Staging never reports applied: applied is only ever passed on with a receipt not seen before
 *   for that operation, in that same answer. The game sends its receipt once, so an applied answer
 *   without one (that receipt lost on the way, or already used) is passed on as
 *   receipt_unavailable: whether it applied is not known here, and the browser keeps its draft.
 *   Consent is the player's, in game.
 * - Approval is the game's, never the browser's: when the player approves a staged edit, the game
 *   asks its socket for a fresh proof and posts it with the operation (approveFields(), no code and
 *   no cookie). approve counts only while that proof's socket is live and is the very socket the
 *   operation was staged over, the session it was staged for is still open and paired with that
 *   socket, and the consent window is still open; it marks the grant approved once, and a second
 *   approval is refused. Until then a receipt is refused as bad_reply and never passed on, so applied
 *   is only ever told for an edit that same socket approved.
 *
 * isStrictlyLoopback() only proves that the internal HTTP request came from a process on this
 * machine, and only while the internal listener is never proxied (.htaccess proxies the WebSocket
 * port alone): a proxy that adds no forwarding header would look local. A browser never calls the
 * internal listener itself (browser requests are refused); api/v1/narrator/web.php checks the
 * browser and the game before it calls here, with pairFields() and relayBase() from this class.
 * Request fields are checked by exact name, so no
 * request can name a socket to target.
 *
 * Refusals throw DomainException with a short reason without any secret: LocalNarrationPairing's
 * reasons, plus bad_proof, expired_proof, closed_socket, busy, timeout, stale_snapshot,
 * unknown_operation, already_approved and bad_reply. A malformed request throws InvalidArgumentException('bad_request').
 * The game's own refusals are answers, not exceptions: {"ok":false,"error":code}.
 */
declare(strict_types=1);

namespace Chevo\Managers\Narrator;

use Closure;
use DomainException;
use InvalidArgumentException;

final class LocalNarrationBroker
{
    public const PROOF_LIFETIME_SECONDS = 120;

    // Frames the socket sends or receives for narration; they are kept apart from the rpc.* frames.
    public const PROOF_REQUEST_TYPE = 'narration.proof.request';
    public const PROOF_TYPE = 'narration.proof';
    public const PROBE_TYPE = 'narration.probe';
    public const PROBE_RESPONSE_TYPE = 'narration.probe.response';
    public const SNAPSHOT_TYPE = 'narration.snapshot';
    public const STAGE_TYPE = 'narration.stage';
    public const STATUS_TYPE = 'narration.status';
    public const RESPONSE_SUFFIX = '.response';
    // Every call, a probe or not, waits this long for the paired socket.
    public const PROBE_TIMEOUT_MS = 2000;
    public const MAX_PENDING_PROBES = LocalNarrationPairing::MAX_BROWSER_SESSIONS;
    // Two fields of at most 256 bytes each, JSON-quoted, fit with plenty to spare; staged settings need more.
    public const MAX_BODY_BYTES = 2048;
    public const MAX_STAGE_BODY_BYTES = 32768;
    // NarratorWeb's own limits: snapshots per socket, and how long guards and staged edits last.
    public const MAX_GRANTS_PER_SESSION = 4;
    public const SNAPSHOT_LIFETIME_SECONDS = 600;
    public const CONSENT_LIFETIME_MS = 120000;
    public const OUTCOME_LIFETIME_SECONDS = 120;
    // The checkpoint and authoring cap; a snapshot never lists more narrators than a manifest can hold.
    public const MAX_NARRATORS = NarratorAuthoring::MAX_NARRATORS;

    // The only internal routes, each with the exact request fields it accepts, in sorted order.
    private const ROUTE_FIELDS = [
        'session' => [],
        'code' => ['secret'],
        'close' => ['secret'],
        'pair' => ['code', 'proof'],
        'probe' => ['secret'],
        'snapshot' => ['secret'],
        'stage' => ['guard', 'narrator_id', 'secret', 'settings'],
        'status' => ['operation', 'secret'],
        'approve' => ['operation', 'proof'],
    ];

    // Routes that become a frame to the paired socket, with that frame's type.
    private const CALL_TYPES = [
        'probe' => self::PROBE_TYPE,
        'snapshot' => self::SNAPSHOT_TYPE,
        'stage' => self::STAGE_TYPE,
        'status' => self::STATUS_TYPE,
    ];

    // The game's refusal codes and edit states; any other is a bad reply.
    private const GAME_REFUSALS = ['session_changed', 'not_ready', 'stale_snapshot', 'unknown_entry', 'bad_request', 'busy'];
    private const STATES = ['awaiting_consent', 'applying', 'applied', 'failed', 'declined', 'expired', 'unknown'];
    // Narrator settings with their byte limits, as NarratorCheckpoints takes them; profile_id is a number or null.
    private const SETTINGS_TEXT = ['name' => 120, 'personality' => 4000, 'background' => 8000, 'style' => 4000, 'voice' => 256];
    // A snapshot entry's settings, and a staged edit's, always hold every one of these, in sorted order.
    private const SNAPSHOT_SETTINGS = ['background', 'name', 'personality', 'profile_id', 'style', 'voice'];
    // Optional welcome settings an entry may also hold, as NarratorCheckpoints takes them, in sorted order.
    private const WELCOME_SETTINGS = ['welcome_cooldown', 'welcome_enabled'];
    private const WELCOME_COOLDOWN_MIN = 1;
    private const WELCOME_COOLDOWN_MAX = 1440;
    // Optional book reading settings, as NarratorCheckpoints takes them, in sorted order.
    private const BOOK_SETTINGS = ['book_lines_per_batch', 'book_mode'];
    // The largest batch size a browser number holds exactly, as NarratorCheckpoints takes it.
    private const BOOK_LINES_PER_BATCH_MAX = 9007199254740991;
    // Optional automatic line settings, random and bored, as NarratorCheckpoints takes them, in sorted order.
    private const TRIGGER_SETTINGS = ['bored_chance', 'bored_enabled', 'random_chance', 'random_cooldown', 'random_enabled'];
    private const TRIGGER_CHANCE_MIN = 1;
    private const TRIGGER_CHANCE_MAX = 100;
    private const RANDOM_COOLDOWN_MIN = 0;
    private const RANDOM_COOLDOWN_MAX = 10;
    // Optional quest comment settings, as NarratorCheckpoints takes them, in sorted order.
    private const QUEST_SETTINGS = ['quest_comment_chance', 'quest_comment_cooldown', 'quest_comment_enabled'];
    private const QUEST_CHANCE_MIN = 0;
    private const QUEST_COOLDOWN_MIN = 1;
    private const QUEST_COOLDOWN_MAX = 60;
    // The optional book summary setting, as NarratorCheckpoints takes it.
    private const BOOK_SUMMARY_SETTINGS = ['books_only_narrator'];
    // The optional history opt-in, as NarratorCheckpoints takes it. Staged only when the snapshot said it is supported.
    private const HISTORY_SETTINGS = ['read_all_history'];
    // Guards, entry ids, operations and receipts.
    private const NAME_PATTERN = '/^[A-Za-z0-9._:-]{1,128}$/D';

    // Headers a proxy or a browser adds; a request carrying any of them did not come straight from a local process.
    // The proxy names match LocalAccess::FORWARDING_HEADERS. A login header never helps: nothing here reads one.
    private const REFUSED_HEADERS = [
        'forwarded', 'x-forwarded-for', 'x-forwarded-host', 'x-forwarded-proto', 'x-forwarded-port',
        'x-forwarded-server', 'x-original-forwarded-for', 'x-real-ip', 'x-client-ip', 'x-cluster-client-ip',
        'client-ip', 'true-client-ip', 'cf-connecting-ip', 'fastly-client-ip', 'via',
        'origin', 'referer', 'sec-fetch-site', 'sec-fetch-mode', 'sec-fetch-dest',
    ];

    private const PROOF_PATTERN = '/^(nw[0-9a-f]{32})\.([0-9]{1,15})\.([A-Za-z0-9_-]{43})$/D';

    private LocalNarrationPairing $pairing;

    /** @var Closure(): float */
    private Closure $clock;

    private string $daemonSecret;

    /** @var array<string, array{type: string, secret: string, witness: string, nonce: string, deadline: float, operation: ?string}> Waiting calls by id; at most MAX_PENDING_PROBES, one per session. */
    private array $calls = [];

    /** @var array<string, array{secret: string, witness: string, expires: float, receipt: bool, approved: bool, prompt_texts: bool, read_all_history_supported: bool}> Guards and operations, by "guard:" or "operation:" and name. */
    private array $grants = [];

    private int $nextProbeNumber = 1;

    /**
     * Makes a new daemon secret and pairing; a test may supply the clock, in seconds, that both use.
     *
     * @param (Closure(): float)|null $clock
     */
    public function __construct(?Closure $clock = null)
    {
        $this->clock = $clock ?? static fn (): float => hrtime(true) / 1e9;
        $this->pairing = new LocalNarrationPairing($this->clock);
        $this->daemonSecret = random_bytes(32);
    }

    /**
     * Returns a new witness for a socket the relay has just accepted.
     */
    public function newWitness(): string
    {
        return 'nw' . bin2hex(random_bytes(16));
    }

    /**
     * Returns a short-lived proof for one socket; send it only over that same socket.
     */
    public function proofFor(string $witness): string
    {
        $expires = (string) (int) ceil((($this->clock)() + self::PROOF_LIFETIME_SECONDS) * 1000);

        return "{$witness}.{$expires}." . $this->signature($witness, $expires);
    }

    /**
     * Returns the route name for the log when it is one of the internal routes, otherwise "other".
     */
    public static function routeLabel(string $route): string
    {
        return isset(self::ROUTE_FIELDS[$route]) ? $route : 'other';
    }

    /**
     * Returns the largest body a route may have; only a staged edit carries settings.
     */
    public static function maxBodyBytes(string $route): int
    {
        return $route === 'stage' ? self::MAX_STAGE_BODY_BYTES : self::MAX_BODY_BYTES;
    }

    /**
     * Tells whether a route is answered by the paired socket rather than by answer().
     */
    public static function isCall(string $route): bool
    {
        return isset(self::CALL_TYPES[$route]);
    }

    /**
     * Tells whether a socket frame's type is the answer to a call.
     */
    public static function isCallAnswer(mixed $type): bool
    {
        return is_string($type) && in_array($type, array_map(static fn (string $call): string => $call . self::RESPONSE_SUFFIX, self::CALL_TYPES), true);
    }

    /**
     * Tells whether an internal HTTP request came straight from a process on this machine.
     *
     * The peer address must be loopback, the Host header must name loopback, and no proxy or
     * browser header may be present. Run it only on the internal listener's own sockets.
     *
     * @param array<string, string> $headers Lower-case header names.
     */
    public static function isStrictlyLoopback(string $peer, array $headers): bool
    {
        // stream_socket_get_name() gives "127.0.0.1:port", or "[::1]:port" or "::1:port" for IPv6.
        $address = trim((string) preg_replace('/:\d+$/D', '', $peer), '[]');
        $host = strtolower($headers['host'] ?? '');
        if (!self::isLoopbackAddress($address)
            || preg_match('/^(localhost|127(\.\d{1,3}){3}|\[::1\])(:\d{1,5})?$/D', $host) !== 1
            || array_intersect(array_keys($headers), self::REFUSED_HEADERS) !== []) {
            return false;
        }

        return true;
    }

    /**
     * Returns the relay's base URL, or null unless it is http:// to a literal loopback address.
     *
     * Only 127.0.0.0/8 as four plain decimal octets, or [::1], with an optional port from 1 to
     * 65535, counts: never a name, so nothing is looked up, and never userinfo, a path, a query or a
     * fragment, so nothing can point elsewhere.
     */
    public static function relayBase(mixed $configured): ?string
    {
        $octet = '(25[0-5]|2[0-4][0-9]|1[0-9][0-9]|[1-9]?[0-9])';
        if (!is_string($configured)
            || preg_match("/^http:\\/\\/(127(\\.{$octet}){3}|\\[::1\\])(:(?<port>[1-9][0-9]{0,4}))?\\/?$/D", $configured, $parts) !== 1
            || (int) ($parts['port'] ?? 1) > 65535) {
            return null;
        }

        return rtrim($configured, '/');
    }

    /**
     * Returns the relay's pair fields from the game plugin's own post, or null for any other body.
     *
     * The plugin (CHIM NarratorWeb) posts exactly {"action":"pair","proof","code"} to its PAIR_PATH;
     * only proof and code go on to /narration/pair.
     *
     * @return array{proof: string, code: string}|null
     */
    public static function pairFields(mixed $request): ?array
    {
        return self::nativeFields('pair', $request);
    }

    /**
     * Returns the relay's approve fields from the game plugin's own post, or null for any other body.
     *
     * The plugin posts exactly {"action":"approve","operation","proof"} when the player approves a
     * staged edit; only operation and proof go on to /narration/approve.
     *
     * @return array{operation: string, proof: string}|null
     */
    public static function approveFields(mixed $request): ?array
    {
        return self::nativeFields('approve', $request);
    }

    /**
     * Answers an internal route that is not a call, for a request already found strictly loopback.
     *
     * @param array<mixed> $request The decoded JSON body.
     * @param list<string> $liveWitnesses Witnesses of every socket the relay still holds.
     * @return array<string, mixed>
     */
    public function answer(string $route, array $request, array $liveWitnesses): array
    {
        $fields = self::fields($route, $request);
        switch ($route) {
            case 'session':
                return ['secret' => $this->pairing->openBrowserSession()];
            case 'code':
                return ['code' => $this->pairing->startPairing($fields['secret'])];
            case 'close':
                $this->pairing->closeBrowserSession($fields['secret']);
                $this->grants = array_filter($this->grants, static fn (array $grant): bool => $grant['secret'] !== $fields['secret']);
                return ['ok' => true];
            case 'pair':
                $witness = $this->provenWitness($fields['proof'], $liveWitnesses);
                $this->pairing->completePairing($witness, $fields['code']);
                return ['ok' => true];
            case 'approve':
                $this->approve($fields['operation'], $this->provenWitness($fields['proof'], $liveWitnesses));
                return ['ok' => true];
        }
        throw new InvalidArgumentException('bad_request');
    }

    /**
     * Starts a call from this browser session to its one paired live socket.
     *
     * Returns the call's id and nonce, its witness, and the frame to send to that socket alone.
     *
     * @param array<mixed> $request The decoded JSON body of a strictly loopback request.
     * @param list<string> $liveWitnesses
     * @return array{id: string, nonce: string, witness: string, frame: array<string, mixed>}
     */
    public function startCall(string $route, array $request, array $liveWitnesses): array
    {
        $type = self::CALL_TYPES[$route] ?? throw new InvalidArgumentException('bad_request');
        $fields = self::fields($route, $request);
        $secret = $fields['secret'];
        // The target comes only from the pairing; a closed socket is unpaired here and now.
        $witness = $this->pairing->nativeWitnessFor($secret);
        if (!in_array($witness, $liveWitnesses, true)) {
            $this->socketClosed($witness);
            throw new DomainException('not_paired');
        }
        $now = ($this->clock)();
        $this->calls = array_filter($this->calls, static fn (array $call): bool => $call['deadline'] > $now);
        $this->grants = array_filter($this->grants, static fn (array $grant): bool => $grant['expires'] > $now);
        // Each session has at most one call waiting, so one session cannot hold the others' places.
        if (count($this->calls) >= self::MAX_PENDING_PROBES || in_array($secret, array_column($this->calls, 'secret'), true)) {
            throw new DomainException('busy');
        }
        // A guard or operation counts only for the session and socket it was given to.
        if ($route === 'stage' && !$this->holds('guard:' . $fields['guard'], $secret, $witness)) {
            throw new DomainException('stale_snapshot');
        }
        // Prompt texts are staged only over a snapshot whose game said it stores them.
        if ($route === 'stage' && !$this->grants['guard:' . $fields['guard']]['prompt_texts']
            && array_intersect_key($fields['settings'], NarratorCheckpoints::CONTEXT_SETTINGS) !== []) {
            throw new InvalidArgumentException('bad_request');
        }
        // The history opt-in is staged only over a snapshot whose game said it supports it.
        if ($route === 'stage' && !$this->grants['guard:' . $fields['guard']]['read_all_history_supported']
            && array_key_exists('read_all_history', $fields['settings'])) {
            throw new InvalidArgumentException('bad_request');
        }
        if ($route === 'status' && !$this->holds('operation:' . $fields['operation'], $secret, $witness)) {
            throw new DomainException('unknown_operation');
        }

        $id = 'narration-' . $this->nextProbeNumber++;
        $nonce = bin2hex(random_bytes(16));
        $this->calls[$id] = [
            'type' => $type,
            'secret' => $secret,
            'witness' => $witness,
            'nonce' => $nonce,
            'deadline' => $now + self::PROBE_TIMEOUT_MS / 1000,
            'operation' => $fields['operation'] ?? null,
        ];
        unset($fields['secret']);
        if (isset($fields['settings'])) {
            $fields['settings'] = (object) $fields['settings'];
        }

        return ['id' => $id, 'nonce' => $nonce, 'witness' => $witness, 'frame' => ['type' => $type, 'id' => $id, 'nonce' => $nonce] + $fields];
    }

    /**
     * Settles a call answer that arrived over the socket with this witness.
     *
     * Returns null, keeping the call waiting, when the answer is not exactly this call's from its
     * socket. Otherwise the call is used up: its answer, rebuilt from the allowed fields alone, when
     * its session and socket are still paired and in time, or a refusal of not_paired, timeout or
     * bad_reply. A game refusal is returned as {"ok":false,"error":code}.
     *
     * @param array<mixed> $message
     * @return array<string, mixed>|null
     */
    public function callAnswered(array $message, string $witness): ?array
    {
        $id = $message['id'] ?? null;
        $nonce = $message['nonce'] ?? null;
        $call = is_string($id) ? ($this->calls[$id] ?? null) : null;
        if ($call === null || $call['witness'] !== $witness || !is_string($nonce) || !hash_equals($call['nonce'], $nonce)
            || ($message['type'] ?? null) !== $call['type'] . self::RESPONSE_SUFFIX) {
            return null;
        }
        unset($this->calls[$id]);
        $now = ($this->clock)();
        if ($call['deadline'] <= $now) {
            throw new DomainException('timeout');
        }
        if (!$this->pairing->admits($call['secret'], $witness)) {
            throw new DomainException('not_paired');
        }
        unset($message['type'], $message['id'], $message['nonce']);
        if ($call['type'] === self::PROBE_TYPE) {
            return $message === [] ? ['ok' => true] : throw new DomainException('bad_reply');
        }
        if (self::exactKeys($message, ['error', 'ok']) && $message['ok'] === false && in_array($message['error'], self::GAME_REFUSALS, true)) {
            return ['ok' => false, 'error' => $message['error']];
        }

        return match ($call['type']) {
            self::SNAPSHOT_TYPE => $this->snapshotAnswered($message, $call, $now),
            self::STAGE_TYPE => $this->stageAnswered($message, $call, $now),
            default => $this->statusAnswered($message, $call),
        };
    }

    /**
     * Forgets a call the relay has stopped waiting for, answered or not.
     */
    public function forgetCall(string $id): void
    {
        unset($this->calls[$id]);
    }

    /**
     * Ends the pairing of a socket the relay is removing; call it once, as the socket goes.
     */
    public function socketClosed(string $witness): void
    {
        $this->pairing->nativeDisconnected($witness);
        $this->grants = array_filter($this->grants, static fn (array $grant): bool => $grant['witness'] !== $witness);
    }

    /**
     * Keeps a snapshot's guard for its session and socket, and returns the snapshot rebuilt.
     *
     * @param array<mixed> $answer
     * @param array{secret: string, witness: string} $call
     * @return array<string, mixed>
     */
    private function snapshotAnswered(array $answer, array $call, float $now): array
    {
        $snapshot = $answer['snapshot'] ?? null;
        // prompt_texts is optional and, when present, exactly true: the game stores the prompt texts.
        $promptTexts = is_array($snapshot) && array_key_exists('prompt_texts', $snapshot);
        // read_all_history_supported is optional and, when present, exactly true: the game accepts the history opt-in.
        $historySupported = is_array($snapshot) && array_key_exists('read_all_history_supported', $snapshot);
        $snapshotKeys = ['guard', 'narrators', 'selected'];
        if ($historySupported) {
            $snapshotKeys[] = 'read_all_history_supported';
        }
        if ($promptTexts) {
            $snapshotKeys[] = 'prompt_texts';
        }
        sort($snapshotKeys);
        if (!self::exactKeys($answer, ['ok', 'snapshot']) || $answer['ok'] !== true
            || !self::exactKeys($snapshot, $snapshotKeys)
            || ($promptTexts && $snapshot['prompt_texts'] !== true)
            || ($historySupported && $snapshot['read_all_history_supported'] !== true)
            || !self::isName($snapshot['guard']) || !($snapshot['selected'] === null || self::isName($snapshot['selected']))
            || !is_array($snapshot['narrators']) || !array_is_list($snapshot['narrators']) || count($snapshot['narrators']) > self::MAX_NARRATORS) {
            throw new DomainException('bad_reply');
        }
        // Each entry once, named by its own settings, with every setting; only ordinary entries are listed.
        $narrators = [];
        $marked = [];
        foreach ($snapshot['narrators'] as $entry) {
            if (!self::exactKeys($entry, ['id', 'name', 'selected', 'settings']) || !self::isName($entry['id']) || isset($narrators[$entry['id']])
                || !self::hasSettingKeys($entry['settings']) || !self::isSettings($entry['settings'])
                || (!$promptTexts && array_intersect_key($entry['settings'], NarratorCheckpoints::CONTEXT_SETTINGS) !== [])
                || (!$historySupported && array_key_exists('read_all_history', $entry['settings']))
                || $entry['name'] === '' || $entry['name'] !== $entry['settings']['name'] || !is_bool($entry['selected'])) {
                throw new DomainException('bad_reply');
            }
            if ($entry['selected']) {
                $marked[] = $entry['id'];
            }
            $narrators[$entry['id']] = ['id' => $entry['id'], 'name' => $entry['name'], 'settings' => (object) $entry['settings'], 'selected' => $entry['selected']];
        }
        // The selection is null or exactly the one listed entry marked selected, so never an object entry.
        if ($marked !== ($snapshot['selected'] === null ? [] : [$snapshot['selected']])) {
            throw new DomainException('bad_reply');
        }
        $narrators = array_values($narrators);
        $this->grant('guard:' . $snapshot['guard'], $call, $now + self::SNAPSHOT_LIFETIME_SECONDS, $promptTexts, $historySupported);

        return ['ok' => true, 'snapshot' => ['guard' => $snapshot['guard'], 'selected' => $snapshot['selected'], 'narrators' => $narrators]
            + ($promptTexts ? ['prompt_texts' => true] : [])
            + ($historySupported ? ['read_all_history_supported' => true] : [])];
    }

    /**
     * Keeps a staged operation for its session and socket; a staged edit is never an applied one.
     *
     * @param array<mixed> $answer
     * @param array{secret: string, witness: string} $call
     * @return array<string, mixed>
     */
    private function stageAnswered(array $answer, array $call, float $now): array
    {
        if (!self::exactKeys($answer, ['expires_ms', 'ok', 'operation', 'state']) || $answer['ok'] !== true || !self::isName($answer['operation'])
            || $answer['state'] !== 'awaiting_consent' || !is_int($answer['expires_ms']) || $answer['expires_ms'] < 1
            || $answer['expires_ms'] > self::CONSENT_LIFETIME_MS || isset($this->grants['operation:' . $answer['operation']])) {
            throw new DomainException('bad_reply');
        }
        $this->grant('operation:' . $answer['operation'], $call, $now + $answer['expires_ms'] / 1000 + self::OUTCOME_LIFETIME_SECONDS);

        return ['ok' => true, 'operation' => $answer['operation'], 'state' => 'awaiting_consent', 'expires_ms' => $answer['expires_ms']];
    }

    /**
     * Returns a staged operation's state: applied only with a new receipt in this answer, which is then used up.
     *
     * Applied without a receipt reads receipt_unavailable: the game's one receipt was lost on the
     * way or already used, so this answer cannot say the edit applied and the browser keeps its draft.
     *
     * @param array<mixed> $answer
     * @param array{operation: ?string} $call
     * @return array<string, mixed>
     */
    private function statusAnswered(array $answer, array $call): array
    {
        $key = 'operation:' . $call['operation'];
        $receipt = array_key_exists('receipt', $answer);
        $grant = $this->grants[$key] ?? null;
        if (!self::exactKeys($answer, $receipt ? ['ok', 'operation', 'receipt', 'state'] : ['ok', 'operation', 'state']) || $answer['ok'] !== true
            || $answer['operation'] !== $call['operation'] || !in_array($answer['state'], self::STATES, true) || $grant === null
            || ($receipt && ($answer['state'] !== 'applied' || !self::isName($answer['receipt']) || $answer['receipt'] === $answer['operation'] || $grant['receipt']))) {
            throw new DomainException('bad_reply');
        }
        // A receipt counts only for an edit its own socket approved; until then it is never passed on.
        if ($receipt && !$grant['approved']) {
            throw new DomainException('bad_reply');
        }
        if ($receipt) {
            $this->grants[$key]['receipt'] = true;
        }
        // The game no longer knows the operation, so this session no longer may ask about it.
        if ($answer['state'] === 'unknown') {
            unset($this->grants[$key]);
        }
        if ($answer['state'] === 'applied' && !$receipt) {
            return ['ok' => true, 'operation' => $answer['operation'], 'state' => 'receipt_unavailable'];
        }

        return ['ok' => true, 'operation' => $answer['operation'], 'state' => $answer['state']] + ($receipt ? ['receipt' => $answer['receipt']] : []);
    }

    /**
     * Gives a guard or operation to a call's session and socket, keeping only that session's newest few of the kind.
     *
     * A snapshot guard also records whether that snapshot offered prompt texts and the history opt-in. An operation does not.
     *
     * @param array{secret: string, witness: string} $call
     */
    private function grant(string $key, array $call, float $expires, bool $promptTexts = false, bool $readAllHistory = false): void
    {
        $kind = strstr($key, ':', true) . ':';
        unset($this->grants[$key]);
        $held = array_keys(array_filter(
            $this->grants,
            static fn (array $grant, string $name): bool => $grant['secret'] === $call['secret'] && str_starts_with($name, $kind),
            ARRAY_FILTER_USE_BOTH
        ));
        foreach (array_slice($held, 0, max(0, count($held) - self::MAX_GRANTS_PER_SESSION + 1)) as $oldest) {
            unset($this->grants[$oldest]);
        }
        $this->grants[$key] = ['secret' => $call['secret'], 'witness' => $call['witness'], 'expires' => $expires, 'receipt' => false, 'approved' => false, 'prompt_texts' => $promptTexts, 'read_all_history_supported' => $readAllHistory];
    }

    /**
     * Marks a staged operation approved by the proven socket it was staged over, once.
     *
     * The operation must still be in its consent window, given to that exact socket, for a session
     * that is still paired with it; anything else is unknown_operation, so nothing is learnt about
     * another socket's operations.
     */
    private function approve(string $operation, string $witness): void
    {
        $key = 'operation:' . $operation;
        $grant = $this->grants[$key] ?? null;
        // An operation's grant outlives its consent window by OUTCOME_LIFETIME_SECONDS, for status only.
        if ($grant === null || $grant['witness'] !== $witness || $grant['expires'] - self::OUTCOME_LIFETIME_SECONDS <= ($this->clock)()
            || !$this->pairing->admits($grant['secret'], $witness)) {
            throw new DomainException('unknown_operation');
        }
        if ($grant['approved']) {
            throw new DomainException('already_approved');
        }
        $this->grants[$key]['approved'] = true;
    }

    /**
     * Tells whether a guard or operation belongs to this session and socket.
     */
    private function holds(string $key, string $secret, string $witness): bool
    {
        $grant = $this->grants[$key] ?? null;

        return $grant !== null && $grant['secret'] === $secret && $grant['witness'] === $witness;
    }

    /**
     * Returns the witness a proof was issued for, or refuses a forged, expired or closed one.
     *
     * @param list<string> $liveWitnesses
     */
    private function provenWitness(string $proof, array $liveWitnesses): string
    {
        // The signature is checked before the expiry, so nothing is learnt from a forged proof.
        if (preg_match(self::PROOF_PATTERN, $proof, $parts) !== 1
            || !hash_equals($this->signature($parts[1], $parts[2]), $parts[3])) {
            throw new DomainException('bad_proof');
        }
        if ((int) $parts[2] <= ($this->clock)() * 1000) {
            throw new DomainException('expired_proof');
        }
        if (!in_array($parts[1], $liveWitnesses, true)) {
            throw new DomainException('closed_socket');
        }

        return $parts[1];
    }

    /**
     * Signs a witness and its expiry with the daemon secret.
     */
    private function signature(string $witness, string $expires): string
    {
        $mac = hash_hmac('sha256', "chevo-narration-proof-v1\n{$witness}\n{$expires}", $this->daemonSecret, true);

        return rtrim(strtr(base64_encode($mac), '+/', '-_'), '=');
    }

    /**
     * Returns a native post's fields for its route, without the action, or null for any other body.
     *
     * @return array<string, mixed>|null
     */
    private static function nativeFields(string $route, mixed $request): ?array
    {
        $names = ['action', ...self::ROUTE_FIELDS[$route]];
        sort($names);
        if (!self::exactKeys($request, $names) || $request['action'] !== $route) {
            return null;
        }
        unset($request['action']);
        try {
            return self::fields($route, $request);
        } catch (InvalidArgumentException) {
            return null;
        }
    }

    /**
     * Returns a route's fields, refusing unknown routes and missing, extra or malformed fields.
     *
     * Settings must be all six narrator settings, with or without the welcome, book, random, bored, quest, book summary, history and prompt settings, guards, entry ids and operations names, the rest short text.
     *
     * @param array<mixed> $request
     * @return array<string, mixed>
     */
    private static function fields(string $route, array $request): array
    {
        $names = self::ROUTE_FIELDS[$route] ?? null;
        if ($names === null || !self::exactKeys($request, $names)) {
            throw new InvalidArgumentException('bad_request');
        }
        foreach ($request as $name => $value) {
            $valid = match ($name) {
                'settings' => self::hasSettingKeys($value) && self::isSettings($value),
                'guard', 'narrator_id', 'operation' => self::isName($value),
                default => is_string($value) && $value !== '' && strlen($value) <= 256,
            };
            if (!$valid) {
                throw new InvalidArgumentException('bad_request');
            }
        }

        return $request;
    }

    /**
     * Tells whether a value is an object with exactly these field names, given in sorted order.
     *
     * @param list<string> $names
     */
    private static function exactKeys(mixed $value, array $names): bool
    {
        if (!is_array($value) || ($value !== [] && array_is_list($value))) {
            return false;
        }
        $given = array_map('strval', array_keys($value));
        sort($given);

        return $given === $names;
    }

    /**
     * Tells whether a value holds all six narrator settings and, of the welcome, book, random, bored, quest, book summary, history and prompt settings, any or none.
     */
    private static function hasSettingKeys(mixed $value): bool
    {
        if (!is_array($value)) {
            return false;
        }
        $optional = [...self::WELCOME_SETTINGS, ...self::BOOK_SETTINGS, ...self::TRIGGER_SETTINGS, ...self::QUEST_SETTINGS, ...self::BOOK_SUMMARY_SETTINGS,
            ...self::HISTORY_SETTINGS, ...array_keys(NarratorCheckpoints::CONTEXT_SETTINGS)];
        $names = [...self::SNAPSHOT_SETTINGS, ...array_intersect($optional, array_map('strval', array_keys($value)))];
        sort($names);

        return self::exactKeys($value, $names);
    }

    /**
     * Tells whether a value is a guard, entry id, operation or receipt.
     */
    private static function isName(mixed $value): bool
    {
        return is_string($value) && preg_match(self::NAME_PATTERN, $value) === 1;
    }

    /**
     * Tells whether a value holds only known narrator settings, within their limits.
     */
    private static function isSettings(mixed $value): bool
    {
        if (!is_array($value) || ($value !== [] && array_is_list($value))) {
            return false;
        }
        foreach ($value as $name => $setting) {
            $limit = self::SETTINGS_TEXT[$name] ?? NarratorCheckpoints::CONTEXT_SETTINGS[$name] ?? null;
            $valid = $limit !== null
                ? is_string($setting) && strlen($setting) <= $limit && !str_contains($setting, "\0")
                : match ($name) {
                    'profile_id' => $setting === null || (is_int($setting) && $setting >= 1 && $setting <= 2147483647),
                    'welcome_enabled' => is_bool($setting),
                    'welcome_cooldown' => is_int($setting) && $setting >= self::WELCOME_COOLDOWN_MIN && $setting <= self::WELCOME_COOLDOWN_MAX,
                    'book_mode' => $setting === 'auto' || $setting === 'stop',
                    'book_lines_per_batch' => is_int($setting) && $setting >= 1 && $setting <= self::BOOK_LINES_PER_BATCH_MAX,
                    'random_enabled', 'bored_enabled' => is_bool($setting),
                    'random_chance', 'bored_chance' => is_int($setting) && $setting >= self::TRIGGER_CHANCE_MIN && $setting <= self::TRIGGER_CHANCE_MAX,
                    'random_cooldown' => is_int($setting) && $setting >= self::RANDOM_COOLDOWN_MIN && $setting <= self::RANDOM_COOLDOWN_MAX,
                    'quest_comment_enabled' => is_bool($setting),
                    'quest_comment_chance' => is_int($setting) && $setting >= self::QUEST_CHANCE_MIN && $setting <= self::TRIGGER_CHANCE_MAX,
                    'quest_comment_cooldown' => is_int($setting) && $setting >= self::QUEST_COOLDOWN_MIN && $setting <= self::QUEST_COOLDOWN_MAX,
                    'books_only_narrator', 'read_all_history' => is_bool($setting),
                    default => false,
                };
            if (!$valid) {
                return false;
            }
        }

        return true;
    }

    /**
     * Tells whether an IP address is loopback: 127.0.0.0/8 or ::1.
     */
    private static function isLoopbackAddress(string $address): bool
    {
        return $address === '::1' || preg_match('/^127(\.\d{1,3}){3}$/D', $address) === 1;
    }
}
