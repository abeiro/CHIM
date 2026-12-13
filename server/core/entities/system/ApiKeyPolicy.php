<?php

/**
 * Decides which global API key providers a connector may use, from its saved kind, driver and URL only.
 *
 * Each connector driver allows a fixed family of DwemerDistro Core provider
 * IDs, limited to the IDs Core's CHIM contract names. A linked badge is
 * usable by a connector only when the provider it was bound for is in that
 * family and the key's origin is exactly the origin of the URL the driver
 * calls. An openaijson LLM connector may use a Ploofy global key; speech,
 * vision and the other drivers keep their own families. Labels are never
 * read, no provider is guessed from a URL, and a refused key is never
 * retried under another provider. A Jev decision
 * connector whose effective decisions endpoint is on OpenRouter's official
 * HTTPS origin may use OpenRouter keys there; drivers without a family (other
 * Jev decision connectors, local TTS services and local Whisper) keep working
 * with local badges only.
 */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Drivers\Llm\Drivers\JevDecisionsDriver;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Drivers\Tts\TTSWrapper;

final class ApiKeyPolicy
{
    public const KINDS = ['llm', 'tts', 'stt', 'itt'];

    /** The driver name policy uses for LLM decision connectors off OpenRouter's origin, which never take a global key. */
    public const DECISION_DRIVER = 'jev';

    /** The driver name policy uses for LLM decision connectors whose decisions endpoint is on OpenRouter's official origin. */
    public const OPENROUTER_DECISION_DRIVER = 'jev_openrouter';

    /** The only providers an OpenRouter decision connector may use; kept out of table() so clients offer no new choice. */
    private const OPENROUTER_DECISION_PROVIDERS = ['openrouter'];

    /** Kind => connector driver => the Core provider IDs whose global keys it may use. */
    private const PROVIDERS = [
        'llm' => [
            // Ploofy speaks the OpenAI chat API, so its global key belongs to this driver alone.
            'openaijson' => ['openai', 'custom_openai', 'ploofy'],
            'openrouterjson' => ['openrouter'],
        ],
        'tts' => [
            'inworld' => ['inworld'],
            'cartesia' => ['cartesia'],
        ],
        'stt' => [
            'openai' => ['openai', 'custom_openai'],
            'deepgram' => ['deepgram'],
            'inworld' => ['inworld'],
        ],
        'itt' => [
            'openrouter' => ['openrouter'],
            'openai' => ['openai'],
            'local' => ['custom_openai'],
        ],
    ];

    /**
     * Returns the Core providers whose global keys a connector of this kind and driver may use.
     *
     * @return list<string>
     */
    public static function providers(string $kind, string $driver): array
    {
        // Music uses the single global default at dispatch. It has no editable badge binding.
        if ($kind === 'music') {
            return match ($driver) {
                'suno' => ['sunoapi'],
                'minimax' => ['fal'],
                'eleven' => ['elevenlabs'],
                'ace' => ['ace_step'],
                default => [],
            };
        }
        if ($kind === 'llm' && $driver === self::OPENROUTER_DECISION_DRIVER) {
            return self::OPENROUTER_DECISION_PROVIDERS;
        }

        return self::PROVIDERS[$kind][$driver] ?? [];
    }

    /**
     * Returns the whole policy, for clients that offer only allowed choices.
     *
     * @return array<string, array<string, list<string>>>
     */
    public static function table(): array
    {
        return self::PROVIDERS;
    }

    /**
     * Tells whether a key bound for $provider may serve a connector of this kind and driver.
     */
    public static function allows(string $kind, string $driver, ?string $provider): bool
    {
        return $provider !== null && in_array($provider, self::providers($kind, $driver), true);
    }

    /**
     * Describes how a saved connector uses a key: its driver for policy, the URL its driver calls and that URL's origin.
     *
     * $row holds the saved driver and url columns, and model for LLM connectors.
     * The endpoint is exactly the URL the runtime driver sends to, so a key is
     * resolved and bound for the actual call, never for a URL a client typed.
     * A decision connector's endpoint is JevDecisionsDriver's effective URL
     * (a legacy OpenRouter chat URL maps to the decisions URL); only when that
     * URL is on OpenRouter's official HTTPS origin may it take an OpenRouter key.
     *
     * @param array<string, mixed> $row
     * @return array{kind: string, driver: string, endpoint: string, origin: ?string, providers: list<string>}
     */
    public static function connectorUse(string $kind, array $row): array
    {
        $driver = strtolower(trim((string) ($row['driver'] ?? '')));
        $url = trim((string) ($row['url'] ?? ''));
        if ($kind === 'llm' && LLMWrapper::isDecisionOnly(is_string($row['model'] ?? null) ? $row['model'] : null, parse_url($url) ?: [])) {
            $effective = JevDecisionsDriver::effectiveEndpoint($url);
            $url = $effective ?? $url;
            $driver = $effective !== null && self::origin($effective) === self::origin(JevDecisionsDriver::DEFAULT_ENDPOINT)
                ? self::OPENROUTER_DECISION_DRIVER
                : self::DECISION_DRIVER;
        }
        if ($kind === 'tts') {
            $url = TTSWrapper::effectiveUrl($driver, $url);
        }

        return ['kind' => $kind, 'driver' => $driver, 'endpoint' => $url, 'origin' => self::origin($url),
            'providers' => self::providers($kind, $driver)];
    }

    /**
     * Returns the origin of an HTTP(S) URL as scheme://host[:port], lower case and without a default port.
     */
    public static function origin(string $url): ?string
    {
        $parts = parse_url(trim($url));
        if (!is_array($parts) || isset($parts['user']) || isset($parts['pass'])) {
            return null;
        }
        $scheme = strtolower((string) ($parts['scheme'] ?? ''));
        $host = strtolower((string) ($parts['host'] ?? ''));
        if (!in_array($scheme, ['http', 'https'], true) || $host === '') {
            return null;
        }
        $port = $parts['port'] ?? null;
        $default = $scheme === 'https' ? 443 : 80;

        return $scheme . '://' . $host . ($port === null || $port === $default ? '' : ':' . $port);
    }
}
