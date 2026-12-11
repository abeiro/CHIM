<?php

/**
 * Stands in for a future reference type, such as locations, and records what it was asked to resolve.
 */
declare(strict_types=1);

namespace Chevo\Tests\ReferenceResolver\Support;

use Chevo\Managers\ReferenceResolver\PluginFormId;
use Chevo\Managers\ReferenceResolver\ReferenceResolution;
use Chevo\Managers\ReferenceResolver\ReferenceTypeResolver;

final class FakeReferenceTypeResolver implements ReferenceTypeResolver
{
    /** @var array<int, PluginFormId> */
    public array $received = [];

    /**
     * Creates a resolver for one type that answers with a fixed stable ID.
     */
    public function __construct(private readonly string $type, private readonly string $stableId)
    {
    }

    /**
     * Returns the configured reference type.
     */
    public function referenceType(): string
    {
        return $this->type;
    }

    /**
     * Records the decoded FormID and resolves it to the fixed stable ID.
     */
    public function resolve(PluginFormId $formId): ReferenceResolution
    {
        $this->received[] = $formId;

        return ReferenceResolution::resolved($this->type, $formId, $this->stableId);
    }
}
