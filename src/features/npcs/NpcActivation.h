// The player's saved activation choice for placed NPCs, private to one playthrough: reads and writes
// it with POST /api/v1/npc/activation and keeps the choices of the load session being played, so
// registration, readiness and the choice of listener can honour Always enabled and Excluded. A value
// counts only while its load session is still the ready one; a failed read changes nothing and the
// plugin then behaves exactly as without saved choices.

#pragma once

#include "core/LoadEpoch.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace chim {
    // Saved choices of the current load session and the requests that read and change them. The store
    // is locked, so any thread may query it; requests are queued on the game thread.
    class NpcActivation {
    public:
        static constexpr auto PATH = "/api/v1/npc/activation";
        static constexpr auto READ_TYPE = "npc.activation.read";
        static constexpr auto SET_TYPE = "npc.activation.set";
        // Most choices one list answer may carry. A longer or truncated list is not applied at all.
        static constexpr std::size_t MAX_LISTED = 512;
        // Longest plugin name the server accepts. Only printable ASCII names without outer spaces are keyed,
        // as the server lowercases with mb_strtolower(trim()) and the plugin lowercases ASCII only.
        static constexpr std::size_t MAX_PLUGIN_LENGTH = 260;

        // The saved choice. Automatic is the [Npcs] policy and is what the server keeps when no row exists.
        enum class Preference {
            AUTOMATIC,
            ALWAYS,
            EXCLUDED,
        };

        // The active playthrough and its control revision when a read answered. A write must carry it, and
        // the server refuses it once a save, load or switch has moved the control revision on.
        struct Witness {
            std::int64_t controlRevision = 0;
            std::string  playthroughId;
        };

        // A placed NPC as the server keys its choice: the rid sent with each request, the owning plugin
        // and the key built from the plugin in lowercase and the local FormID.
        struct ActorKey {
            std::string rid;
            std::string plugin;
            std::string localId;
            std::string key;
        };

        // What the current session knows about one NPC's choice.
        struct Saved {
            Preference value = Preference::AUTOMATIC;
            // An edit is on its way or ended without a known outcome. The NPC is not ready until a new
            // read of that NPC answers.
            bool uncertain = false;
            // value was read or saved in this session, not only assumed because nothing is known.
            bool known = false;
        };

        // One answer to readOne(), handed to the game thread.
        struct ReadResult {
            enum class Outcome {
                READ,         // value and witness are the server's answer for this NPC and session
                UNSUPPORTED,  // the server has no activation route (404)
                FAILED,       // no usable answer; nothing was learned
            };

            Outcome     outcome = Outcome::FAILED;
            Preference  value = Preference::AUTOMATIC;
            Witness     witness;
            std::string reason;
        };

        // One answer to write(), handed to the game thread.
        struct WriteResult {
            enum class Outcome {
                SAVED,        // the server stored value; changed says whether it differed
                NOT_CHANGED,  // a definite refusal (stale witness, invalid identity, not sent): nothing was written
                CONFLICT,     // stale_preference: the saved value is not the expected one; the NPC waits for a new read
                UNKNOWN,      // no usable answer: the write may have been applied; the NPC waits for a new read
            };

            Outcome     outcome = Outcome::UNKNOWN;
            bool        changed = false;
            std::string reason;
        };

        using ReadCallback = std::function<void(const ReadResult&)>;
        using WriteCallback = std::function<void(const WriteResult&)>;

        // Game thread, once a session is ready: queues one read of every saved choice of this session, after
        // the plugin manifest queued before it. Repeated calls in the same session do nothing. When a complete
        // list was applied and holds an Always enabled NPC, argOnAlways runs on the game thread while the
        // session is still the ready one, so NPCs that are already loaded can be found again.
        static void requestList(std::function<void()> argOnAlways);

        // Game thread: queues a read of argKey's choice in argSession. argCallback runs on the game thread
        // with the answer; it is not called when the request could not be queued (returns false).
        static bool readOne(const ActorKey& argKey, const LoadSession& argSession, ReadCallback argCallback);

        // Game thread: queues a write of argValue for argKey, which the server makes only while the saved
        // value is still argExpected and argWitness is current. The NPC is uncertain until the answer is
        // known. Never sent again automatically. argCallback runs on the game thread; it is not called when
        // the request could not be queued (returns false).
        static bool write(const ActorKey& argKey, const LoadSession& argSession, const Witness& argWitness, Preference argExpected, Preference argValue,
            WriteCallback argCallback);

        // Game thread: the key the server stores argActor's choice under, or nothing for an actor created
        // at run time (FF), one whose plugin is not loaded, one whose plugin name the server would not key
        // the same way (see MAX_PLUGIN_LENGTH), or no actor.
        static std::optional<ActorKey> keyOf(RE::Actor* argActor);

        // Any thread: argKey's choice in the ready session. Automatic and certain when nothing is known.
        static Saved savedFor(const std::string& argKey);

        // Game thread: savedFor() of argActor's key; Automatic for actors without one.
        static Saved savedFor(RE::Actor* argActor);

        // The wire name of argValue: "automatic", "always" or "excluded".
        static std::string_view valueName(Preference argValue);

    private:
        // The choices of one load session, under stateMutex.
        struct SessionState {
            LoadSession                                 session;
            bool                                        listRequested = false;
            std::unordered_map<std::string, Preference> values;
            std::unordered_set<std::string>             uncertain;
        };

        // Returns the state of argSession, starting it empty when it belongs to another session. stateMutex held.
        static SessionState& stateOf(const LoadSession& argSession);

        // API worker: checks a list answer for argSession and applies it whole, or not at all. Returns
        // whether an Always enabled NPC is in the applied list.
        static bool applyList(const LoadSession& argSession, const nlohmann::json& argBody, int argStatus);

        // state is defined in NpcActivation.cpp: an inline definition here would need SessionState's
        // default member initializers before NpcActivation is complete, which GCC refuses.
        static inline std::mutex stateMutex;
        static SessionState      state;
    };
}
