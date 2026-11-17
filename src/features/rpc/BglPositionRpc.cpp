// bgl.position.get. See BglPositionRpc.h.

#include "features/rpc/BglPositionRpc.h"

#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "skyrim/ActorPosition.h"

#include <vector>

namespace chim {
    void BglPositionRpc::install() {
        // Positions are engine data, so the call runs on the game thread.
        RpcDispatcher::get().add(METHOD, RpcDispatcher::Thread::Game, getPositions);
    }

    RpcOutcome BglPositionRpc::getPositions(const nlohmann::json& argParams) {
        // 1. The whole list is checked first, so a malformed call reads nothing.
        // 2. Each actor is looked up like actor.inventory.get does: plugin + local refid, or rid.
        // 3. Every sample carries the same game time, the moment of this call.
        const auto actors = argParams.value("actors", nlohmann::json());
        if (!actors.is_array() || actors.empty() || actors.size() > MAX_ACTORS) {
            return RpcOutcome::failure("bad_params", "actors must be a list of 1 to 20 references.");
        }
        std::vector<RE::Actor*> found;
        for (const auto& reference : actors) {
            const auto plugin = reference.is_object() ? reference.value("plugin", nlohmann::json()) : nlohmann::json();
            const auto refid = reference.is_object() ? reference.value("refid", nlohmann::json()) : nlohmann::json();
            const auto rid = reference.is_object() ? reference.value("rid", nlohmann::json()) : nlohmann::json();
            if (plugin.is_string() && refid.is_string()) {
                const auto localFormId = ReferenceResolver::parseRid(refid.get<std::string>());
                if (!localFormId) {
                    return RpcOutcome::failure("bad_params", "refid must be 1 to 8 hexadecimal digits.");
                }
                found.push_back(ReferenceResolver::findActor(plugin.get<std::string>(), *localFormId));
            } else if (rid.is_string()) {
                const auto formId = ReferenceResolver::parseRid(rid.get<std::string>());
                if (!formId) {
                    return RpcOutcome::failure("bad_params", "rid must be 1 to 8 hexadecimal digits.");
                }
                found.push_back(ReferenceResolver::findActor(*formId));
            } else {
                return RpcOutcome::failure("bad_params", "Each actor needs plugin and refid, or rid.");
            }
        }

        const auto     gamets = SaveState::currentGamets();
        nlohmann::json samples = nlohmann::json::array();
        nlohmann::json missing = nlohmann::json::array();
        for (std::size_t index = 0; index < found.size(); ++index) {
            if (found[index]) {
                auto sample = ActorPosition::read(*found[index], gamets);
                spdlog::info("bgl_position_read source=rpc actor={} package={} cell={} location={}", sample["rid"].get<std::string>(),
                    sample["package"].dump(), sample["cell_rid"].dump(), sample["location_rid"].dump());
                samples.push_back(std::move(sample));
            } else {
                missing.push_back(index);
            }
        }
        return RpcOutcome::success({{"samples", std::move(samples)}, {"missing", std::move(missing)}});
    }
}
