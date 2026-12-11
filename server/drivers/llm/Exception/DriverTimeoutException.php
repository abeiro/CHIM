<?php

/**
 * Reports an LLM request that took longer than its configured time limits.
 */
declare(strict_types=1);

namespace Chevo\Drivers\Llm\Exception;

class DriverTimeoutException extends DriverRequestException
{
}
