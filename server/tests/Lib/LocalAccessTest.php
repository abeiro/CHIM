<?php

/**
 * Tests that only web server logins and direct requests from this machine pass LocalAccess.
 */
declare(strict_types=1);

namespace Chevo\Tests\Lib;

use Chevo\Lib\LocalAccess;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

final class LocalAccessTest extends TestCase
{
    /**
     * A browser on this machine, reaching the server by a loopback name, passes.
     */
    #[DataProvider('localRequests')]
    public function testDirectLoopbackRequestsPass(string $address, string $host): void
    {
        $this->assertTrue(LocalAccess::allows(['REMOTE_ADDR' => $address, 'HTTP_HOST' => $host]));
    }

    /**
     * Loopback peers and the Host names they may use.
     *
     * @return array<string, array{string, string}>
     */
    public static function localRequests(): array
    {
        return [
            'IPv4' => ['127.0.0.1', 'localhost'],
            'IPv4 with port' => ['127.0.0.1', '127.0.0.1:8081'],
            'other 127 address' => ['127.4.5.6', 'LOCALHOST:80'],
            'IPv6' => ['::1', '[::1]:8081'],
            'mapped IPv4' => ['::ffff:127.0.0.1', '[::1]'],
        ];
    }

    /**
     * Remote peers, other Host names, forwarded requests and client headers are refused.
     *
     * @param array<string, mixed> $server
     */
    #[DataProvider('refusedRequests')]
    public function testOtherRequestsAreRefused(array $server): void
    {
        $this->assertFalse(LocalAccess::allows($server));
    }

    /**
     * Requests that must not pass, each with the reason in its name.
     *
     * @return array<string, array{array<string, mixed>}>
     */
    public static function refusedRequests(): array
    {
        $local = ['REMOTE_ADDR' => '127.0.0.1', 'HTTP_HOST' => 'localhost:8081'];

        return [
            'nothing known' => [[]],
            'LAN peer' => [['REMOTE_ADDR' => '192.168.1.20', 'HTTP_HOST' => 'localhost']],
            'LAN peer claiming loopback' => [['REMOTE_ADDR' => '10.0.0.2', 'HTTP_HOST' => '127.0.0.1']],
            'LAN host name (rebinding)' => [['REMOTE_ADDR' => '127.0.0.1', 'HTTP_HOST' => 'evil.example']],
            'LAN address as host' => [['REMOTE_ADDR' => '127.0.0.1', 'HTTP_HOST' => '192.168.1.5:8081']],
            'localhost subdomain' => [['REMOTE_ADDR' => '127.0.0.1', 'HTTP_HOST' => 'localhost.evil.example']],
            'no host' => [['REMOTE_ADDR' => '127.0.0.1']],
            'host with user' => [['REMOTE_ADDR' => '127.0.0.1', 'HTTP_HOST' => 'a@localhost']],
            'non-loopback IPv6' => [['REMOTE_ADDR' => '::2', 'HTTP_HOST' => '[::1]']],
            'mapped LAN address' => [['REMOTE_ADDR' => '::ffff:192.168.1.2', 'HTTP_HOST' => 'localhost']],
            'X-Forwarded-For' => [$local + ['HTTP_X_FORWARDED_FOR' => '127.0.0.1']],
            'Forwarded' => [$local + ['HTTP_FORWARDED' => 'for=127.0.0.1']],
            'X-Real-IP' => [$local + ['HTTP_X_REAL_IP' => '127.0.0.1']],
            'Via' => [$local + ['HTTP_VIA' => '1.1 proxy']],
            'empty forwarding header' => [$local + ['HTTP_X_FORWARDED_HOST' => '']],
            // Request headers arrive as HTTP_*; none of them is the server's login.
            'client Remote-User header' => [['REMOTE_ADDR' => '192.168.1.20', 'HTTP_HOST' => 'localhost', 'HTTP_REMOTE_USER' => 'admin', 'HTTP_AUTH_TYPE' => 'Basic']],
            'user without auth type (nginx without login)' => [['REMOTE_ADDR' => '192.168.1.20', 'HTTP_HOST' => 'chevo.lan', 'REMOTE_USER' => 'admin']],
            'blank user' => [['REMOTE_ADDR' => '192.168.1.20', 'HTTP_HOST' => 'chevo.lan', 'REMOTE_USER' => ' ', 'AUTH_TYPE' => 'Basic']],
        ];
    }

    /**
     * A user the web server logged in passes from anywhere, behind a proxy too.
     */
    public function testWebServerLoginPasses(): void
    {
        $this->assertTrue(LocalAccess::allows([
            'REMOTE_ADDR' => '192.168.1.20', 'HTTP_HOST' => 'chevo.lan', 'REMOTE_USER' => 'admin', 'AUTH_TYPE' => 'Basic',
            'HTTP_X_FORWARDED_FOR' => '10.0.0.9',
        ]));
    }
}
