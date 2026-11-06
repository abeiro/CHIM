// actor.inventory.get. See InventoryRpc.h.

#include "features/rpc/InventoryRpc.h"

#include "core/Text.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorInventory.h"

namespace chim {
    void InventoryRpc::install() {
        // Inventories are engine data, so the call runs on the game thread.
        RpcDispatcher::get().add(METHOD, RpcDispatcher::Thread::Game, getInventory);
    }

    RpcOutcome InventoryRpc::getInventory(const nlohmann::json& argParams) {
        // The plugin form is the normal one; rid exists for references created while the game runs.
        const auto plugin = argParams.value("plugin", nlohmann::json());
        const auto refid = argParams.value("refid", nlohmann::json());
        const auto rid = argParams.value("rid", nlohmann::json());
        RE::Actor* actor = nullptr;
        if (plugin.is_string() && refid.is_string()) {
            const auto localFormId = ReferenceResolver::parseRid(refid.get<std::string>());
            if (!localFormId) {
                return RpcOutcome::failure("bad_params", "refid must be 1 to 8 hexadecimal digits.");
            }
            actor = ReferenceResolver::findActor(plugin.get<std::string>(), *localFormId);
        } else if (rid.is_string()) {
            const auto formId = ReferenceResolver::parseRid(rid.get<std::string>());
            if (!formId) {
                return RpcOutcome::failure("bad_params", "rid must be 1 to 8 hexadecimal digits.");
            }
            actor = ReferenceResolver::findActor(*formId);
        } else {
            return RpcOutcome::failure("bad_params", "plugin and refid, or rid, are required.");
        }
        if (!actor) {
            return RpcOutcome::failure("actor_not_found", "No loaded actor matches the reference.");
        }

        auto result = ActorInventory::toJson(ActorInventory::read(actor));
        result["actor"] = {{"rid", ReferenceResolver::toRid(actor->GetFormID())}, {"name", Text::from(actor->GetDisplayFullName())}};
        return RpcOutcome::success(std::move(result));
    }
}
