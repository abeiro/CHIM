<?php

/**
 * Runs bin/settings-migration.php in a child process for the refusals that need no database.
 */
declare(strict_types=1);

namespace Chevo\Tests\ConfigManager;

use PHPUnit\Framework\TestCase;

final class SettingsMigrationCommandTest extends TestCase
{
    private const SCRIPT = __DIR__ . '/../../bin/settings-migration.php';

    public function testUnknownCommandPrintsUsage(): void
    {
        [$code, $output] = $this->runScript([PHP_BINARY, self::SCRIPT, 'apply']);

        self::assertSame(2, $code);
        self::assertSame('', $output);
    }

    /** The SAPI check comes before the autoloader, argv and the boot, wherever php-cgi is missing too. */
    public function testSapiCheckComesFirst(): void
    {
        $source = (string) file_get_contents(self::SCRIPT);
        $guard = strpos($source, "if (PHP_SAPI !== 'cli')");
        self::assertNotFalse($guard);
        foreach (['require ', '$argv', 'Database::boot()'] as $later) {
            self::assertGreaterThan($guard, strpos($source, $later), $later);
        }
    }

    /** Another SAPI gets nothing: the script stops before it loads anything or reads argv. */
    public function testOtherSapiGetsNothing(): void
    {
        $cgi = dirname(PHP_BINARY) . DIRECTORY_SEPARATOR . (PHP_OS_FAMILY === 'Windows' ? 'php-cgi.exe' : 'php-cgi');
        if (!is_file($cgi)) {
            $this->markTestSkipped('php-cgi is not installed beside ' . PHP_BINARY . '.');
        }
        [$code, $output] = $this->runScript([$cgi, '-f', self::SCRIPT, 'status']);

        self::assertSame(1, $code);
        self::assertStringNotContainsString('{', $output);
        self::assertStringNotContainsString('Usage', $output);
    }

    /**
     * @param list<string> $command
     * @return array{0: int, 1: string} The exit code and standard output.
     */
    private function runScript(array $command): array
    {
        $process = proc_open($command, [1 => ['pipe', 'w'], 2 => ['pipe', 'w']], $pipes);
        self::assertIsResource($process);
        $output = stream_get_contents($pipes[1]);
        stream_get_contents($pipes[2]);
        fclose($pipes[1]);
        fclose($pipes[2]);

        return [proc_close($process), (string) $output];
    }
}
