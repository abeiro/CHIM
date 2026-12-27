// npc.relationships.get. See RelationshipRpc.h.

#include "features/rpc/RelationshipRpc.h"

#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorRelationships.h"
#include "skyrim/PluginForms.h"

#include <string>

namespace chim {
    void RelationshipRpc::install() {
        // Form data, read on the game thread; the task queue also runs while a menu pauses the game.
        RpcDispatcher::get().add(METHOD, RpcDispatcher::Thread::Game, getRelationships);
    }

    RpcOutcome RelationshipRpc::getRelationships(const nlohmann::json& argParams) {
        const auto plugin = argParams.value("plugin", nlohmann::json());
        const auto baseFormId = argParams.value("base_formid", nlohmann::json());
        const auto refid = argParams.value("refid", nlohmann::json());
        const auto& local = baseFormId.is_string() ? baseFormId : refid;
        if (!plugin.is_string() || plugin.get<std::string>().empty() || !local.is_string()) {
            return RpcOutcome::failure("bad_params", "plugin and base_formid, or plugin and refid, are required.");
        }
        const auto localFormId = ReferenceResolver::parseRid(local.get<std::string>());
        auto*      data = RE::TESDataHandler::GetSingleton();
        if (!localFormId || !data) {
            return RpcOutcome::failure("bad_params", "The FormID must be 1 to 8 hexadecimal digits.");
        }

        const RE::TESNPC* base = nullptr;
        if (baseFormId.is_string()) {
            base = PluginForms::lookup<RE::TESNPC>(*data, *localFormId, plugin.get<std::string>());
        } else if (const auto* form = PluginForms::lookup(*data, *localFormId, plugin.get<std::string>()); const auto* reference = form ? form->As<RE::TESObjectREFR>() : nullptr) {
            const auto* object = reference->GetBaseObject();
            base = object ? object->As<RE::TESNPC>() : nullptr;
        }
        // A run-time base (a spawned copy) has the records of the plugin record its face comes from.
        if (base && ReferenceResolver::isRuntimeForm(base->GetFormID())) {
            base = base->GetRootFaceNPC();
        }
        if (!base || ReferenceResolver::isRuntimeForm(base->GetFormID())) {
            return RpcOutcome::failure("npc_not_found", "No NPC base record matches the reference.");
        }

        auto relationships = nlohmann::json::array();
        for (const auto& relationship : ActorRelationships::readAll(*base)) {
            const auto owner = ReferenceResolver::owningPlugin(relationship.otherBase);
            if (!owner.empty()) {
                relationships.push_back({{"rid", ReferenceResolver::toRid(relationship.otherBase)}, {"plugin", owner}, {"name", relationship.otherName},
                    {"role", relationship.role}, {"label", relationship.label}, {"family", relationship.family}, {"rank", relationship.rank}});
            }
        }
        return RpcOutcome::success({{"base_rid", ReferenceResolver::toRid(base->GetFormID())}, {"relationships", std::move(relationships)}});
    }
}
