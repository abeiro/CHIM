<?php

/**
 * Thrown by llm()->chat() when every connector route failed or the connector cannot be used.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager\Api;

use RuntimeException;

final class LlmCallFailedException extends RuntimeException
{
}
