<?php

/**
 * Starts and finishes distro assistant turns for the web and game routes.
 *
 * accept() checks the switches, rate limits and the one-open-turn rule and stores the user's line and a
 * queued turn. With the DwemerDistro assistant (the default brain) the routes hand it to AssistantRelay. With the
 * local brain, execute() runs it under the installation-wide assistant lock (one model turn at a time), with the
 * configured connector, and never throws: failures become a failed turn with fixed text.
 */
declare(strict_types=1);

namespace Chim\Managers\AssistantManager;

use Chim\Core\Entities\System\AssistantStore;
use Chim\Core\Entities\System\WorkerUnit;
use Chim\Lib\Logger;
use Chim\Workers\LlmTextCompletion;
use DomainException;
use InvalidArgumentException;
use Throwable;

final class AssistantRunner
{
    public const LIMITS = ['web' => 20, 'game' => 10];
    private const WINDOW_SECONDS = 600;
    private const MAX_TOKENS = 1200;
    private const LOCK_WAIT_SECONDS = 45;

    /**
     * Validates and stores a user's line as a queued turn; returns the turn id.
     *
     * @throws InvalidArgumentException For empty or oversized text.
     * @throws DomainException With reason disabled, busy, rate_limited or no_connector.
     */
    public static function accept(string $conversationId, string $surface, string $text, string $source, ?string $operationId = null, ?string $sessionId = null): string
    {
        $text = self::cleanText($text);
        $settings = AssistantSettings::all();
        if (!$settings['enabled'] || ($surface === 'game' && !$settings['in_game'])) {
            throw new DomainException('disabled');
        }
        // Only the local model loop needs a CHIM 4 connector; the DwemerDistro assistant brings its own engine.
        if ($settings['brain'] === 'local' && AssistantSettings::connector() === null) {
            throw new DomainException('no_connector');
        }
        if (AssistantStore::recentTurns($surface, self::WINDOW_SECONDS) >= self::LIMITS[$surface]) {
            throw new DomainException('rate_limited');
        }
        if (AssistantStore::hasOpenTurn($conversationId)) {
            throw new DomainException('busy');
        }
        $turnId = AssistantStore::startTurn($conversationId, $source, $operationId, $sessionId);
        AssistantStore::addMessage($conversationId, $turnId, 'user', $text, $source === 'ptt' ? ['source' => 'ptt'] : null);
        AssistantStore::touch($conversationId, mb_substr($text, 0, 60, 'UTF-8'));

        return $turnId;
    }

    /**
     * Runs a queued turn to the end; never throws.
     *
     * @param array{surface: string, page?: ?string, game_actions?: bool, console?: bool} $context
     * @return array{state: string, text: string, spoken: string, action: ?array<string, mixed>, console?: list<string>}
     */
    public static function execute(string $turnId, array $context): array
    {
        @set_time_limit(240);
        $locked = false;
        try {
            $deadline = time() + self::LOCK_WAIT_SECONDS;
            while (!($locked = WorkerUnit::tryLock(AssistantService::PURPOSE, 0)) && time() < $deadline) {
                if ((AssistantStore::turn($turnId)['state'] ?? null) !== 'queued') {
                    break;
                }
                usleep(500000);
            }
            if (!$locked) {
                AssistantStore::moveTurn($turnId, ['queued'], 'failed', 'busy');

                return ['state' => 'failed', 'text' => 'The assistant is busy with another question. Try again in a moment.', 'spoken' => 'I am busy right now. Try again in a moment.', 'action' => null];
            }
            $connector = AssistantSettings::connector();
            if ($connector === null) {
                AssistantStore::moveTurn($turnId, ['queued'], 'failed', 'no_connector');

                return ['state' => 'failed', 'text' => 'Choose a model for the assistant in its settings first.', 'spoken' => 'Choose a model for me in the assistant settings first.', 'action' => null];
            }
            // 60 s per model call keeps a whole turn well inside the 600 s life of a game message.
            $service = new AssistantService(new LlmTextCompletion($connector['id'], ['max_tokens' => self::MAX_TOKENS], 45.0, 60.0));

            return $service->run($turnId, $context);
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'AssistantRunner', 'execute_failed (' . $exception::class . ')');
            AssistantStore::moveTurn($turnId, ['queued', 'running'], 'failed', 'error');

            return ['state' => 'failed', 'text' => 'The assistant failed. Please try again.', 'spoken' => 'Something went wrong. Please try again.', 'action' => null];
        } finally {
            if ($locked) {
                WorkerUnit::unlock(AssistantService::PURPOSE, 0);
            }
        }
    }

    /**
     * Cancels a queued or running turn; returns whether it was open.
     */
    public static function cancel(string $turnId): bool
    {
        if (!AssistantStore::moveTurn($turnId, ['queued', 'running'], 'cancelled')) {
            return false;
        }
        // A DwemerDistro-answered turn also stops its Core request (a short loopback call).
        AssistantRelay::cancelCore(AssistantStore::turn($turnId));

        return true;
    }

    /**
     * Checks and normalizes the user's text.
     */
    public static function cleanText(mixed $text): string
    {
        if (!is_string($text) || !mb_check_encoding($text, 'UTF-8')) {
            throw new InvalidArgumentException('Text must be UTF-8.');
        }
        $text = trim(preg_replace('/[\x00-\x08\x0B\x0C\x0E-\x1F\x7F]/', ' ', $text) ?? '');
        if ($text === '' || mb_strlen($text, 'UTF-8') > AssistantService::MAX_MESSAGE_CHARS) {
            throw new InvalidArgumentException('Text must be 1 to ' . AssistantService::MAX_MESSAGE_CHARS . ' characters.');
        }

        return $text;
    }
}
