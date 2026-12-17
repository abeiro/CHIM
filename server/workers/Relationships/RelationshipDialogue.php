<?php

/** Handles the optional exact native relationship echo for an admitted dialogue request. */
declare(strict_types=1);

namespace Chim\Workers\Relationships;

use Chim\Core\Entities\Relationships\RelationshipLoadRequest;
use Chim\Core\Entities\Relationships\RelationshipPair;
use Chim\Core\Entities\System\ContextEvent;
use Chim\Core\Entities\System\Playthrough;
use Chim\Core\Entities\System\RelationshipSession;
use Chim\Lib\Logger;
use Chim\Managers\PluginManager\CoreEvents;
use Throwable;

final readonly class RelationshipDialogue
{
    /** Captures only the qualified grant, exact applied parent and existing offer. */
    private function __construct(public string $grant, public ?string $parent, public ?string $offer, public array $seen)
    {
    }

    /** Invalid or stale optional fields leave ordinary dialogue unchanged. */
    public static function accept(string $playthrough, mixed $session, mixed $context): ?self
    {
        if (!RelationshipLoadRequest::isUuid($session) || !is_array($context) || count($context) !== 4 || ($context['version'] ?? null) !== 1
            || !RelationshipLoadRequest::isUuid($context['grant'] ?? null) || !array_key_exists('token', $context)
            || ($context['token'] !== null && !RelationshipLoadRequest::isUuid($context['token']))
            || !is_array($context['evidence_ids'] ?? null) || !array_is_list($context['evidence_ids'])
            || count($context['evidence_ids']) > 32
        ) {
            return null;
        }
        $seen = [];
        foreach ($context['evidence_ids'] as $id) {
            if (!RelationshipLoadRequest::isUuid($id) || isset($seen[$id])) {
                return null;
            }
            $seen[$id] = true;
        }
        try {
            $result = Playthrough::withActivePlaythrough(
                $playthrough,
                static fn (): ?array => RelationshipSession::acceptDialogue($playthrough, $session, $context),
                serializeDialogue: true
            );
        } catch (Throwable) {
            Logger::log(Logger::ERROR, 'RelationshipDialogue', 'relationship_context_unavailable');
            return null;
        }
        $state = $result['result'] ?? null;
        if (($result['outcome'] ?? null) === Playthrough::ACCEPTED && is_array($state['settled'] ?? null)) {
            CoreEvents::relationshipsSettled($playthrough, $state['settled']['token'], $state['settled']['parent']);
        }

        return $state === null ? null : new self($state['grant_id'], $state['applied_token'], $state['offered_token'], $state['seen']);
    }

    /** Resolves the one direct pair for an already admitted prompt. */
    public function effective(string $playthrough, string $session, RelationshipPair $pair): ?array
    {
        if ($this->parent === null) {
            return null;
        }
        try {
            $result = Playthrough::withActivePlaythrough(
                $playthrough,
                fn (): ?array => RelationshipSession::effective($playthrough, $session, $this->grant, $this->parent, $pair),
                serializeDialogue: true
            );
        } catch (Throwable) {
            Logger::log(Logger::ERROR, 'RelationshipDialogue', 'relationship_prompt_state_unavailable');
            return null;
        }

        return $result['result'] ?? null;
    }

    /** Freezes the original accepted player input without copying its text into the queue manifest. */
    public static function inputHash(?int $eventId): ?string
    {
        $input = $eventId === null ? null : ContextEvent::find($eventId);
        $text = $input?->getPayload()['text'] ?? null;

        return is_string($text) && $text !== '' && strlen($text) <= 768 ? hash('sha256', $text) : null;
    }
}
