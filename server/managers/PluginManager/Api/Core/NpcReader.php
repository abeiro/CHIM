<?php

/**
 * core()->npcs(): reads registered NPCs for a plugin: one profile, or a list of ids and names.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Core;

use Chim\Core\DbManager\Dao\ContextEventDAO;
use Chim\Core\DbManager\Dao\NpcDAO;
use Chim\Core\DbManager\Dao\NpcTaskDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\ContextEvent;
use Chim\Core\Entities\System\Npc;
use Chim\Core\Entities\System\NpcActor;
use Chim\Managers\CharacterManager\ActorIdentity;
use Chim\Managers\ReferenceResolver\ActorReferenceResolver;
use Chim\Managers\ReferenceResolver\RuntimeId;
use Chim\Managers\ReferenceResolver\RuntimeReferenceResolver;
use InvalidArgumentException;

final class NpcReader
{
    private const MAX_LIST = 500;
    private const MAX_NAME_LENGTH = 200;

    /**
     * Keeps the core service whose active playthrough every read uses.
     *
     * @internal Built by core(); plugins never create it.
     */
    public function __construct(private readonly CoreService $core)
    {
    }

    /**
     * Returns the NPC's profile, or null when no NPC has this character id.
     *
     * rid is the game's id in the newest event of the active playthrough that names the NPC, or null. race and gender
     * are the game's own words for the first registered actor. isFollower means the NPC is in party(). isDead means
     * the game reported its death in the active playthrough.
     *
     * It also gives the authored profile texts personality, occupation and skills ('' when none is stored), plugin
     * and basePlugin (the plugin of the placed reference and of the NPC's base record, the mod it comes from; null
     * when the game never sent them), tasks (the open reminder tasks the NPC holds in the active playthrough, oldest
     * first) and relationshipToPlayer ({affinity, type} from relationship()->get(), or null). chim stores no
     * relationship tier label and no in-game AI package task, so neither is given.
     *
     * isChild is true when the race the game sent at registration is a child race by the game's profile
     * (GameProfile::isChildRace(); in Skyrim its editor ID holds "Child"), false for another race, and null when the
     * game sent no race.
     *
     * isEssential tells whether the game marked the first registered actor essential when it last
     * registered it, or null when the game never said (an older game, or an NPC not registered since the upgrade).
     *
     * @return array{characterId: int, name: string, rid: string|null, race: string|null, gender: string|null,
     *     isFollower: bool, isDead: bool, profileId: int|null, bio: string, personality: string, occupation: string,
     *     skills: string, plugin: string|null, basePlugin: string|null, tasks: list<string>,
     *     relationshipToPlayer: array{affinity: int, type: string}|null, isChild: bool|null,
     *     isEssential: bool|null}|null
     */
    public function get(int $characterId): ?array
    {
        Database::boot();
        $npc = $characterId < 1 ? null : Npc::findByCharacterId($characterId);
        if ($npc === null) {
            return null;
        }
        $actor = NpcActor::findByCharacterId($characterId)[0] ?? null;
        $playthrough = $this->core->playthrough();
        $rid = null;
        $dead = false;
        if ($playthrough !== null) {
            $seen = ContextEvent::findHappened($playthrough['id'], $playthrough['gamets'], $playthrough['gametm'], null, 1, null, $characterId)[0] ?? null;
            foreach ($seen?->getCharactersPresent() ?? [] as $present) {
                if (is_array($present) && ($present['character_id'] ?? null) === $characterId && is_string($present['rid'] ?? null)) {
                    $rid = $present['rid'];
                    break;
                }
            }
            $dead = ContextEventDAO::diedAfter($playthrough['id'], $characterId, 0, 0, $playthrough['gamets']);
        }
        $texts = $npc->getProfileTexts();
        $bio = $texts['bio'] ?? '';
        $tasks = $playthrough === null ? [] : NpcTaskDAO::remindersForPrompt($playthrough['id'], $characterId);
        $toPlayer = $this->core->relationship()->get($characterId, CoreService::PLAYER);

        return [
            'characterId' => $characterId,
            'name' => $npc->getCanonicalName(),
            'rid' => $rid,
            'race' => $actor?->getRace(),
            'gender' => $actor?->getGender(),
            'isFollower' => in_array($characterId, array_column($this->core->party(), 'characterId'), true),
            'isDead' => $dead,
            'profileId' => $npc->getProfileId(),
            'bio' => is_string($bio) ? $bio : '',
            'personality' => is_string($texts['personality'] ?? null) ? $texts['personality'] : '',
            'occupation' => is_string($texts['occupation'] ?? null) ? $texts['occupation'] : '',
            'skills' => $npc->getLegacySkills() ?? '',
            'plugin' => $actor?->getPlugin(),
            'basePlugin' => $actor?->getBasePlugin(),
            'tasks' => $tasks,
            'relationshipToPlayer' => $toPlayer === null ? null : ['affinity' => $toPlayer['affinity'], 'type' => $toPlayer['type']],
            'isChild' => ActorIdentity::isChildRace($actor?->getRace()),
            'isEssential' => $actor?->isEssential(),
        ];
    }

    /**
     * Returns registered NPCs as {characterId, name}, ordered by name, then character id.
     *
     * $nameContains keeps the NPCs whose name holds it, ignoring case; '' lists every NPC. Use get() for a full profile.
     *
     * @return list<array{characterId: int, name: string}>
     * @throws InvalidArgumentException When $limit is not 1 to 500, $offset is negative or $nameContains is too long.
     */
    public function list(string $nameContains = '', int $limit = 100, int $offset = 0): array
    {
        if ($limit < 1 || $limit > self::MAX_LIST || $offset < 0) {
            throw new InvalidArgumentException('list() reads 1 to ' . self::MAX_LIST . ' NPCs from an offset of 0 or more.');
        }
        $nameContains = trim($nameContains);
        if (mb_strlen($nameContains) > self::MAX_NAME_LENGTH) {
            throw new InvalidArgumentException('A name is at most ' . self::MAX_NAME_LENGTH . ' characters.');
        }
        Database::boot();

        return array_map(
            static fn (array $row): array => ['characterId' => $row['character_id'], 'name' => $row['canonical_name']],
            NpcDAO::listNames($nameContains, false, $limit, $offset)
        );
    }

    /**
     * Returns the profile of the NPC with this name, ignoring case, or null.
     *
     * Names are not unique: when several NPCs share it, the one with the lowest character id is returned.
     */
    public function byName(string $name): ?array
    {
        $name = trim($name);
        if ($name === '' || mb_strlen($name) > self::MAX_NAME_LENGTH) {
            return null;
        }
        Database::boot();
        $match = NpcDAO::listNames($name, true, 1, 0)[0] ?? null;

        return $match === null ? null : $this->get($match['character_id']);
    }

    /**
     * Returns the profile of the NPC the game knows by this 8-hex runtime id, or null.
     */
    public function byRid(string $rid): ?array
    {
        $parsed = RuntimeId::tryParse(strtoupper($rid));
        if ($parsed === null || $parsed->isPlayer()) {
            return null;
        }
        Database::boot();
        $resolved = RuntimeReferenceResolver::createDefault()->resolve(ActorReferenceResolver::REFERENCE_TYPE, $parsed->value);

        return $resolved->isResolved() && is_int($resolved->stableId) ? $this->get($resolved->stableId) : null;
    }
}
