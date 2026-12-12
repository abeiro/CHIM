<?php

/**
 * Calls the MiniMe service (github.com/abeiro/minimev2) over HTTP.
 *
 * MiniMe offers POST /memory-trigger, POST /action-trigger and POST /embed,
 * all taking {"text": "..."}. A dialogue line asks /action-trigger and /embed
 * in parallel within one 400 ms budget, so MiniMe costs one round trip; the
 * memory answer is not asked for, because every line searches memories (see
 * MemoryManager). start() sends the two calls and collects them later, so the
 * dialogue can ask MiniMe while it admits the line. A caller may pass a tighter
 * remaining limit or a longer background timeout. A call that fails,
 * times out or answers INVALID gives no answer instead of an error: the
 * dialogue must never wait on, or break because of, MiniMe.
 *
 * The client exists only while MiniMe is switched on and has a URL. It then
 * always asks /embed for the installed 384-number model. A call that does
 * not return that model gives no embedding, and memory search uses full-text
 * search for that line.
 */
declare(strict_types=1);

namespace Chim\Managers\MemoryManager\MiniMe;

use Chim\Core\Entities\System\Memory;
use Chim\Lib\Logger;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\MemoryManager\DialogueIntent;
use Closure;
use CurlHandle;

final class MiniMeClient implements MiniMeClientInterface
{
    private const ACTION_TRIGGER = '/action-trigger';
    private const EMBED = '/embed';

    /** Time budget of the MiniMe calls of one dialogue line. Background work passes its own. */
    public const DIALOGUE_BUDGET_MS = 400;

    /** @var array<string, float> How long each call of the last analyze() took, in milliseconds, by endpoint. */
    private array $lastDurationsMs = [];

    /**
     * Keeps the service address and the time budget of a call.
     */
    public function __construct(
        private readonly string $baseUrl,
        private readonly int $timeoutMs,
    ) {
    }

    /**
     * Creates a client for the configured MiniMe URL, or returns null when off or out of time.
     *
     * Dialogue calls use DIALOGUE_BUDGET_MS. $timeoutMs replaces that budget:
     * a tighter remaining limit, or a longer background call. No client is
     * built while MiniMe is off, so nothing is called.
     *
     * @param int|null $timeoutMs Replaces the dialogue budget for this client, when given.
     */
    public static function fromConfig(?int $timeoutMs = null): ?self
    {
        $url = ConfigManager::getMiniMeUrl();
        if ($url === null || $timeoutMs !== null && $timeoutMs <= 0) {
            return null;
        }

        return new self($url, $timeoutMs ?? self::DIALOGUE_BUDGET_MS);
    }

    /**
     * Returns this client's time budget, in milliseconds.
     */
    public function budgetMs(): int
    {
        return $this->timeoutMs;
    }

    /**
     * Asks for the action trigger and the embedding of a line in parallel, within one time budget; the memory answer is always null.
     */
    public function analyze(string $text): DialogueIntent
    {
        return $this->start($text)();
    }

    /**
     * Sends both calls of analyze() now and returns the function that waits for their answers.
     *
     * The budget counts from now, so the caller may do other work while MiniMe answers. Collecting
     * never waits past the budget; an answer that arrived meanwhile is still read when collected later.
     * The returned function may be given a callback that it calls between short waits while MiniMe answers.
     *
     * @return Closure(?Closure=): DialogueIntent
     */
    public function start(string $text): Closure
    {
        $handles = [
            'action' => $this->postHandle(self::ACTION_TRIGGER, $text),
            'embed' => $this->postHandle(self::EMBED, $text),
        ];
        $multi = curl_multi_init();
        foreach ($handles as $handle) {
            // Only the polling below ends the wait, so cURL never drops an answer that is collected late.
            curl_setopt($handle, CURLOPT_TIMEOUT_MS, 0);
            curl_multi_add_handle($multi, $handle);
        }
        // Keep the polling wait inside the same budget as both transfers.
        $deadline = hrtime(true) + $this->timeoutMs * 1_000_000;
        // Both requests are sent before returning, so MiniMe works while the caller does.
        $bodyBytes = strlen(self::requestBody($text));
        do {
            $status = curl_multi_exec($multi, $running);
            $remaining = ($deadline - hrtime(true)) / 1_000_000_000;
            $sent = curl_getinfo($handles['action'], CURLINFO_SIZE_UPLOAD_T) >= $bodyBytes
                && curl_getinfo($handles['embed'], CURLINFO_SIZE_UPLOAD_T) >= $bodyBytes;
            if ($sent || $running === 0 || $status !== CURLM_OK || $remaining <= 0) {
                break;
            }
            curl_multi_select($multi, min(0.05, $remaining));
        } while (true);

        return function (?Closure $whileWaiting = null) use ($handles, $multi, $deadline): DialogueIntent {
            do {
                $status = curl_multi_exec($multi, $running);
                $remaining = ($deadline - hrtime(true)) / 1_000_000_000;
                if ($running === 0 || $status !== CURLM_OK || $remaining <= 0) {
                    break;
                }
                if ($whileWaiting !== null) {
                    $whileWaiting();
                }
                // Shorter waits while a callback runs between them, so it is called soon after it has work to do.
                curl_multi_select($multi, min($whileWaiting === null ? 0.05 : 0.002, $remaining));
            } while (true);
            // Past the budget, an answer already received is read without waiting for more.
            for ($reads = 0; $running > 0 && $status === CURLM_OK && $reads < 100 && curl_multi_select($multi, 0.0) > 0; $reads++) {
                $status = curl_multi_exec($multi, $running);
            }

            // A handle run by curl_multi reports its transfer error here, not through curl_error().
            $errors = [];
            while (($info = curl_multi_info_read($multi)) !== false) {
                $errors[spl_object_id($info['handle'])] = $info['result'] === CURLE_OK ? '' : curl_strerror($info['result']);
            }
            $answers = [];
            $this->lastDurationsMs = [];
            foreach ($handles as $name => $handle) {
                $this->lastDurationsMs[$name] = round(1000 * (float) curl_getinfo($handle, CURLINFO_TOTAL_TIME), 1);
                $error = $errors[spl_object_id($handle)] ?? 'no answer within the time budget';
                $answers[$name] = $this->decode($handle, (string) curl_multi_getcontent($handle), $error);
                curl_multi_remove_handle($multi, $handle);
            }
            curl_multi_close($multi);

            return new DialogueIntent(
                null,
                self::triggerOf($answers['action']),
                $this->vectorOf($answers['embed'])
            );
        };
    }

    /**
     * Returns how long each call of the last analyze() took, in milliseconds: action and embed.
     *
     * @return array<string, float>
     */
    public function lastDurationsMs(): array
    {
        return $this->lastDurationsMs;
    }

    /**
     * Returns the embedding of a text, or null when MiniMe did not answer with the installed model.
     *
     * @return array<int, float>|null
     */
    public function embed(string $text): ?array
    {
        $handle = $this->postHandle(self::EMBED, $text);
        $body = curl_exec($handle);

        return $this->vectorOf($this->decode($handle, is_string($body) ? $body : '', curl_error($handle)));
    }

    /**
     * Names the vectors this client writes. Saved size overrides do not change it.
     */
    public function modelName(): string
    {
        return Memory::EMBEDDING_MODEL;
    }

    /**
     * Prepares a JSON POST of {"text": ...} to one endpoint, limited to the time budget.
     */
    private function postHandle(string $endpoint, string $text): CurlHandle
    {
        $handle = curl_init($this->baseUrl . $endpoint);
        curl_setopt_array($handle, [
            CURLOPT_POST => true,
            CURLOPT_POSTFIELDS => self::requestBody($text),
            CURLOPT_HTTPHEADER => ['Content-Type: application/json', 'Accept: application/json'],
            CURLOPT_RETURNTRANSFER => true,
            CURLOPT_TIMEOUT_MS => $this->timeoutMs,
            CURLOPT_CONNECTTIMEOUT_MS => $this->timeoutMs,
            CURLOPT_NOSIGNAL => true,
        ]);

        return $handle;
    }

    /**
     * Encodes the {"text": ...} body every endpoint takes.
     */
    private static function requestBody(string $text): string
    {
        return json_encode(['text' => $text], JSON_THROW_ON_ERROR | JSON_INVALID_UTF8_SUBSTITUTE);
    }

    /**
     * Returns the decoded JSON answer of a finished call, or null (logged) when it failed; $error is curl's error, '' for none.
     *
     * @return array<string, mixed>|null
     */
    private function decode(CurlHandle $handle, string $body, string $error): ?array
    {
        $url = (string) curl_getinfo($handle, CURLINFO_EFFECTIVE_URL);
        $status = (int) curl_getinfo($handle, CURLINFO_RESPONSE_CODE);
        if ($error !== '' || $status !== 200) {
            Logger::log(Logger::INFO, 'MiniMe', "{$url} gave no answer: " . ($error !== '' ? $error : "HTTP {$status}"));
            return null;
        }
        $answer = json_decode($body, true);

        return is_array($answer) ? $answer : null;
    }

    /**
     * Reads a trigger answer: true for TRIGGER, false for NO_TRIGGER, null for anything else.
     *
     * @param array<string, mixed>|null $answer
     */
    private static function triggerOf(?array $answer): ?bool
    {
        return match ($answer['label'] ?? null) {
            'TRIGGER' => true,
            'NO_TRIGGER' => false,
            default => null,
        };
    }

    /**
     * Reads an embedding answer, checking the legacy vector size and any declared model name.
     *
     * @param array<string, mixed>|null $answer
     * @return array<int, float>|null
     */
    private function vectorOf(?array $answer): ?array
    {
        $vector = $answer['embedding'] ?? null;
        // Stock MiniMe responses predate model metadata and use the bundled model.
        $model = $answer['model'] ?? Memory::EMBEDDING_MODEL;
        if (!is_array($vector) || count($vector) !== Memory::EMBEDDING_DIMENSIONS || !array_is_list($vector)
            || $model !== Memory::EMBEDDING_MODEL
            || ($answer['dimensions'] ?? Memory::EMBEDDING_DIMENSIONS) !== Memory::EMBEDDING_DIMENSIONS) {
            if ($answer !== null) {
                Logger::log(
                    Logger::INFO,
                    'MiniMe',
                    '/embed did not return a compatible ' . Memory::EMBEDDING_MODEL . ' vector.'
                );
            }
            return null;
        }
        foreach ($vector as $value) {
            if ((!is_float($value) && !is_int($value)) || !is_finite((float) $value)) {
                return null;
            }
        }

        return array_map('floatval', $vector);
    }
}
