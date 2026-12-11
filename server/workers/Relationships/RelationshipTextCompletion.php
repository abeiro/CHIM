<?php

/** Sends one bounded relationship evaluation through chevo's existing LLM wrapper. */
declare(strict_types=1);

namespace Chevo\Workers\Relationships;

use Chevo\Drivers\Llm\LLMRequest;
use Chevo\Drivers\Llm\LLMWrapper;
use Chevo\Drivers\Llm\Logging\DatabaseLlmRequestRecorder;
use Chevo\Workers\TextCompletion;

final class RelationshipTextCompletion implements TextCompletion
{
    private ?LLMWrapper $wrapper = null;

    /** The worker resolves this background connector before creating the completion. */
    public function __construct(private readonly int $connectorId)
    {
    }

    /** Keeps the provider deadline below the service watchdog and caps the response. */
    public function complete(array $messages, bool $json, array $meta): string
    {
        $this->wrapper ??= LLMWrapper::fromConnectorId($this->connectorId, new DatabaseLlmRequestRecorder());

        return $this->wrapper->fastRequest(new LLMRequest(
            messages: $messages,
            stream: false,
            jsonMode: $json,
            readTimeout: 20.0,
            totalTimeout: 35.0,
            maxResponseBytes: 32768,
            meta: ['omit_payload_logs' => true] + $meta,
        ))->content;
    }
}
