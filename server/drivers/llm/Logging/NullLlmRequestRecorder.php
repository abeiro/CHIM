<?php

/**
 * A recorder that keeps nothing, for callers and tests that do not want requests logged.
 */
declare(strict_types=1);

namespace Chevo\Drivers\Llm\Logging;

use Chevo\Drivers\Llm\DriverSettings;
use Chevo\Drivers\Llm\LLMRequest;
use Chevo\Drivers\Llm\StreamHandle;
use Throwable;

final class NullLlmRequestRecorder implements LlmRequestRecorder
{
    /**
     * Ignores the request.
     */
    public function started(LLMRequest $request, DriverSettings $settings, ?array $requestBody): ?int
    {
        return null;
    }

    /**
     * Ignores the result.
     */
    public function finished(int $logId, ?StreamHandle $stream, ?Throwable $error, float $seconds): void
    {
    }
}
