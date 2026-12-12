<?php

/** Sends one bounded relationship evaluation through chim's existing LLM wrapper. */
declare(strict_types=1);

namespace Chim\Workers\Relationships;

use Chim\Drivers\Llm\LLMRequest;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Drivers\Llm\Logging\DatabaseLlmRequestRecorder;
use Chim\Workers\TextCompletion;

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
            // Room for the evaluation, and for a reasoning model's thinking, whatever the connector's own limit.
            options: ['max_tokens' => 1500],
            meta: ['omit_payload_logs' => true] + $meta,
        ))->content;
    }
}
