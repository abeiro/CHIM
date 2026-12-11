<?php

/**
 * Builds, approves and runs the changes the distro assistant may propose.
 *
 * The model never runs anything. It names a proposal kind and arguments; this class validates them
 * against allowlists, builds the card from a preview (a Core preview for distro operations, the
 * current stored value for CHIM 4 settings) and stores it pending for TTL_SECONDS. Only decide()
 * with the proposal id, its plan hash and, where asked, the typed confirmation runs it, once, under
 * compare-and-swap. Results are verified where possible and every step is audited. Excluded entirely:
 * factory reset, database wipe or restore, deleting voices, memories or NPCs, keys, shell and SQL.
 */
declare(strict_types=1);

namespace Chevo\Managers\AssistantManager;

use Chevo\Core\Entities\System\AssistantStore;
use Chevo\Core\Entities\System\ConfigSetting;
use Chevo\Core\Entities\System\LlmConnector;
use Chevo\Core\Entities\System\SttConnector;
use Chevo\Core\Entities\System\TtsConnector;
use Chevo\Lib\Logger;
use Chevo\Managers\ConfigManager\ConfigManager;
use InvalidArgumentException;
use RuntimeException;
use Throwable;

final class AssistantProposals
{
    public const TTL_SECONDS = 90;
    public const MAX_PER_TEN_MINUTES = 6;
    private const VERBS = ['restart', 'start', 'stop', 'update'];
    // The CHIM server's own stack: stopping, restarting or updating it from a CHIM page would cut the run off mid-way.
    private const OWN_STACK = ['apache', 'apache2', 'postgresql', 'postgres', 'chevo'];

    /**
     * CHIM 4 settings the assistant may change: alias => [config key, kind, label].
     *
     * kind: bool, name, voice, choice, llm, tts, stt (the last three are connector ids).
     */
    private const SETTINGS = [
        'assistant.name' => [ConfigManager::ASSISTANT_NAME, 'name', 'Assistant name'],
        'assistant.voice' => [ConfigManager::ASSISTANT_VOICE, 'voice', 'Assistant in-game voice'],
        'assistant.tts_connector_id' => [ConfigManager::ASSISTANT_TTS_CONNECTOR_ID, 'tts', 'Assistant TTS connector'],
        'assistant.connector_id' => [ConfigManager::ASSISTANT_CONNECTOR_ID, 'llm', 'Assistant model'],
        'tts.npc_connector_id' => [ConfigManager::NPC_TTS_CONNECTOR_ID, 'tts', 'NPC voice connector'],
        'player.tts' => [ConfigManager::PLAYER_TTS, 'bool', 'Speak the player\'s lines'],
        'player.tts_connector_id' => [ConfigManager::PLAYER_TTS_CONNECTOR_ID, 'tts', 'Player voice connector'],
        'stt.connector_id' => [ConfigManager::STT_CONNECTOR_ID, 'stt', 'Speech-to-text connector'],
        'speech.open_mic.enabled' => [ConfigManager::OPEN_MIC_ENABLED, 'bool', 'Open mic'],
        'llm.background.default_connector_id' => [ConfigManager::LLM_DEFAULT, 'llm', 'Default background model'],
        'llm.background.large_connector_id' => [ConfigManager::LLM_BACKGROUND_LARGE, 'llm', 'Large background model'],
        'llm.conversation_mode' => [ConfigManager::CONVERSATION_MODE, 'choice', 'Chat mode'],
    ];

    /**
     * Describes the proposal kinds for the system prompt.
     *
     * @return array<string, array{description: string, args: array<string, string>}>
     */
    public static function definitions(): array
    {
        return [
            'distro_operation' => [
                'description' => 'Restart, start or stop a distro service/component, or update a server, through DwemerDistro (use operation_targets first).',
                'args' => ['target' => 'target id from operation_targets', 'verb' => 'restart, start, stop or update', 'branch' => 'only for update, optional'],
            ],
            'chevo_setting' => [
                'description' => 'Change one CHIM 4 setting. Allowed settings: ' . implode(', ', array_keys(self::SETTINGS)) . '.',
                'args' => ['setting' => 'one allowed setting', 'value' => 'new value (connector id number, true/false, text or a chat mode)'],
            ],
        ];
    }

    /**
     * Validates a model's proposal, builds its card from a preview and stores it pending.
     *
     * @param array<mixed> $args
     * @return array<string, mixed> The public card (for the transcript and the widget).
     * @throws InvalidArgumentException When the proposal is not allowed or malformed.
     * @throws RuntimeException When a preview cannot be made right now.
     */
    public static function propose(string $conversationId, ?string $turnId, string $surface, string $kind, array $args): array
    {
        if (AssistantStore::recentProposals(600) >= self::MAX_PER_TEN_MINUTES) {
            throw new InvalidArgumentException('Too many changes were proposed in the last minutes; ask the user to wait.');
        }
        [$card, $plan] = match ($kind) {
            'distro_operation' => self::previewOperation($args),
            'chevo_setting' => self::previewSetting($args),
            default => throw new InvalidArgumentException('Unknown proposal kind.'),
        };
        AssistantStore::voidPending($conversationId);
        $stored = AssistantStore::propose($conversationId, $turnId, $kind, $card, $plan, self::TTL_SECONDS);
        AssistantStore::audit($surface, 'assistant', 'proposed', [
            'proposal_id' => $stored['id'], 'kind' => $kind, 'target' => $card['target'] ?? null, 'plan_hash' => $stored['plan_hash'],
        ]);

        return self::publicCard(AssistantStore::proposal($stored['id']) ?? throw new RuntimeException('proposal_missing'));
    }

    /**
     * Decides a pending proposal: approve runs it once, cancel ends it. Returns the updated card.
     *
     * @return array<string, mixed>
     * @throws InvalidArgumentException For an unknown, expired, already decided or mismatched proposal.
     */
    public static function decide(string $proposalId, string $planHash, string $decision, ?string $confirmText, string $actor): array
    {
        $proposal = AssistantStore::proposal($proposalId);
        if ($proposal === null || !hash_equals((string) $proposal['plan_hash'], $planHash)) {
            throw new InvalidArgumentException('not_found');
        }
        if ($proposal['state'] !== 'pending') {
            throw new InvalidArgumentException('already_decided');
        }
        if ($proposal['expired'] === true) {
            if (AssistantStore::moveProposal($proposalId, 'pending', 'expired')) {
                AssistantStore::audit('web', $actor, 'expired', self::auditRow($proposal, 'expired'));
            }
            throw new InvalidArgumentException('expired');
        }
        if ($decision === 'cancel') {
            // An approval in another request may have taken it first; then this cancel changes nothing.
            if (!AssistantStore::moveProposal($proposalId, 'pending', 'cancelled')) {
                throw new InvalidArgumentException('already_decided');
            }
            AssistantStore::audit('web', $actor, 'cancelled', self::auditRow($proposal, 'cancelled'));
            self::note($proposal, 'Cancelled. Nothing was changed.', 'cancelled');

            return self::publicCard(AssistantStore::proposal($proposalId) ?? $proposal);
        }
        if ($decision !== 'approve') {
            throw new InvalidArgumentException('invalid');
        }
        $expected = $proposal['card']['confirm_text'] ?? null;
        if (is_string($expected) && $expected !== '' && $confirmText !== $expected) {
            throw new InvalidArgumentException('confirmation_mismatch');
        }
        if (!AssistantStore::moveProposal($proposalId, 'pending', 'running')) {
            throw new InvalidArgumentException('already_decided');
        }
        AssistantStore::audit('web', $actor, 'approved', self::auditRow($proposal, 'running'));
        try {
            [$state, $result, $undo] = match ($proposal['kind']) {
                'distro_operation' => self::runOperation($proposal['plan']),
                'chevo_setting' => self::runSetting($proposal['plan']),
                default => ['not_executed', ['message' => 'Unknown kind.'], null],
            };
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'AssistantProposals', 'run_failed (' . $proposal['kind'] . ', ' . $exception::class . ')');
            [$state, $result, $undo] = ['failed', ['message' => 'The change could not be completed.'], null];
        }
        AssistantStore::moveProposal($proposalId, 'running', $state, $result, $undo);
        AssistantStore::audit('web', $actor, 'executed', self::auditRow($proposal, $state) + ['receipt' => $proposal['plan']['receipt'] ?? null]);
        self::note($proposal, self::resultText($state, $result), $state);

        return self::publicCard(AssistantStore::proposal($proposalId) ?? $proposal);
    }

    /**
     * Prepares the undo of a finished proposal as a new pending proposal (it needs its own approval).
     *
     * @return array<string, mixed>
     */
    public static function prepareUndo(string $proposalId): array
    {
        $proposal = AssistantStore::proposal($proposalId);
        $undo = is_array($proposal['undo'] ?? null) ? $proposal['undo'] : null;
        if ($proposal === null || $undo === null || !in_array($proposal['state'], ['verified', 'unverified'], true)) {
            throw new InvalidArgumentException('no_undo');
        }

        $card = self::propose((string) $proposal['conversation_id'], null, 'web', (string) $undo['kind'], (array) $undo['args']);
        // The card is drawn where its line sits in the conversation.
        AssistantStore::addMessage((string) $proposal['conversation_id'], null, 'proposal', 'Undo: ' . (string) ($card['card']['title'] ?? 'change'), ['proposal_id' => $card['id']]);
        AssistantStore::touch((string) $proposal['conversation_id']);

        return $card;
    }

    /**
     * Returns the public form of a stored proposal for the widget and the plugin.
     *
     * @param array<string, mixed> $proposal
     * @return array<string, mixed>
     */
    public static function publicCard(array $proposal): array
    {
        $state = (string) $proposal['state'];
        if ($state === 'pending' && ($proposal['expired'] ?? false) === true) {
            $state = 'expired';
        }

        return [
            'id' => $proposal['id'],
            'kind' => $proposal['kind'],
            'state' => $state,
            'plan_hash' => $proposal['plan_hash'],
            'card' => $proposal['card'],
            'result' => $proposal['result'] ?? null,
            'can_undo' => is_array($proposal['undo'] ?? null) && in_array($state, ['verified', 'unverified'], true),
            'expires_at' => (string) $proposal['expires_at'],
        ];
    }

    /**
     * Validates a distro operation and asks Core for its preview.
     *
     * @param array<mixed> $args
     * @return array{0: array<string, mixed>, 1: array<string, mixed>}
     */
    private static function previewOperation(array $args): array
    {
        $target = $args['target'] ?? null;
        $verb = $args['verb'] ?? null;
        $branch = $args['branch'] ?? null;
        if (!is_string($target) || preg_match('/^[a-z][a-z0-9-]{1,31}$/', $target) !== 1 || !is_string($verb) || !in_array($verb, self::VERBS, true)) {
            throw new InvalidArgumentException('distro_operation needs a target id and a verb (restart, start, stop or update).');
        }
        if ($verb !== 'start' && in_array($target, self::OWN_STACK, true)) {
            throw new InvalidArgumentException('That would stop the CHIM server itself while it runs the change, so it cannot be done from here. '
                . 'Tell the user to use the DwemerDistro launcher for it.');
        }
        if ($branch !== null && ($verb !== 'update' || !is_string($branch) || preg_match('/^[A-Za-z0-9._\/-]{1,64}$/', $branch) !== 1)) {
            throw new InvalidArgumentException('branch is only for update and must be a branch name.');
        }
        if (!CoreOperations::available()) {
            throw new InvalidArgumentException('This DwemerDistro cannot take service changes from CHIM 4 yet (it needs the DwemerDistro update that adds '
                . 'CHIM 4 operations; reason ' . (CoreOperations::unavailableReason() ?? 'unavailable') . '). Tell the user to update DwemerDistro, '
                . 'or to do it in the DwemerDistro launcher for now. Do not mention tokens.');
        }
        $preview = CoreOperations::preview($target, $verb, is_string($branch) ? $branch : null);
        $labels = ['restart' => 'Restart', 'start' => 'Start', 'stop' => 'Stop', 'update' => 'Update'];
        $undo = match ($verb) {
            'stop' => 'Start it again from here or the launcher.',
            'start' => 'Stop it again from here or the launcher.',
            'update' => 'DwemerDistro keeps a snapshot before updating; restore it from Control Panel > Database if needed.',
            default => 'Not needed (restart only).',
        };
        $card = [
            'title' => $labels[$verb] . ' ' . $target,
            'action' => $labels[$verb] . ($verb === 'update' && is_string($branch) ? ' to ' . $branch : ''),
            'target' => $target,
            'impact' => $preview['impact'] !== '' ? $preview['impact'] : 'The service is briefly unavailable.',
            'undo' => $undo,
            'summary' => array_slice($preview['summary'], 0, 8),
            // An update names its branch in the confirmation, so the user types exactly what will be installed.
            'confirm_text' => match (true) {
                $verb === 'update' && is_string($branch) => $target . '@' . $branch,
                in_array($verb, ['stop', 'update'], true) => $target,
                default => null,
            },
        ];
        $plan = ['target' => $target, 'verb' => $verb, 'branch' => $branch, 'receipt' => $preview['receipt'], 'plan_sha256' => $preview['plan_sha256']];

        return [$card, $plan];
    }

    /**
     * Validates a CHIM 4 setting change against the allowlist and records the current value.
     *
     * @param array<mixed> $args
     * @return array{0: array<string, mixed>, 1: array<string, mixed>}
     */
    private static function previewSetting(array $args): array
    {
        $alias = $args['setting'] ?? null;
        if (!is_string($alias) || !isset(self::SETTINGS[$alias])) {
            throw new InvalidArgumentException('That setting cannot be changed by the assistant. Allowed: ' . implode(', ', array_keys(self::SETTINGS)) . '.');
        }
        [$key, $kind, $label] = self::SETTINGS[$alias];
        $value = self::normalizeValue($kind, $args['value'] ?? null);
        $current = (new ConfigManager())->get($key);
        if ($current === $value) {
            throw new InvalidArgumentException('That setting already has this value.');
        }
        $card = [
            'title' => 'Change ' . $label,
            'action' => 'Change setting',
            'target' => $label,
            'from' => self::describeValue($kind, $current),
            'to' => self::describeValue($kind, $value),
            'impact' => 'Applies to new requests at once.',
            'undo' => 'One click restores the previous value.',
            'summary' => [],
            'confirm_text' => null,
        ];

        return [$card, ['alias' => $alias, 'key' => $key, 'value' => $value, 'previous' => $current]];
    }

    /**
     * Runs an approved distro operation through Core.
     *
     * @param array<string, mixed> $plan
     * @return array{0: string, 1: array<string, mixed>, 2: ?array<string, mixed>}
     */
    private static function runOperation(array $plan): array
    {
        try {
            $outcome = CoreOperations::apply((string) $plan['receipt'], (string) $plan['plan_sha256']);
            // Core answers "executing" for a long run; asking again with the same receipt returns its outcome, never a second run.
            $deadline = time() + 600;
            while ($outcome['state'] === 'executing' && time() < $deadline) {
                sleep(5);
                $outcome = CoreOperations::apply((string) $plan['receipt'], (string) $plan['plan_sha256']);
            }
            if ($outcome['state'] === 'executing') {
                return ['failed', ['message' => 'DwemerDistro is still working on it; the outcome is unknown. Check the service state.'], null];
            }
        } catch (RuntimeException $exception) {
            $code = $exception->getMessage();

            return [match ($code) { 'core_busy' => 'busy', 'core_stale' => 'stale', 'core_expired' => 'expired', default => 'failed' }, ['message' => $code], null];
        }
        $state = in_array($outcome['state'], ['verified', 'unverified', 'failed', 'busy', 'stale', 'expired', 'not_executed'], true) ? $outcome['state'] : 'unverified';
        $undo = match ($plan['verb']) {
            'stop' => ['kind' => 'distro_operation', 'args' => ['target' => $plan['target'], 'verb' => 'start']],
            'start' => ['kind' => 'distro_operation', 'args' => ['target' => $plan['target'], 'verb' => 'stop']],
            default => null,
        };

        return [$state, ['summary' => array_slice($outcome['summary'], 0, 8), 'verified' => $outcome['verified']], in_array($state, ['verified', 'unverified'], true) ? $undo : null];
    }

    /**
     * Writes an approved setting when it still holds the previewed value.
     *
     * @param array<string, mixed> $plan
     * @return array{0: string, 1: array<string, mixed>, 2: ?array<string, mixed>}
     */
    private static function runSetting(array $plan): array
    {
        $config = new ConfigManager();
        $key = (string) $plan['key'];
        if ($config->get($key) !== $plan['previous']) {
            return ['conflict', ['message' => 'The setting changed since this was proposed. Nothing was written.'], null];
        }
        // The stored row is guarded too, so a save between the check and the write is refused, not overwritten.
        $stored = ConfigSetting::readValues([$key]);
        $expected = array_key_exists($key, $stored) ? ['present' => true, 'value' => $stored[$key]] : ['present' => false];
        try {
            $config->set($key, $plan['value'], $expected);
        } catch (\DomainException) {
            return ['conflict', ['message' => 'The setting changed since this was proposed. Nothing was written.'], null];
        }
        if (str_starts_with($key, 'assistant.')) {
            AssistantSettings::publish(AssistantSettings::all());
        }
        $verified = $config->get($key) === $plan['value'];
        $undo = ['kind' => 'chevo_setting', 'args' => ['setting' => $plan['alias'], 'value' => $plan['previous']]];

        return [$verified ? 'verified' : 'unverified', ['message' => $verified ? 'Saved and read back.' : 'Saved, but the read-back differs.'], $plan['previous'] === null ? null : $undo];
    }

    /**
     * Converts a proposed value to the stored type for its kind, or refuses it.
     */
    private static function normalizeValue(string $kind, mixed $value): mixed
    {
        if (in_array($kind, ['llm', 'tts', 'stt'], true)) {
            $id = is_string($value) && ctype_digit($value) ? (int) $value : $value;
            $exists = is_int($id) && $id > 0 && match ($kind) {
                'llm' => LlmConnector::findById($id) !== null,
                'tts' => TtsConnector::findById($id) !== null,
                default => SttConnector::findById($id) !== null,
            };
            if (!$exists) {
                throw new InvalidArgumentException('Use the id of an existing ' . strtoupper($kind) . ' connector (see chevo_connectors).');
            }

            return $id;
        }
        if ($kind === 'bool') {
            if (is_bool($value)) {
                return $value;
            }
            if (in_array($value, ['true', 'false', 'on', 'off'], true)) {
                return in_array($value, ['true', 'on'], true);
            }
            throw new InvalidArgumentException('Use true or false.');
        }
        if ($kind === 'choice') {
            if (!is_string($value) || !in_array($value, ConfigManager::CONVERSATION_MODES, true)) {
                throw new InvalidArgumentException('Use one of: ' . implode(', ', ConfigManager::CONVERSATION_MODES) . '.');
            }

            return $value;
        }
        if (!is_string($value) || preg_match('/[\x00-\x1F\x7F]/', $value) === 1) {
            throw new InvalidArgumentException('Use one line of text.');
        }
        $value = trim($value);
        if ($kind === 'name' && ($value === '' || mb_strlen($value, 'UTF-8') > ConfigManager::ASSISTANT_NAME_MAX)) {
            throw new InvalidArgumentException('A name has 1 to ' . ConfigManager::ASSISTANT_NAME_MAX . ' characters.');
        }

        return mb_substr($value, 0, 128, 'UTF-8');
    }

    /**
     * Describes a value for the card, with connector labels.
     */
    private static function describeValue(string $kind, mixed $value): string
    {
        if ($value === null || $value === '') {
            return 'not set';
        }
        if (is_bool($value)) {
            return $value ? 'on' : 'off';
        }
        if (is_int($value) && in_array($kind, ['llm', 'tts', 'stt'], true)) {
            $label = match ($kind) {
                'llm' => LlmConnector::findById($value)?->getLabel(),
                'tts' => TtsConnector::findById($value)?->getLabel(),
                default => SttConnector::findById($value)?->getDriver(),
            };

            return ($label ?? 'connector') . ' (#' . $value . ')';
        }

        return mb_substr((string) $value, 0, 80, 'UTF-8');
    }

    /**
     * Adds the outcome to the conversation so the user and the model see it.
     *
     * @param array<string, mixed> $proposal
     */
    private static function note(array $proposal, string $text, string $state): void
    {
        AssistantStore::addMessage((string) $proposal['conversation_id'], null, 'result', $text, ['proposal_id' => $proposal['id'], 'state' => $state]);
        AssistantStore::touch((string) $proposal['conversation_id']);
    }

    /**
     * Words the outcome of a run for the transcript.
     *
     * @param array<string, mixed> $result
     */
    private static function resultText(string $state, array $result): string
    {
        $detail = is_string($result['message'] ?? null) ? ' ' . $result['message'] : '';

        return match ($state) {
            'verified' => 'Done and verified.' . $detail,
            'unverified' => 'Done, but it could not be verified.' . $detail,
            'conflict', 'stale' => 'Not applied: something changed since the preview. Nothing was overwritten.' . $detail,
            'busy' => 'Not applied: DwemerDistro is busy with another operation. Try again shortly.',
            'expired' => 'Not applied: the approval came too late.',
            'not_executed' => 'Not applied.' . $detail,
            default => 'The change failed or may have partly run; check the service state.' . $detail,
        };
    }

    /**
     * Builds the audit fields of a proposal.
     *
     * @param array<string, mixed> $proposal
     * @return array<string, string|null>
     */
    private static function auditRow(array $proposal, string $outcome): array
    {
        return [
            'proposal_id' => (string) $proposal['id'], 'kind' => (string) $proposal['kind'],
            'target' => is_string($proposal['card']['target'] ?? null) ? $proposal['card']['target'] : null,
            'plan_hash' => (string) $proposal['plan_hash'], 'outcome' => $outcome,
        ];
    }
}
