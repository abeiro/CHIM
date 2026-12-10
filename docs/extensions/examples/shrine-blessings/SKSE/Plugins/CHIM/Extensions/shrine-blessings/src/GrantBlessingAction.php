<?php

/**
 * The GrantBlessing action: a priest or follower blesses the player. The game half casts the spell.
 *
 * Docs only: the game part (manifest "actions.GrantBlessing.game") is planned for chevo extension API 1.6.
 */
declare(strict_types=1);

namespace ShrineBlessings;

use Chevo\Managers\ExtensionManager\Api\ActionCall;
use Chevo\Managers\ExtensionManager\Api\ActionContract;
use Chevo\Managers\ExtensionManager\Api\ActionOutcome;
use Chevo\Managers\ExtensionManager\Api\ExtensionContext;
use Chevo\Managers\ExtensionManager\Api\Payload\ContextSectionsPayload;
use Chevo\Managers\ExtensionManager\Api\Payload\DialogueReplyPayload;
use Chevo\Managers\ExtensionManager\Api\VersionedActionProvider;

final class GrantBlessingAction implements VersionedActionProvider {
    // Keeps the extension's services, to read the last prayer when the action runs.
    public function __construct(private readonly ExtensionContext $context) {
    }

    // The wire name the model writes; it must match provides.actions and the manifest actions key.
    public function name(): string {
        return 'GrantBlessing';
    }

    // A server action with no arguments: the server picks the god, the game casts the spell.
    public function declaration(): ActionContract {
        return ActionContract::server('GrantBlessing');
    }

    // Offered every turn; core applies the manifest's cooldown and available_to before this text is shown.
    public function description(ContextSectionsPayload $context): ?string {
        return 'Bless the player in the name of the Divines, when they ask for it or clearly need it.';
    }

    // Chooses the god for the blessing and hands it to the game half.
    public function execute(ActionCall $call): ActionOutcome {
        // The data reaches OnChimAction as argsJson. The game casts the blessing of the last shrine
        // the player prayed at, or of Arkay.
        $database = $this->context->database();
        $playthroughId = $this->context->core()->playthrough()['id'] ?? '';
        $last = $database->fetchOne(
            'SELECT deity FROM ' . $database->table('log') . ' WHERE playthrough_id = ? ORDER BY gamets DESC LIMIT 1',
            [$playthroughId],
        );

        return ActionOutcome::accepted(null, ['deity' => (string) ($last['deity'] ?? 'Arkay')]);
    }

    // Not called for a versioned action; returns the reply unchanged.
    public function chosen(DialogueReplyPayload $reply): DialogueReplyPayload {
        return $reply;
    }
}
