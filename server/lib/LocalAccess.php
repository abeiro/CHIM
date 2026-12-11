<?php

/**
 * Tells whether a request comes from a user the web server logged in, or straight from this machine.
 *
 * The application has no login of its own. Routes that change server files
 * or call paid providers on a person's behalf (TTS Studio) therefore only
 * answer:
 * - a user the web server authenticated: REMOTE_USER and AUTH_TYPE, both set
 *   by the server, never by request headers. Nginx passes the Basic user name
 *   as REMOTE_USER even without auth_basic, so it must also pass AUTH_TYPE,
 *   and only where auth_basic (or another login) is on;
 * - otherwise, a browser on this machine: the connection's peer is a
 *   loopback address and the Host header names a loopback host, so a web
 *   page reached through another name (DNS rebinding) is refused.
 * A loopback request carrying any forwarding header is refused, because a
 * proxy on this machine makes every remote client look local. A proxy that
 * adds no such header cannot be told apart and must not be put in front of
 * these routes without a login. Nothing a client sends can grant access.
 */
declare(strict_types=1);

namespace Chevo\Lib;

final class LocalAccess
{
    // Headers proxies add for the client they forward; any of them means the peer is not the browser.
    private const FORWARDING_HEADERS = [
        'HTTP_FORWARDED',
        'HTTP_X_FORWARDED_FOR',
        'HTTP_X_FORWARDED_HOST',
        'HTTP_X_FORWARDED_PROTO',
        'HTTP_X_FORWARDED_PORT',
        'HTTP_X_FORWARDED_SERVER',
        'HTTP_X_ORIGINAL_FORWARDED_FOR',
        'HTTP_X_REAL_IP',
        'HTTP_X_CLIENT_IP',
        'HTTP_X_CLUSTER_CLIENT_IP',
        'HTTP_CLIENT_IP',
        'HTTP_TRUE_CLIENT_IP',
        'HTTP_CF_CONNECTING_IP',
        'HTTP_FASTLY_CLIENT_IP',
        'HTTP_VIA',
    ];

    /**
     * Returns whether the request may use a route kept for logged-in users and this machine.
     *
     * @param array<string, mixed> $server The request's $_SERVER values.
     */
    public static function allows(array $server): bool
    {
        if (self::isText($server['REMOTE_USER'] ?? null) && self::isText($server['AUTH_TYPE'] ?? null)) {
            return true;
        }
        foreach (self::FORWARDING_HEADERS as $header) {
            if (array_key_exists($header, $server)) {
                return false;
            }
        }

        return self::isLoopbackAddress($server['REMOTE_ADDR'] ?? null) && self::isLoopbackHost($server['HTTP_HOST'] ?? null);
    }

    /**
     * Returns whether an address is IPv4 127.0.0.0/8, IPv6 ::1, or 127.0.0.0/8 mapped into IPv6.
     */
    private static function isLoopbackAddress(mixed $address): bool
    {
        if (!is_string($address)) {
            return false;
        }
        $packed = @inet_pton($address);
        if ($packed === false) {
            return false;
        }
        if (strlen($packed) === 16 && str_starts_with($packed, str_repeat("\0", 10) . "\xff\xff")) {
            $packed = substr($packed, 12);
        }

        return strlen($packed) === 4 ? $packed[0] === "\x7f" : $packed === str_repeat("\0", 15) . "\x01";
    }

    /**
     * Returns whether a Host header is "localhost", a loopback IPv4 address or "[::1]", with an optional port.
     */
    private static function isLoopbackHost(mixed $host): bool
    {
        if (!is_string($host) || preg_match('/^(?:localhost|[0-9.]+|\[[0-9a-f:.]+\])(?::[0-9]{1,5})?$/Di', $host) !== 1) {
            return false;
        }
        $name = strtolower((string) preg_replace('/:[0-9]+$/', '', $host));
        if ($name === 'localhost') {
            return true;
        }
        $name = trim($name, '[]');

        return filter_var($name, FILTER_VALIDATE_IP) !== false && self::isLoopbackAddress($name);
    }

    /**
     * Returns whether a server value is a non-blank text.
     */
    private static function isText(mixed $value): bool
    {
        return is_string($value) && trim($value) !== '';
    }
}
