<?php

/**
 * Describes one HTTP POST request together with its time and size limits.
 */
declare(strict_types=1);

namespace Chevo\Drivers\Llm\Http;

use SensitiveParameter;
use SensitiveParameterValue;

final class HttpRequest
{
    // Headers carry the API key, so they are wrapped to keep them out of dumps and exports.
    private readonly SensitiveParameterValue $headers;

    /**
     * Creates the request. Header values may contain secrets and are never dumped.
     *
     * @param array<string, string> $headers
     */
    public function __construct(
        public readonly string $url,
        #[SensitiveParameter] array $headers,
        public readonly string $body,
        public readonly float $connectTimeout,
        public readonly float $totalTimeout,
        public readonly int $maxResponseBytes,
    ) {
        $this->headers = new SensitiveParameterValue($headers);
    }

    /**
     * Returns the request headers, keyed by header name.
     *
     * @return array<string, string>
     */
    public function getHeaders(): array
    {
        return $this->headers->getValue();
    }
}
