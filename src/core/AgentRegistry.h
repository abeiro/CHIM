// Global list of the NPCs (agents) the plugin knows in this game session, keyed by rid. It holds
// plain data only, no game pointers, so any thread may use it.

#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace chim {
    // One NPC as the plugin knows it: what was read from the game and what the server answered.
    struct Agent {
        // Where the server registration stands.
        enum class State {
            UNSENT,    // seen in game, npc.add not queued yet or refused locally
            SENT,      // npc.add queued or accepted, result not received yet
            MANAGED,   // the server returned a character_id
            REJECTED,  // the server refused the NPC; it is not sent again this session
        };

        std::string   rid;
        std::string   baseRid;
        std::string   plugin;
        std::string   name;
        std::string   race;
        std::string   gender;
        std::string   className;
        // Voice type editor ID in lowercase (such as "femaleeventoned") and its rid; empty when none.
        std::string   voiceId;
        std::string   voiceTypeRid;
        // Actors created at run time (FF rid): the nearest base NPC record that comes from a plugin,
        // its rid and plugin. Empty for plugin actors and when no such record exists.
        std::string   templateRid;
        std::string   templatePlugin;
        // "manual" when the player asked to activate this NPC (npc.activation); empty for the server's policy.
        std::string   activation;
        // Whether the server made the NPC AI-driven, and why (npc.add.result active, activation_reason).
        bool          active = false;
        std::string   activationReason;
        // In-game time the NPC was first seen this session, in the server's gamets scale.
        std::int64_t  gamets = 0;
        State         state = State::UNSENT;
        std::int64_t  characterId = 0;
        std::string   managedBy;
        std::string   reason;
    };

    // Single shared registry. Every method locks one mutex for a short copy, so it is safe from the
    // game thread, the API worker and the socket thread alike.
    class AgentRegistry {
    public:
        // Returns the shared registry, created on first use.
        static AgentRegistry& get();

        // Adds argAgent unless its rid is already known. Returns true when it was added.
        bool add(const Agent& argAgent);

        // Like add(), but a known agent with the same rid and another name is replaced and true is
        // returned. For actors created at run time: the game gives a deleted runtime actor's FormID to
        // the next one it creates, and the name (RealNames Extended) is what tells them apart.
        bool addOrReplaceReused(const Agent& argAgent);

        // Sets the name of the agent with argRid to argName. Returns the previous name when it was
        // different, nothing when the rid is unknown or the name is the same.
        std::optional<std::string> rename(const std::string& argRid, const std::string& argName);

        // Returns a copy of the agent with argRid, if known.
        std::optional<Agent> find(const std::string& argRid) const;

        // Moves an agent to argState, keeping everything else. Unknown rids are ignored.
        void setState(const std::string& argRid, Agent::State argState);

        // Stores the server answer for argRid: its state, character_id, manager and reason.
        void setResult(const std::string& argRid, Agent::State argState, std::int64_t argCharacterId, const std::string& argManagedBy,
            const std::string& argReason);

        // Marks argRid as manually activated, so this and later npc.add requests carry activation "manual".
        void setManualActivation(const std::string& argRid);

        // Stores whether the server activated argRid and its reason.
        void setActivationResult(const std::string& argRid, bool argActive, const std::string& argReason);

        // Returns copies of all agents in argState.
        std::vector<Agent> withState(Agent::State argState) const;

        // Forgets every agent. Called when a new game starts or a save is loaded.
        void clear();

    private:
        AgentRegistry() = default;

        mutable std::mutex                     mutex;
        std::unordered_map<std::string, Agent> agents;
    };
}
