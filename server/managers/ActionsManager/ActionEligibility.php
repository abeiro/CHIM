<?php

/**
 * Who may be offered a built-in action, and how long its in-game hold lasts.
 *
 * The policy is a sparse object stored beside the action's metadata overrides, in
 * core_action_metadata.policy, under owner core and the action's protocol ID. A missing row or an
 * empty object keeps every default: any NPC the game offers it for, and the hard-coded hold.
 *
 * Fields, each optional:
 * - allow_npcs, deny_npcs: NPC names, matched whole and without case. A non-empty allow list
 *   offers the action to those NPCs only. A deny entry always wins.
 * - allow_factions, deny_factions: faction tags matched against the NPC's stored knowledge tags
 *   (the NPC page's Oghma knowledge tags). A non-empty allow list needs at least one shared tag.
 * - role_check: for guard, innkeeper and trainer actions only. When true, the server also checks
 *   the role from the stored NPC name and actor class, or role_names. The game's own flag still
 *   has to arrive: this is a second gate, never a replacement for it. Carriage and ferry rides
 *   already check their driver roster on the server, so they have no role_check field.
 * - role_names: extra names that pass the role check, such as modded guards.
 * - cooldown_seconds: for actions with an in-game hold only. In-game seconds from 0 (no hold)
 *   to MAX_COOLDOWN. The hold ledgers stay as they are; only the window changes.
 *
 * These are restrictions on top of the game's offer. A policy read that fails is logged and the
 * defaults apply, as they do before the database is booted. The metadata gates of the declared
 * actions already fail closed on the same table.
 */
declare(strict_types=1);

namespace Chevo\Managers\ActionsManager;

use Chevo\Core\DbManager\Dao\ActionMetadataDAO;
use Chevo\Core\Entities\System\Npc;
use Chevo\Core\Entities\System\NpcActor;
use Chevo\Lib\Logger;
use Chevo\Lib\PronunciationDictionary;
use InvalidArgumentException;
use LogicException;
use Throwable;

final class ActionEligibility
{
    public const ROLE_GUARD = 'guard';
    public const ROLE_INNKEEPER = 'innkeeper';
    public const ROLE_TRAINER = 'trainer';
    public const ROLE_CARRIAGE_DRIVER = 'carriage_driver';
    public const ROLE_FERRYMAN = 'ferryman';

    public const MAX_COOLDOWN = 86400;
    public const MAX_NAMES = 32;
    public const MAX_NAME_CHARS = 64;

    public const ELIGIBLE = 'eligible';
    public const DENIED_NPC = 'denied_npc';
    public const NOT_ALLOWED_NPC = 'not_allowed_npc';
    public const DENIED_FACTION = 'denied_faction';
    public const NOT_ALLOWED_FACTION = 'not_allowed_faction';
    public const ROLE_MISSING = 'role_missing';
    public const NPC_UNKNOWN = 'npc_unknown';

    private const LIST_FIELDS = ['allow_npcs', 'deny_npcs', 'allow_factions', 'deny_factions'];

    /** The role each role-bound action needs. Rides check their driver roster in their own class. */
    private const ROLES = [
        AddBountyAction::ACTION => self::ROLE_GUARD,
        PayBountyAction::ACTION => self::ROLE_GUARD,
        ArrestPlayerAction::ACTION => self::ROLE_GUARD,
        ForgiveCrimeAction::ACTION => self::ROLE_GUARD,
        RentRoomAction::ACTION => self::ROLE_INNKEEPER,
        TrainingAction::ACTION => self::ROLE_TRAINER,
        HireCarriageAction::ACTION => self::ROLE_CARRIAGE_DRIVER,
        HireFerryAction::ACTION => self::ROLE_FERRYMAN,
    ];

    /** Vanilla innkeepers who rent rooms. role_names adds any other. */
    private const DEFAULT_INNKEEPERS = [
        'Hulda', 'Orgnar', 'Elda Early-Dawn', 'Keerava', 'Corpulus Vinius', 'Kleppr', 'Mralki',
        'Iddra', 'Faida', 'Haran', 'Dagur', 'Wilhelm', 'Hadring', 'Eydis', 'Jonna',
    ];

    /** @var array<int, array{name: string, actor_class: ?string, tags: list<string>}|null> */
    private static array $subjects = [];

    /**
     * Returns the built-in actions a policy can be saved for, in catalog order.
     *
     * @return list<string>
     */
    public static function actionIds(): array
    {
        $ids = [];
        foreach (ActionRegistry::declarations() as $declaration) {
            $ids[$declaration->name] = true;
        }
        // Opt-in families (rides, party join, return home, travel, move, pace) are offered by their own gate
        // and still pass through the same row filter.
        foreach (ActionDefinitions::all() as $definition) {
            if (!$definition->optIn || !$definition->registered) {
                continue;
            }
            foreach ($definition->names() as $name) {
                $ids[$name] = true;
            }
        }

        return array_keys($ids);
    }

    /** The holds whose window a saved cooldown_seconds changes: the owner class reads it on every check and claim. */
    private const EDITABLE_COOLDOWNS = [
        ComeCloserAction::ACTION, ToastAction::ACTION, CompanionOrders::FOLLOW_ACTION, CompanionOrders::WAIT_ACTION,
        FollowActorAction::ACTION, UseSoulGazeAction::ACTION, ReturnBackHomeAction::ACTION,
        OpenInventoryAction::ACTION,
    ];

    /**
     * Actions whose hold is another action's: travel_to waits on the same Background Life drive history as
     * return home, and the gift menu shares the inventory menu's hold.
     */
    private const SHARED_COOLDOWNS = [
        TravelToAction::ACTION => ReturnBackHomeAction::ACTION,
        AcceptGiftAction::ACTION => OpenInventoryAction::ACTION,
    ];

    /**
     * Returns the action whose saved cooldown governs this action's hold, or null when it has none.
     */
    public static function cooldownOwner(string $id): ?string
    {
        if (in_array($id, self::EDITABLE_COOLDOWNS, true)) {
            return $id;
        }

        return self::SHARED_COOLDOWNS[$id] ?? null;
    }

    /**
     * Returns the default hold of an action in in-game seconds, or null when it has none.
     */
    public static function defaultCooldown(string $id): ?int
    {
        // The F39 definition is the shared catalog value; the constants below are the owners' enforced defaults.
        $declared = ActionDefinitions::forAction($id)?->cooldownFor($id)['seconds'] ?? null;
        if (is_int($declared) && self::cooldownOwner($id) !== null) {
            return $declared;
        }

        return match ($id) {
            ComeCloserAction::ACTION => ComeCloserAction::DONOR_COOLDOWN_SECONDS,
            ToastAction::ACTION => ToastAction::DONOR_COOLDOWN_SECONDS,
            CompanionOrders::FOLLOW_ACTION => CompanionOrders::FOLLOW_COOLDOWN_SECONDS,
            CompanionOrders::WAIT_ACTION => CompanionOrders::WAIT_COOLDOWN_SECONDS,
            FollowActorAction::ACTION => FollowActorAction::COOLDOWN_SECONDS,
            UseSoulGazeAction::ACTION => UseSoulGazeAction::COOLDOWN_SECONDS,
            ReturnBackHomeAction::ACTION, TravelToAction::ACTION => ReturnBackHomeAction::DONOR_COOLDOWN_SECONDS,
            OpenInventoryAction::ACTION, AcceptGiftAction::ACTION => OpenInventoryAction::COOLDOWN_SECONDS,
            default => null,
        };
    }

    /**
     * Returns the role an action is bound to, or null.
     */
    public static function role(string $id): ?string
    {
        return self::ROLES[$id] ?? null;
    }

    /**
     * Returns the fields this action's policy accepts.
     *
     * @return list<string>|null Null when the action is not an editable built-in.
     */
    public static function fields(string $id): ?array
    {
        if (!in_array($id, self::actionIds(), true)) {
            return null;
        }
        $fields = self::LIST_FIELDS;
        $role = self::role($id);
        if ($role !== null && $role !== self::ROLE_CARRIAGE_DRIVER && $role !== self::ROLE_FERRYMAN) {
            $fields[] = 'role_check';
            $fields[] = 'role_names';
        }
        if (in_array($id, self::EDITABLE_COOLDOWNS, true)) {
            $fields[] = 'cooldown_seconds';
        }

        return $fields;
    }

    /**
     * Checks a submitted policy and returns it in its stored form: empty lists, a false role check
     * and a cooldown equal to the default are left out.
     *
     * @return array<string, mixed>
     * @throws InvalidArgumentException When a field, a type or a bound is not one this action allows.
     */
    public static function normalize(string $id, mixed $policy): array
    {
        $fields = self::fields($id) ?? throw new InvalidArgumentException('The action has no editable policy.');
        if (!is_array($policy) || ($policy !== [] && array_is_list($policy))) {
            throw new InvalidArgumentException('policy must be an object.');
        }
        $stored = [];
        foreach ($policy as $name => $value) {
            if (!is_string($name) || !in_array($name, $fields, true)) {
                throw new InvalidArgumentException('policy field ' . (is_string($name) ? $name : '?') . ' is not editable on this action.');
            }
            if (in_array($name, self::LIST_FIELDS, true) || $name === 'role_names') {
                $list = self::nameList($value);
                if ($list === null) {
                    throw new InvalidArgumentException($name . ' must be a list of up to ' . self::MAX_NAMES
                        . ' different names of 1 to ' . self::MAX_NAME_CHARS . ' characters.');
                }
                if ($list !== []) {
                    $stored[$name] = $list;
                }
                continue;
            }
            if ($name === 'role_check') {
                if (!is_bool($value)) {
                    throw new InvalidArgumentException('role_check must be a boolean.');
                }
                if ($value) {
                    $stored[$name] = true;
                }
                continue;
            }
            if (!is_int($value) || $value < 0 || $value > self::MAX_COOLDOWN) {
                throw new InvalidArgumentException('cooldown_seconds must be a whole number from 0 to ' . self::MAX_COOLDOWN . '.');
            }
            if ($value !== self::defaultCooldown($id)) {
                $stored[$name] = $value;
            }
        }
        ksort($stored);

        return $stored;
    }

    /**
     * Returns the stored values the action still accepts, and the names of those it does not.
     *
     * @return array{valid: array<string, mixed>, problems: list<string>}
     */
    public static function validate(string $id, mixed $stored): array
    {
        $fields = self::fields($id) ?? [];
        if (!is_array($stored) || ($stored !== [] && array_is_list($stored))) {
            return ['valid' => [], 'problems' => ['The stored policy is not an object.']];
        }
        $valid = [];
        $problems = [];
        foreach ($stored as $name => $value) {
            if (!is_string($name) || !in_array($name, $fields, true)) {
                $problems[] = 'Stored field ' . (is_string($name) ? $name : '?') . ' is not a policy field of this action.';
                continue;
            }
            try {
                $one = self::normalize($id, [$name => $value]);
            } catch (InvalidArgumentException $exception) {
                $problems[] = $exception->getMessage();
                continue;
            }
            $valid += $one;
        }

        return ['valid' => $valid, 'problems' => $problems];
    }

    /**
     * Builds the read model the catalog page edits.
     *
     * @return array<string, mixed>
     */
    public static function project(string $id, int $revision, mixed $stored): array
    {
        $checked = self::validate($id, $stored);
        $role = self::role($id);
        $default = self::defaultCooldown($id);
        $owner = self::cooldownOwner($id);
        $effective = $checked['valid']['cooldown_seconds'] ?? $default;
        if ($default !== null && $owner !== null && $owner !== $id) {
            $effective = self::cooldownSeconds($owner, $default);
        }

        return [
            'owner' => ActionMetadata::OWNER,
            'id' => $id,
            'revision' => $revision,
            'fields' => self::fields($id) ?? [],
            'policy' => (object) $checked['valid'],
            'restricted' => self::restricts($checked['valid']),
            'custom_cooldown' => array_key_exists('cooldown_seconds', $checked['valid']),
            'problems' => $checked['problems'],
            'role' => $role,
            'role_source' => self::roleSource($role),
            'cooldown' => $default === null ? null : [
                'default' => $default,
                'effective' => $effective,
                'maximum' => self::MAX_COOLDOWN,
                'shared_with' => $owner !== null && $owner !== $id ? $owner : null,
            ],
        ];
    }

    /**
     * Reads every stored policy, keyed by core action ID, keeping only the values still accepted.
     *
     * @return array{policies: array<string, array<string, mixed>>, revisions: array<string, int>, readable: bool}
     */
    public static function stored(): array
    {
        try {
            $rows = ActionMetadataDAO::readPolicies();
        } catch (LogicException) {
            return ['policies' => [], 'revisions' => [], 'readable' => true];
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'ActionEligibility', 'Action policies could not be read (' . $exception::class . ').');

            return ['policies' => [], 'revisions' => [], 'readable' => false];
        }
        $policies = [];
        $revisions = [];
        foreach ($rows as $row) {
            if ($row['owner'] !== ActionMetadata::OWNER || self::fields($row['id']) === null) {
                continue;
            }
            $revisions[$row['id']] = $row['revision'];
            $valid = self::validate($row['id'], $row['policy'])['valid'];
            if ($valid !== []) {
                $policies[$row['id']] = $valid;
            }
        }

        return ['policies' => $policies, 'revisions' => $revisions, 'readable' => true];
    }

    /**
     * Adds each editable built-in's policy projection to the catalog entries, as `policy`.
     *
     * A read that fails leaves `policy_unreadable` true on those entries, so the page shows the
     * editor read-only rather than defaults that may not be the saved values.
     *
     * @param list<array<string, mixed>> $builtins
     * @return list<array<string, mixed>>
     */
    public static function annotateBuiltins(array $builtins): array
    {
        $rows = [];
        $readable = true;
        try {
            foreach (ActionMetadataDAO::readPolicies() as $row) {
                if ($row['owner'] === ActionMetadata::OWNER) {
                    $rows[$row['id']] = $row;
                }
            }
        } catch (LogicException) {
            $rows = [];
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'ActionCatalog', 'Action policies could not be read (' . $exception::class . ').');
            $readable = false;
        }
        foreach ($builtins as $index => $action) {
            $id = $action['id'] ?? null;
            if (($action['source'] ?? null) !== 'builtin' || !is_string($id) || self::fields($id) === null) {
                continue;
            }
            $row = $rows[$id] ?? null;
            $builtins[$index]['policy'] = self::project($id, $row['revision'] ?? 0, $row === null ? [] : $row['policy']);
            if (!$readable) {
                $builtins[$index]['policy_unreadable'] = true;
            }
        }

        return $builtins;
    }

    /**
     * Returns the hold of one action in in-game seconds: the saved value, else $default.
     *
     * Each hold check and each claim reads it, so the offer and the publication use the same window.
     */
    public static function cooldownSeconds(string $id, int $default): int
    {
        try {
            $row = ActionMetadataDAO::readPolicy(ActionMetadata::OWNER, $id);
        } catch (LogicException) {
            return $default;
        } catch (Throwable $exception) {
            Logger::log(Logger::ERROR, 'ActionEligibility', 'Action cooldown could not be read (' . $exception::class . ').');

            return $default;
        }
        $value = is_array($row) ? ($row['cooldown_seconds'] ?? null) : null;

        return is_int($value) && $value >= 0 && $value <= self::MAX_COOLDOWN ? $value : $default;
    }

    /**
     * Returns the stored name, actor class and knowledge tags of an NPC, or null when it is not stored.
     *
     * @return array{name: string, actor_class: ?string, tags: list<string>}|null
     */
    public static function subject(int $characterId): ?array
    {
        if (array_key_exists($characterId, self::$subjects)) {
            return self::$subjects[$characterId];
        }
        $subject = null;
        try {
            $npc = Npc::findByCharacterId($characterId);
            if ($npc !== null) {
                $class = null;
                foreach (NpcActor::findByCharacterId($characterId) as $actor) {
                    $class = $actor->getActorClass();
                    if (is_string($class) && $class !== '') {
                        break;
                    }
                }
                $subject = [
                    'name' => $npc->getCanonicalName(),
                    'actor_class' => is_string($class) && $class !== '' ? $class : null,
                    'tags' => PronunciationDictionary::knowledgeTagsFromStored($npc->getOghmaKnowledgeTags()),
                ];
            }
        } catch (LogicException) {
            $subject = null;
        }
        if (count(self::$subjects) > 256) {
            self::$subjects = [];
        }
        self::$subjects[$characterId] = $subject;

        return $subject;
    }

    /**
     * Forgets the NPC reads. Tests call this; a long-running worker calls it before each offer.
     */
    public static function forget(): void
    {
        self::$subjects = [];
    }

    /**
     * Decides whether a policy lets this NPC be offered the action.
     *
     * @param array<string, mixed> $policy A validated policy.
     * @param array{name: string, actor_class: ?string, tags: list<string>}|null $subject
     * @return array{eligible: bool, reason: string, detail: string}
     */
    public static function evaluate(string $id, array $policy, ?array $subject): array
    {
        if (!self::restricts($policy)) {
            return self::verdict(true, self::ELIGIBLE, 'No NPC, faction or role restriction is saved.');
        }
        if ($subject === null) {
            // Deny lists name NPCs and tags it cannot have; an allow list or the role check needs a stored NPC.
            $needsSubject = ($policy['allow_npcs'] ?? []) !== [] || ($policy['allow_factions'] ?? []) !== []
                || ($policy['role_check'] ?? false) === true;

            return $needsSubject
                ? self::verdict(false, self::NPC_UNKNOWN, 'The NPC is not stored, so its saved allow list or role check cannot pass.')
                : self::verdict(true, self::ELIGIBLE, 'The NPC is not stored, so no saved deny entry matches it.');
        }
        $name = self::fold($subject['name']);
        if (in_array($name, array_map(self::fold(...), $policy['deny_npcs'] ?? []), true)) {
            return self::verdict(false, self::DENIED_NPC, $subject['name'] . ' is on the deny list.');
        }
        $allowNpcs = array_map(self::fold(...), $policy['allow_npcs'] ?? []);
        if ($allowNpcs !== [] && !in_array($name, $allowNpcs, true)) {
            return self::verdict(false, self::NOT_ALLOWED_NPC, $subject['name'] . ' is not on the allow list.');
        }
        $tags = array_map(self::fold(...), $subject['tags']);
        $denied = array_values(array_intersect($tags, array_map(self::fold(...), $policy['deny_factions'] ?? [])));
        if ($denied !== []) {
            return self::verdict(false, self::DENIED_FACTION, 'Tag ' . $denied[0] . ' is a denied faction.');
        }
        $allowFactions = array_map(self::fold(...), $policy['allow_factions'] ?? []);
        if ($allowFactions !== [] && array_intersect($tags, $allowFactions) === []) {
            return self::verdict(false, self::NOT_ALLOWED_FACTION, 'The NPC has none of the allowed faction tags.');
        }
        if (($policy['role_check'] ?? false) === true) {
            $role = self::role($id);
            if ($role !== null && !self::hasRole($role, $subject, $policy['role_names'] ?? [])) {
                return self::verdict(false, self::ROLE_MISSING, 'The server does not recognise ' . $subject['name'] . ' as ' . (in_array($role[0], ['a', 'e', 'i', 'o', 'u'], true) ? 'an ' : 'a ') . str_replace('_', ' ', $role) . '.');
            }
        }

        return self::verdict(true, self::ELIGIBLE, 'The saved restrictions allow this NPC.');
    }

    /**
     * True when a validated policy limits who is offered the action. A cooldown alone does not.
     *
     * @param array<string, mixed> $policy
     */
    public static function restricts(array $policy): bool
    {
        return array_intersect(array_keys($policy), [...self::LIST_FIELDS, 'role_check']) !== [];
    }

    /**
     * True when the stored NPC holds this role by its name, actor class or the extra names.
     *
     * @param array{name: string, actor_class: ?string, tags: list<string>} $subject
     * @param list<string> $extraNames
     */
    public static function hasRole(string $role, array $subject, array $extraNames): bool
    {
        $name = self::fold($subject['name']);
        if (in_array($name, array_map(self::fold(...), $extraNames), true)) {
            return true;
        }
        $class = self::fold($subject['actor_class'] ?? '');

        return match ($role) {
            self::ROLE_GUARD => preg_match('/\bguard\b/u', $name) === 1 || preg_match('/\bguard\b/u', $class) === 1,
            self::ROLE_INNKEEPER => str_contains($class, 'innkeeper')
                || in_array($name, array_map(self::fold(...), self::DEFAULT_INNKEEPERS), true),
            self::ROLE_TRAINER => str_contains($class, 'trainer'),
            default => false,
        };
    }

    /**
     * Drops the offered rows this NPC's saved policies do not allow.
     *
     * Rows that are not editable built-ins, such as plugin and plugin rows, are kept. The
     * withheld list names each dropped row and why, for the offer capture.
     *
     * @param list<array<string, mixed>> $rows
     * @return array{rows: list<array<string, mixed>>, withheld: list<array{id: string, reason: string}>}
     */
    public static function filterRows(array $rows, ?int $characterId): array
    {
        $policies = self::stored()['policies'];
        if ($policies === []) {
            return ['rows' => $rows, 'withheld' => []];
        }
        $subject = $characterId === null || $characterId < 1 ? null : self::subject($characterId);
        $kept = [];
        $withheld = [];
        foreach ($rows as $row) {
            $name = is_array($row) ? ($row['name'] ?? null) : null;
            if (!is_string($name) || !isset($policies[$name]) || !self::restricts($policies[$name])) {
                $kept[] = $row;
                continue;
            }
            $verdict = self::evaluate($name, $policies[$name], $subject);
            if ($verdict['eligible']) {
                $kept[] = $row;
                continue;
            }
            $withheld[] = ['id' => $name, 'reason' => $verdict['reason']];
        }

        return ['rows' => $kept, 'withheld' => $withheld];
    }

    /**
     * Describes how the role is recognised, for the catalog page.
     */
    private static function roleSource(?string $role): ?string
    {
        return match ($role) {
            self::ROLE_GUARD => 'The stored NPC name or actor class contains the word "guard", or the name is listed below.',
            self::ROLE_INNKEEPER => 'The actor class contains "innkeeper", the NPC is a vanilla innkeeper (' . implode(', ', self::DEFAULT_INNKEEPERS) . '), or the name is listed below.',
            self::ROLE_TRAINER => 'The actor class contains "trainer", or the name is listed below.',
            self::ROLE_CARRIAGE_DRIVER, self::ROLE_FERRYMAN => 'Always checked by the server: the NPC must be on the driver roster in Edit metadata.',
            default => null,
        };
    }

    /**
     * Returns a list of distinct trimmed names, or null when the value is not one.
     *
     * @return list<string>|null
     */
    private static function nameList(mixed $value): ?array
    {
        if (!is_array($value) || !array_is_list($value) || count($value) > self::MAX_NAMES) {
            return null;
        }
        $names = [];
        $seen = [];
        foreach ($value as $entry) {
            if (!is_string($entry)) {
                return null;
            }
            $trimmed = trim($entry);
            if ($trimmed === '' || preg_match('/\p{C}/u', $trimmed) === 1 || mb_strlen($trimmed, 'UTF-8') > self::MAX_NAME_CHARS) {
                return null;
            }
            $key = self::fold($trimmed);
            if (isset($seen[$key])) {
                continue;
            }
            $seen[$key] = true;
            $names[] = $trimmed;
        }

        return $names;
    }

    private static function fold(string $text): string
    {
        return mb_strtolower(trim($text), 'UTF-8');
    }

    /**
     * @return array{eligible: bool, reason: string, detail: string}
     */
    private static function verdict(bool $eligible, string $reason, string $detail): array
    {
        return ['eligible' => $eligible, 'reason' => $reason, 'detail' => $detail];
    }
}
