<?php

/**
 * Proves the request shape, WAV handling and main refusals of the Piper and Kokoro drivers.
 */
declare(strict_types=1);

namespace Chevo\Tests\Tts;

use Chevo\Drivers\Tts\Drivers\AbstractHttpTtsDriver;
use Chevo\Drivers\Tts\Drivers\KokoroDriver;
use Chevo\Drivers\Tts\Drivers\PiperTtsDriver;
use Chevo\Drivers\Tts\Exception\TTSRequestException;
use Chevo\Drivers\Tts\Storage\AudioCache;
use Chevo\Drivers\Tts\TTSDriverSettings;
use Chevo\Drivers\Tts\TTSRequest;
use Chevo\Drivers\Tts\TTSWrapper;
use Chevo\Tests\Tts\Support\FakeTtsTransport;
use Chevo\Tests\Tts\Support\TemporaryDirectory;
use PHPUnit\Framework\TestCase;

final class LocalAndAzureTtsDriversTest extends TestCase
{
    private string $cacheDirectory;
    private string $previousErrorLog;

    protected function setUp(): void
    {
        $this->cacheDirectory = TemporaryDirectory::create();
        // Driver failures are logged; they go to a file beside the cache so the test output stays clean.
        $this->previousErrorLog = (string) ini_get('error_log');
        ini_set('error_log', $this->cacheDirectory . '-log.txt');
    }

    protected function tearDown(): void
    {
        ini_set('error_log', $this->previousErrorLog);
        TemporaryDirectory::remove($this->cacheDirectory);
        if (is_file($this->cacheDirectory . '-log.txt')) {
            unlink($this->cacheDirectory . '-log.txt');
        }
    }

    /**
     * Piper gets text, voice and a clamped length scale, plus only the optional values that are set.
     */
    public function testPiperRequestAndWav(): void
    {
        $transport = new FakeTtsTransport([self::wav()]);
        $driver = $this->createDriver(PiperTtsDriver::class, 'piper-tts', $transport, 'http://127.0.0.1:5000/synthesize', [
            'length_scale' => 9,
            'noise_scale' => 0.05,
            'noise_w_scale' => 0.8,
            'speaker_id' => '3',
            'imported_chim_voice_compat' => ['voice_map' => ['MaleNord' => 'en_US-ryan-high']],
        ]);

        $path = $driver->synthesize('Hello.', 'a.wav', '', [], 'malenord');

        $request = $transport->requests[0];
        $this->assertSame('http://127.0.0.1:5000/synthesize', $request->url);
        $this->assertArrayNotHasKey('Authorization', $request->getHeaders());
        $this->assertSame(
            ['text' => 'Hello.', 'voice' => 'en_US-ryan-high', 'length_scale' => 4, 'noise_w_scale' => 0.8, 'speaker_id' => 3],
            $transport->lastBody()
        );
        $this->assertIsString($path);
        $this->assertSame(PiperTtsDriver::DEFAULT_URL, TTSWrapper::effectiveUrl('piper-tts', ''));
    }

    /**
     * Kokoro sends explicit voices as they are, translates Skyrim voice types, and asks for one WAV without streaming.
     */
    public function testKokoroRequestAndVoices(): void
    {
        $transport = new FakeTtsTransport([self::wav()]);
        $driver = $this->createDriver(KokoroDriver::class, 'kokoro', $transport, 'http://127.0.0.1:8880/v1/audio/speech', ['speed' => '1.2'], 'remote-key');

        $this->assertIsString($driver->synthesize('Hi.', 'a.wav', '', [], 'MaleNord'));
        $driver->synthesize('Hi.', 'b.wav', '', [], 'am_fenrir+am_onyx');

        $request = $transport->requests[0];
        $this->assertSame('http://127.0.0.1:8880/v1/audio/speech', $request->url);
        $this->assertSame('Bearer remote-key', $request->getHeaders()['Authorization']);
        $this->assertSame(
            '{"model":"kokoro","input":"Hi.","voice":"am_michael","response_format":"wav","speed":1.2,"stream":false}',
            $request->body
        );
        $this->assertSame('am_fenrir+am_onyx', $transport->lastBody()['voice']);
        $this->assertTrue($driver->speaksGameVoice('femalenord', null));
    }

    /**
     * An unknown Kokoro voice is refused instead of being spoken with a default.
     */
    public function testKokoroRefusesUnknownVoice(): void
    {
        $transport = new FakeTtsTransport([self::wav()]);
        $driver = $this->createDriver(KokoroDriver::class, 'kokoro', $transport, 'http://127.0.0.1:8880');

        $this->expectException(TTSRequestException::class);
        $this->expectExceptionMessage('does not know the voice "malenewcustom"');
        $driver->open(new TTSRequest('Hi.', 'a.wav', 'malenewcustom'));
    }

    /**
     * Creates a driver of the given class with settings for a test connector.
     *
     * @param class-string<AbstractHttpTtsDriver> $class
     * @param array<string, mixed> $metadata
     */
    private function createDriver(string $class, string $name, FakeTtsTransport $transport, string $url, array $metadata = [], string $apiKey = ''): AbstractHttpTtsDriver
    {
        return new $class(
            new TTSDriverSettings($name, $url, $apiKey, 30, $name, 'voiceid', $metadata),
            $transport,
            new AudioCache($this->cacheDirectory)
        );
    }

    /**
     * Returns a short 24 kHz 16-bit mono PCM WAV file.
     */
    private static function wav(): string
    {
        $audio = str_repeat("\x01\x02", 1000);

        return 'RIFF' . pack('V', 36 + strlen($audio)) . 'WAVEfmt ' . pack('VvvVVvv', 16, 1, 1, 24000, 48000, 2, 16)
            . 'data' . pack('V', strlen($audio)) . $audio;
    }
}
