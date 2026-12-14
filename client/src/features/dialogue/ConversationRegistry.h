// Live conversations and their current exchanges. No state survives a game session.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <set>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    class ConversationRegistry {
    public:
        // One group member, kept by its registered handle and registration.
        struct Member {
            RE::FormID      formId = 0;
            RE::ActorHandle handle;
            std::string     rid;
            std::int64_t    characterId = 0;
            std::string     registration;
            std::string     name;
            // Which joining this is: a member removed or dropped and chosen again gets a new one, so a chain
            // that captured the earlier joining never lets it answer again.
            std::uint64_t   joined = 0;
            bool            automatic = false;
        };

        // Only the game thread touches actor handles and membership.
        struct Conversation {
            std::uint64_t            localEpoch = 0;
            std::string              sessionId;
            std::uint64_t            connection = 0;
            RE::FormID               cell = 0;
            std::string              id;
            std::vector<Member>      group;
            std::set<RE::FormID>     excluded;
            RE::ActorHandle          voiceFocus;
            RE::FormID               focusId = 0;
            RE::FormID               addressed = 0;
            std::string              rootChain;
            std::uint64_t            rootJoined = 0;
            std::chrono::steady_clock::time_point reservedUntil{};
        };

        // Off-thread cell events only need the flag to schedule a game-thread check.
        static Conversation player;
        static bool enabled();
        static void poll();
        static bool releaseIdleExchange(const std::string& argConversation);
        // Cancellation also runs on input workers. They need only the session-bound ID, never actor handles.
        static inline std::mutex identityMutex;
        static inline std::string playerSession;
        static inline std::string playerId;
        static inline std::atomic_bool groupSelected{false};
        static inline std::uint64_t groupJoins = 0;

        // The result handler owns the exchange lock and all playback evidence.
        struct Exchange;
        static std::optional<Exchange> playerExchange;
    };
}
