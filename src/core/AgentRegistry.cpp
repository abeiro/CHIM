// AgentRegistry implementation. See AgentRegistry.h.

#include "core/AgentRegistry.h"

#include <utility>

namespace chim {
    AgentRegistry& AgentRegistry::get() {
        // Heap allocated and never deleted, like the other process-lifetime singletons, so no
        // destructor runs while worker threads may still use it at process exit.
        static auto* instance = new AgentRegistry();
        return *instance;
    }

    bool AgentRegistry::add(const Agent& argAgent) {
        // try_emplace leaves an existing entry untouched, so a second sighting changes nothing.
        std::lock_guard lock(mutex);
        return agents.try_emplace(argAgent.rid, argAgent).second;
    }

    bool AgentRegistry::addOrReplaceReused(const Agent& argAgent) {
        // The replaced agent's result belonged to the previous actor, so the new one starts UNSENT.
        std::lock_guard lock(mutex);
        const auto [found, added] = agents.try_emplace(argAgent.rid, argAgent);
        if (added) {
            return true;
        }
        if (found->second.name == argAgent.name) {
            return false;
        }
        found->second = argAgent;
        return true;
    }

    std::optional<Agent> AgentRegistry::find(const std::string& argRid) const {
        // A copy is returned, so the caller never holds a reference into the locked map.
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end()) {
            return std::nullopt;
        }
        return found->second;
    }

    void AgentRegistry::setState(const std::string& argRid, Agent::State argState) {
        // Unknown rids are ignored: the session may have been cleared while a request was in flight.
        std::lock_guard lock(mutex);
        if (const auto found = agents.find(argRid); found != agents.end()) {
            found->second.state = argState;
        }
    }

    void AgentRegistry::setResult(const std::string& argRid, Agent::State argState, std::int64_t argCharacterId, const std::string& argManagedBy,
        const std::string& argReason) {
        // Same rule as setState for unknown rids.
        std::lock_guard lock(mutex);
        if (const auto found = agents.find(argRid); found != agents.end()) {
            found->second.state = argState;
            found->second.characterId = argCharacterId;
            found->second.managedBy = argManagedBy;
            found->second.reason = argReason;
        }
    }

    std::optional<std::string> AgentRegistry::rename(const std::string& argRid, const std::string& argName) {
        // Only the name changes; state and the server result stay, as the server keeps the character.
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end() || found->second.name == argName) {
            return std::nullopt;
        }
        auto previous = std::exchange(found->second.name, argName);
        return previous;
    }

    void AgentRegistry::setManualActivation(const std::string& argRid) {
        // Unknown rids are ignored, like setState.
        std::lock_guard lock(mutex);
        if (const auto found = agents.find(argRid); found != agents.end()) {
            found->second.activation = "manual";
        }
    }

    void AgentRegistry::setActivationResult(const std::string& argRid, bool argActive, const std::string& argReason) {
        // Unknown rids are ignored, like setState.
        std::lock_guard lock(mutex);
        if (const auto found = agents.find(argRid); found != agents.end()) {
            found->second.active = argActive;
            found->second.activationReason = argReason;
        }
    }

    std::vector<Agent> AgentRegistry::withState(Agent::State argState) const {
        // Copies under the lock; the caller works on the copies after it is released.
        std::lock_guard    lock(mutex);
        std::vector<Agent> result;
        for (const auto& [rid, agent] : agents) {
            if (agent.state == argState) {
                result.push_back(agent);
            }
        }
        return result;
    }

    void AgentRegistry::clear() {
        // Drops every agent; their registrations are sent again as the NPCs are met.
        std::lock_guard lock(mutex);
        agents.clear();
    }
}
