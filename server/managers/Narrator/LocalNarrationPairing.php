<?php

/**
 * Pairs local browser sessions with game connections for live narration, in memory only.
 *
 * notify-server is meant to own one instance. Nothing here reads requests or sockets, so this
 * manager trusts its caller for the following, and is only safe if every point holds:
 * - openBrowserSession() is only called after a strict "this machine only" check of the browser
 *   request: loopback peer, loopback Host, no forwarding header, and a web server login does NOT
 *   count. LocalAccess::allows() lets logged-in remote users through, so it is not enough.
 * - A WebSocket that reaches the relay is never trusted for being connected: public and proxied
 *   connections arrive there too. The relay does not tell this manager about connections at all,
 *   so an unpaired socket holds no state here and cannot use up any limit.
 * - completePairing() is only called by the scoped native HTTP handler, after it has checked that
 *   the request is from loopback and carries a fresh proof that it holds one live relay socket
 *   (for example a daemon-secret proof over that socket's ID). The relay issues, checks and
 *   expires that proof; this manager never sees it.
 * - The witness passed in is the relay's exact, immutable ID of that one socket. The relay never
 *   issues the same witness for two sockets, including after a restart, so a replaced or
 *   reconnected game always has a different witness.
 * - Before sending to the witness from nativeWitnessFor(), the relay checks that this exact
 *   socket is still alive, and calls nativeDisconnected() with it once it is closed.
 *
 * Pairing: the browser asks for a code, the player pastes it in the game, and the game sends it
 * through the native handler. That witness is then the only one the browser session may talk to,
 * and no other session may talk to it. A paired session is never moved to another witness: when
 * its game is replaced, the old witness keeps failing until the relay invalidates it, nothing
 * carries over to the new socket, and the session reports not_paired until a new code is pasted.
 *
 * Codes are one-use and short lived; each session has at most one waiting, so there are never
 * more than MAX_BROWSER_SESSIONS of them. A session that is neither paired nor waiting on a code
 * is idle: it is kept only UNPAIRED_SESSION_LIFETIME_SECONDS after it opened, last asked for a
 * code or lost its pairing, so a retry renews it, and when the limit is reached the oldest idle
 * session makes room for a new one. Paired sessions and waiting codes are never evicted. Nothing is stored on disk and nothing here is logged.
 * The browser secret and the code are returned only once, to the caller that asked for them;
 * only their SHA-256 hashes are kept. Both carry 160 bits or more, so guessing is not limited.
 *
 * Refusals throw DomainException whose message is a short reason without any secret:
 * unknown_session, too_many_sessions, already_paired, malformed_witness, unknown_code,
 * connection_taken, not_paired. A used, replaced or expired code reads as unknown_code.
 */
declare(strict_types=1);

namespace Chevo\Managers\Narrator;

use Closure;
use DomainException;

final class LocalNarrationPairing
{
    public const SESSION_LIFETIME_SECONDS = 28800;
    public const UNPAIRED_SESSION_LIFETIME_SECONDS = 600;
    public const CHALLENGE_LIFETIME_SECONDS = 120;
    public const MAX_BROWSER_SESSIONS = 8;

    // Crockford base 32: no I, L, O or U, so a pasted or retyped code is not misread.
    private const CODE_ALPHABET = '0123456789ABCDEFGHJKMNPQRSTVWXYZ';
    private const CODE_BYTES = 20;

    /** @var Closure(): float */
    private Closure $clock;

    /** @var array<string, array{expires: float, idleUntil: float, witness: ?string, challenge: ?string}> Keyed by secret hash. */
    private array $sessions = [];

    /** @var array<string, array{session: string, expires: float}> Keyed by code hash; at most one per session. */
    private array $challenges = [];

    /** @var array<string, string> Session key of each paired witness. */
    private array $paired = [];

    /**
     * Uses a monotonic clock in seconds unless a test supplies its own.
     *
     * @param (Closure(): float)|null $clock
     */
    public function __construct(?Closure $clock = null)
    {
        $this->clock = $clock ?? static fn (): float => hrtime(true) / 1e9;
    }

    /**
     * Creates a browser session and returns its secret; call it only for a request from this machine.
     */
    public function openBrowserSession(): string
    {
        // Expired sessions free their place before the limit is checked, then the oldest idle one does.
        $this->prune();
        if (count($this->sessions) >= self::MAX_BROWSER_SESSIONS) {
            $oldest = null;
            foreach ($this->sessions as $key => $session) {
                if ($session['witness'] === null && $session['challenge'] === null
                    && ($oldest === null || $session['idleUntil'] < $this->sessions[$oldest]['idleUntil'])) {
                    $oldest = $key;
                }
            }
            if ($oldest === null) {
                throw new DomainException('too_many_sessions');
            }
            $this->forgetSession($oldest);
        }
        $now = ($this->clock)();
        $secret = rtrim(strtr(base64_encode(random_bytes(32)), '+/', '-_'), '=');
        $this->sessions[self::hash($secret)] = [
            'expires' => $now + self::SESSION_LIFETIME_SECONDS,
            'idleUntil' => $now + self::UNPAIRED_SESSION_LIFETIME_SECONDS,
            'witness' => null,
            'challenge' => null,
        ];

        return $secret;
    }

    /**
     * Ends a browser session, its waiting code and its pairing.
     */
    public function closeBrowserSession(string $secret): void
    {
        $this->prune();
        $this->forgetSession($this->sessionKey($secret));
    }

    /**
     * Returns a new one-use code for an unpaired session to show; it replaces any code the session had.
     */
    public function startPairing(string $secret): string
    {
        $this->prune();
        $key = $this->sessionKey($secret);
        if ($this->sessions[$key]['witness'] !== null) {
            throw new DomainException('already_paired');
        }
        unset($this->challenges[$this->sessions[$key]['challenge'] ?? '']);

        $bits = '';
        foreach (str_split(random_bytes(self::CODE_BYTES)) as $byte) {
            $bits .= str_pad(decbin(ord($byte)), 8, '0', STR_PAD_LEFT);
        }
        $code = '';
        foreach (str_split($bits, 5) as $chunk) {
            $code .= self::CODE_ALPHABET[bindec($chunk)];
        }

        $codeKey = self::hash($code);
        $now = ($this->clock)();
        $this->challenges[$codeKey] = ['session' => $key, 'expires' => $now + self::CHALLENGE_LIFETIME_SECONDS];
        $this->sessions[$key]['challenge'] = $codeKey;
        $this->sessions[$key]['idleUntil'] = $now + self::UNPAIRED_SESSION_LIFETIME_SECONDS;

        return implode('-', str_split($code, 4));
    }

    /**
     * Pairs the code's browser session with the exact socket witness the native handler has proven.
     *
     * The code is used up once it matches, whatever the outcome.
     */
    public function completePairing(string $witness, string $code): void
    {
        $this->prune();
        if (preg_match('/^[A-Za-z0-9._:-]{1,128}$/D', $witness) !== 1) {
            throw new DomainException('malformed_witness');
        }
        // Accept the code as shown, in any case and with or without its dashes and spaces.
        $codeKey = self::hash(strtoupper((string) preg_replace('/[\s-]+/', '', $code)));
        $challenge = $this->challenges[$codeKey] ?? null;
        if ($challenge === null) {
            throw new DomainException('unknown_code');
        }

        unset($this->challenges[$codeKey]);
        $sessionKey = $challenge['session'];
        $this->sessions[$sessionKey]['challenge'] = null;
        if (isset($this->paired[$witness])) {
            throw new DomainException('connection_taken');
        }
        $this->sessions[$sessionKey]['witness'] = $witness;
        $this->paired[$witness] = $sessionKey;
    }

    /**
     * Ends the pairing of a closed socket; any witness that is not exactly a paired one changes nothing.
     */
    public function nativeDisconnected(string $witness): void
    {
        $this->prune();
        $sessionKey = $this->paired[$witness] ?? null;
        if ($sessionKey === null) {
            return;
        }
        $this->sessions[$sessionKey]['witness'] = null;
        $this->sessions[$sessionKey]['idleUntil'] = ($this->clock)() + self::UNPAIRED_SESSION_LIFETIME_SECONDS;
        unset($this->paired[$witness]);
    }

    /**
     * Returns the witness of the one socket a browser session may send to.
     */
    public function nativeWitnessFor(string $secret): string
    {
        $this->prune();
        $witness = $this->sessions[$this->sessionKey($secret)]['witness'];
        if ($witness === null) {
            throw new DomainException('not_paired');
        }

        return $witness;
    }

    /**
     * Tells whether a browser session and this exact socket witness are paired with each other.
     */
    public function admits(string $secret, string $witness): bool
    {
        // Unknown or expired secrets simply do not pair with anything.
        $this->prune();
        $key = self::hash($secret);

        return isset($this->sessions[$key], $this->paired[$witness])
            && $this->paired[$witness] === $key && $this->sessions[$key]['witness'] === $witness;
    }

    /**
     * Returns the stored key of a live browser session, or refuses an unknown secret.
     */
    private function sessionKey(string $secret): string
    {
        $key = self::hash($secret);
        if (!isset($this->sessions[$key])) {
            throw new DomainException('unknown_session');
        }

        return $key;
    }

    /**
     * Removes a session together with its waiting code and its pairing.
     */
    private function forgetSession(string $key): void
    {
        $session = $this->sessions[$key];
        unset($this->challenges[$session['challenge'] ?? ''], $this->paired[$session['witness'] ?? ''], $this->sessions[$key]);
    }

    /**
     * Drops expired waiting codes, then expired sessions and idle sessions past their short lifetime.
     */
    private function prune(): void
    {
        $now = ($this->clock)();
        foreach ($this->challenges as $codeKey => $challenge) {
            if ($challenge['expires'] <= $now) {
                $this->sessions[$challenge['session']]['challenge'] = null;
                unset($this->challenges[$codeKey]);
            }
        }
        foreach ($this->sessions as $key => $session) {
            $idle = $session['witness'] === null && $session['challenge'] === null;
            if ($session['expires'] <= $now || ($idle && $session['idleUntil'] <= $now)) {
                $this->forgetSession($key);
            }
        }
    }

    /**
     * Hashes a secret or code so the raw value is never kept.
     */
    private static function hash(string $value): string
    {
        return hash('sha256', $value);
    }
}
