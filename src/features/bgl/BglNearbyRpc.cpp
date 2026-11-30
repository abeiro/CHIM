// People near a Background Life NPC, and their registration with CHIM. See BglNearbyRpc.h.

#include "features/bgl/BglNearbyRpc.h"

#include "core/Text.h"
#include "features/npcs/NpcRegistration.h"
#include "features/references/ReferenceResolver.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace chim {
    namespace {
        // One person found near the NPC, with the distance used to sort the answer.
        struct Neighbour {
            float distance = 0.0f;
            nlohmann::json entry;
        };

        // The actor a reference names ({plugin, refid} or {rid}); nullopt for a malformed reference,
        // a null pointer for one that names no actor.
        std::optional<RE::Actor*> actorOf(const nlohmann::json& argReference) {
            if (!argReference.is_object()) {
                return std::nullopt;
            }
            const auto plugin = argReference.value("plugin", nlohmann::json());
            const auto refid = argReference.value("refid", nlohmann::json());
            const auto rid = argReference.value("rid", nlohmann::json());
            if (plugin.is_string() && refid.is_string()) {
                const auto local = ReferenceResolver::parseRid(refid.get<std::string>());
                return local ? std::optional(ReferenceResolver::findActor(plugin.get<std::string>(), *local)) : std::nullopt;
            }
            if (rid.is_string()) {
                const auto formId = ReferenceResolver::parseRid(rid.get<std::string>());
                return formId ? std::optional(ReferenceResolver::findActor(*formId)) : std::nullopt;
            }
            return std::nullopt;
        }

        // True when the actor belongs to a vendor faction now. A negative rank means not a member.
        bool isMerchant(RE::Actor& argActor) {
            bool found = false;
            argActor.VisitFactions([&found](RE::TESFaction* argFaction, std::int8_t argRank) {
                if (argFaction && argRank >= 0 && argFaction->IsVendor()) {
                    found = true;
                }
                return found;
            });
            return found;
        }

        // What the server needs to describe and register one person: the npc.add identity fields, the
        // distance and two roles the game knows.
        nlohmann::json describe(RE::Actor& argActor, float argDistance) {
            auto*          base = argActor.GetActorBase();
            nlohmann::json entry = {
                {"rid", ReferenceResolver::toRid(argActor.GetFormID())},
                {"name", Text::limit(Text::from(argActor.GetDisplayFullName()), NpcRegistration::MAX_NAME_LENGTH)},
                {"distance", std::lround(argDistance)},
                {"loaded", argActor.Is3DLoaded()},
                {"guard", argActor.IsGuard()},
                {"merchant", isMerchant(argActor)},
            };
            if (base) {
                entry["base_rid"] = ReferenceResolver::toRid(base->GetFormID());
                entry["gender"] = base->GetSex() == RE::SEX::kFemale ? "female" : "male";
                if (base->npcClass) {
                    entry["class"] = Text::limit(base->npcClass->GetFullName(), NpcRegistration::MAX_DETAIL_LENGTH);
                }
            }
            if (const auto* race = argActor.GetRace()) {
                entry["race"] = Text::limit(race->GetFormEditorID(), NpcRegistration::MAX_DETAIL_LENGTH);
            }
            return entry;
        }

        // The name trimmed of outer spaces and with ASCII letters lowered, for comparing display names.
        std::string foldedName(std::string_view argName) {
            const auto first = argName.find_first_not_of(" \t");
            if (first == std::string_view::npos) {
                return {};
            }
            const auto last = argName.find_last_not_of(" \t");
            std::string folded(argName.substr(first, last - first + 1));
            std::transform(folded.begin(), folded.end(), folded.begin(), [](unsigned char argChar) {
                return static_cast<char>(argChar < 0x80 ? std::tolower(argChar) : argChar);
            });
            return folded;
        }

        // An actor reference as the server keys it: {plugin, refid}, or {rid} for one made at run time.
        nlohmann::json actorReference(RE::FormID argFormId) {
            if (ReferenceResolver::isRuntimeForm(argFormId)) {
                return {{"rid", ReferenceResolver::toRid(argFormId)}};
            }
            return {{"plugin", ReferenceResolver::owningPlugin(argFormId)}, {"refid", std::format("{:08X}", ReferenceResolver::localFormId(argFormId))}};
        }

        // True when argOther may talk with argNpc: a living, enabled, adult person CHIM manages the kind
        // of, not the player, not fighting and not hostile to the NPC.
        bool mayTalk(RE::Actor& argNpc, RE::Actor& argOther) {
            return &argOther != &argNpc && !argOther.IsPlayerRef() && !argOther.IsDead() && !argOther.IsDisabled() &&
                !argOther.IsDeleted() && !argOther.IsChild() && !argOther.IsInCombat() && !argOther.IsHostileToActor(&argNpc) &&
                NpcRegistration::isAllowedKind(&argOther);
        }
    }

    void BglNearbyRpc::install() {
        // Both read actors and their cells, which only the game thread may do.
        RpcDispatcher::get().add(NEARBY_METHOD, RpcDispatcher::Thread::Game, getNearby);
        RpcDispatcher::get().add(REGISTER_METHOD, RpcDispatcher::Thread::Game, registerNpc);
        RpcDispatcher::get().add(FIND_METHOD, RpcDispatcher::Thread::Game, findActors);
    }

    RpcOutcome BglNearbyRpc::findActors(const nlohmann::json& argParams) {
        // 1. Every actor reference in the game's form map is read once under the map's read lock; persistent
        //    NPCs of cells far from the player are there too. The player and deleted references are left out.
        // 2. A match is a display name equal to the asked one, ignoring ASCII case and outer spaces.
        // 3. Loaded actors come first, then by FormID, at most the limit; truncated says more matched.
        const auto name = argParams.value("name", nlohmann::json());
        if (!name.is_string() || name.get<std::string>().size() > MAX_FIND_NAME || foldedName(name.get<std::string>()).empty()) {
            return RpcOutcome::failure("bad_params", "name must be a text of 1 to 255 characters.");
        }
        std::size_t limit = DEFAULT_FIND_LIMIT;
        if (argParams.contains("limit")) {
            const auto value = argParams["limit"];
            if (!value.is_number_integer() || value.get<std::int64_t>() < 1 || value.get<std::int64_t>() > static_cast<std::int64_t>(MAX_FIND_LIMIT)) {
                return RpcOutcome::failure("bad_params", "limit must be an integer from 1 to 20.");
            }
            limit = static_cast<std::size_t>(value.get<std::int64_t>());
        }
        const auto wanted = foldedName(name.get<std::string>());
        std::vector<RE::Actor*> matches;
        {
            const auto& [forms, lock] = RE::TESForm::GetAllForms();
            const RE::BSReadLockGuard guard(lock);
            if (forms) {
                for (const auto& [formId, form] : *forms) {
                    auto* actor = form ? form->As<RE::Actor>() : nullptr;
                    if (actor && !actor->IsPlayerRef() && !actor->IsDeleted() && foldedName(Text::from(actor->GetDisplayFullName())) == wanted) {
                        matches.push_back(actor);
                    }
                }
            }
        }
        std::sort(matches.begin(), matches.end(), [](RE::Actor* argLeft, RE::Actor* argRight) {
            const bool leftLoaded = argLeft->Is3DLoaded();
            const bool rightLoaded = argRight->Is3DLoaded();
            return leftLoaded != rightLoaded ? leftLoaded : argLeft->GetFormID() < argRight->GetFormID();
        });
        nlohmann::json actors = nlohmann::json::array();
        for (std::size_t index = 0; index < matches.size() && index < limit; ++index) {
            auto* actor = matches[index];
            actors.push_back({
                {"actor", actorReference(actor->GetFormID())},
                {"name", Text::from(actor->GetDisplayFullName())},
                {"loaded", actor->Is3DLoaded()},
                {"dead", actor->IsDead()},
                {"disabled", actor->IsDisabled()},
            });
        }
        spdlog::info("bgl_actor_find matched={} listed={}", matches.size(), actors.size());
        return RpcOutcome::success({{"actors", std::move(actors)}, {"truncated", matches.size() > limit}});
    }

    RpcOutcome BglNearbyRpc::getNearby(const nlohmann::json& argParams) {
        // 1. The NPC and the place it is in: an interior cell, or a worldspace outdoors.
        // 2. Every actor of the four process lists, in the same interior cell, or outdoors in the same
        //    worldspace within the radius. Low-process actors are persistent NPCs in cells away from the
        //    player; their cell and position are kept by the game, so they count as well.
        // 3. The nearest first, at most the limit.
        const auto found = actorOf(argParams.value("actor", nlohmann::json()));
        if (!found) {
            return RpcOutcome::failure("bad_params", "actor needs plugin and refid, or rid.");
        }
        auto* npc = *found;
        if (!npc) {
            return RpcOutcome::failure("actor_not_found", "No actor matches the reference.");
        }
        float radius = DEFAULT_RADIUS;
        if (argParams.contains("radius")) {
            const auto value = argParams["radius"];
            if (!value.is_number() || value.get<double>() <= 0.0 || value.get<double>() > MAX_RADIUS) {
                return RpcOutcome::failure("bad_params", "radius must be a number above 0 and at most 16384.");
            }
            radius = value.get<float>();
        }
        std::size_t limit = DEFAULT_LIMIT;
        if (argParams.contains("limit")) {
            const auto value = argParams["limit"];
            if (!value.is_number_integer() || value.get<std::int64_t>() < 1 || value.get<std::int64_t>() > static_cast<std::int64_t>(MAX_LIMIT)) {
                return RpcOutcome::failure("bad_params", "limit must be an integer from 1 to 40.");
            }
            limit = static_cast<std::size_t>(value.get<std::int64_t>());
        }
        auto* cell = npc->GetParentCell();
        if (!cell) {
            return RpcOutcome::failure("no_cell", "The actor is in no cell the game knows.");
        }
        const bool  interior = cell->IsInteriorCell();
        auto*       worldspace = interior ? nullptr : npc->GetWorldspace();
        const auto  origin = npc->GetPosition();
        auto*       processLists = RE::ProcessLists::GetSingleton();
        std::vector<Neighbour> neighbours;
        std::size_t            scanned = 0;
        if (processLists) {
            for (auto* list : {&processLists->highActorHandles, &processLists->middleHighActorHandles, &processLists->middleLowActorHandles,
                     &processLists->lowActorHandles}) {
                for (const auto& handle : *list) {
                    if (++scanned > MAX_ACTORS_SCANNED) {
                        break;
                    }
                    // The counted pointer keeps the actor alive while it is read.
                    const auto other = handle.get();
                    if (!other || !mayTalk(*npc, *other)) {
                        continue;
                    }
                    auto* otherCell = other->GetParentCell();
                    if (!otherCell) {
                        continue;
                    }
                    const float distance = origin.GetDistance(other->GetPosition());
                    const bool  near = interior ? otherCell == cell
                                                : !otherCell->IsInteriorCell() && other->GetWorldspace() == worldspace && distance <= radius;
                    if (near) {
                        neighbours.push_back({distance, describe(*other, distance)});
                    }
                }
            }
        }
        std::sort(neighbours.begin(), neighbours.end(), [](const Neighbour& argLeft, const Neighbour& argRight) {
            return argLeft.distance < argRight.distance;
        });
        nlohmann::json nearby = nlohmann::json::array();
        for (std::size_t index = 0; index < neighbours.size() && index < limit; ++index) {
            nearby.push_back(std::move(neighbours[index].entry));
        }
        spdlog::info("bgl_nearby_read actor={:08X} interior={} found={} listed={} scanned={}", npc->GetFormID(), interior, neighbours.size(),
            nearby.size(), std::min(scanned, MAX_ACTORS_SCANNED));
        return RpcOutcome::success({
            {"actor", {{"rid", ReferenceResolver::toRid(npc->GetFormID())}, {"interior", interior},
                          {"cell_rid", ReferenceResolver::toRid(cell->GetFormID())},
                          {"worldspace_rid", worldspace ? nlohmann::json(ReferenceResolver::toRid(worldspace->GetFormID())) : nlohmann::json()}}},
            {"radius", radius},
            {"nearby", std::move(nearby)},
            {"truncated", neighbours.size() > limit || scanned > MAX_ACTORS_SCANNED},
        });
    }

    RpcOutcome BglNearbyRpc::registerNpc(const nlohmann::json& argParams) {
        // NpcRegistration decides whether the actor is new, and sends npc.add once the session is ready;
        // the server learns the character_id from that request, as for any NPC the player meets.
        const auto found = actorOf(argParams.value("actor", nlohmann::json()));
        if (!found) {
            return RpcOutcome::failure("bad_params", "actor needs plugin and refid, or rid.");
        }
        auto* actor = *found;
        if (!actor) {
            return RpcOutcome::failure("actor_not_found", "No actor matches the reference.");
        }
        if (actor->IsPlayerRef() || !NpcRegistration::isAllowedKind(actor)) {
            return RpcOutcome::success({{"queued", false}, {"reason", "not_managed_kind"}});
        }
        NpcRegistration::registerActor(actor);
        spdlog::info("bgl_npc_register actor={:08X}", actor->GetFormID());
        return RpcOutcome::success({{"queued", true}});
    }
}
