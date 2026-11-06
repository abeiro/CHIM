// Global list of the NPCs (agents) the plugin knows in this game session, keyed by rid. It holds
// plain data only, no game pointers, so any thread may use it.

#pragma once

#include "core/LoadEpoch.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace chim {
    // One guarded npc.add of this game session: its ID, the confirmed load it was minted in and its
    // body, frozen at mint so every POST sends the same bytes. Plain data; dropped with the agent.
    struct RegistrationOperation {
        enum class State {
            PREPARED,      // minted; not queued yet, or the last queue claim was refused
            QUEUED,        // a POST claim is out; no HTTP answer yet
            AWAIT_RESULT,  // the HTTP answer was 202; the result or receipt is still unknown
            UNCERTAIN,     // the POST may have reached the server; the receipt must be read first
            MANAGED,       // settled: managed, current load, binding verified
            REJECTED,      // settled: the server rejected the NPC, or a 400 before acceptance
            STALE,         // settled: stale outcome, or is_current false
            CONFLICT,      // settled: operation_conflict (a client defect)
            UNKNOWN,       // settled locally: attempts used up, malformed or mismatched answer
        };
        // What the single outstanding request is, if any.
        enum class Request { NONE, POST, RECEIPT };

        std::string         operationId;          // lowercase UUID from Uuid::random()
        ConfirmedLoadOrigin origin;               // copied on the game thread at mint
        std::string         name;                 // the npc.name frozen in the body (at most MAX_NAME_LENGTH)
        std::string         bodyText;             // frozen JSON; emptied once settled
        bool                notifyPlayer = false; // minted from an explicit manual activation
        State               state = State::PREPARED;
        Request             request = Request::NONE;
        State               claimedFrom = State::PREPARED; // state before the outstanding claim (refusal restore)
        std::uint32_t       claimToken = 0;       // local only: identifies the outstanding claim; saturates
        int                 postAttempts = 0;     // POSTs the queue accepted (may have reached the wire)
        int                 receiptReads = 0;     // receipt GETs the queue accepted
        int                 waitPasses = 0;       // periodic passes spent waiting since the last answer
        // Set only in MANAGED, from the verified answer.
        std::string         bindingId;
        std::string         assignmentId;
        std::int64_t        assignmentRevision = 0;
        std::int64_t        characterId = 0;

        // True once settled; the body is empty from then on.
        bool isTerminal() const { return state >= State::MANAGED; }
    };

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
        // The guarded npc.add of this agent in this game session; empty until one is minted.
        std::optional<RegistrationOperation> registration;
        // A rename or manual activation that arrived while the operation was open, coalesced until it
        // settles. deferredPreviousName is the open operation's frozen name, kept from the first deferral.
        bool          deferredRename = false;
        std::string   deferredPreviousName;
        bool          deferredManual = false;
        // An earlier registration on this rid may still commit after this agent's (FF reuse, or a manual
        // follow-up of an UNKNOWN operation), so its references fail closed. Sticky until clear().
        bool          predecessorUnsettled = false;
    };

    // A validated terminal answer for one operation, written in one lock. The name is never written by
    // an answer; rename() stays the only name writer.
    struct RegistrationAnswer {
        RegistrationOperation::State state = RegistrationOperation::State::UNKNOWN;
        Agent::State        agentState = Agent::State::REJECTED;
        std::int64_t        characterId = 0;
        std::string         managedBy;
        std::string         reason;
        // Written only when the answer carried a validated value.
        std::optional<bool> active;
        std::string         activationReason;
        std::string         bindingId;
        std::string         assignmentId;
        std::int64_t        assignmentRevision = 0;
    };

    // Everything one claim callback learned, handed to finishClaim in a single call.
    struct ClaimFinish {
        enum class Transport { WITHDRAWN, ACCEPTED_202, UNCERTAIN_ANSWER, RECEIPT_EMPTY, RECEIPT_RETRY, SETTLE };

        Transport                         transport = Transport::UNCERTAIN_ANSWER;
        bool                              connected = false;
        // Set only for SETTLE.
        std::optional<RegistrationAnswer> answer;
    };

    // What finishClaim did: matched (the token matched and the marker was released) and settled (this
    // call made the operation terminal, so a requested notice may follow).
    struct FinishResult {
        bool matched = false;
        bool settled = false;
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

        // Registration operations (see NpcRegistration). Every method below takes the lock once,
        // compares exactly and changes nothing on a mismatch.
        static constexpr std::size_t MAX_ACTIVE_OPERATIONS = 64;
        static constexpr std::size_t MAX_OUTSTANDING_REQUESTS = 32;
        static constexpr int         MAX_POST_ATTEMPTS = 3;
        static constexpr int         MAX_RECEIPT_READS = 3;

        // Why claimRequest made no claim.
        enum class ClaimRefusal { NONE, NOT_DUE, OUTSTANDING_FULL, PROBE_BUSY, TOKENS_EXHAUSTED };

        // Game thread: true while another operation may be admitted (activeOperations below
        // MAX_ACTIVE_OPERATIONS). Only the game thread admits, and every other path only lowers the
        // count, so a true answer still holds at the following beginRegistration.
        bool canAdmitRegistration() const;

        // Game thread: installs argOperation (state PREPARED) and sets the agent SENT, only when the agent
        // has no operation, or a terminal one with request NONE, and admission is open. Clears the
        // deferred intents the operation carries; argPredecessorUnsettled also marks the agent. False
        // changes nothing.
        bool beginRegistration(const std::string& argRid, RegistrationOperation argOperation, bool argPredecessorUnsettled);

        // Game thread: a local mint refusal. Sets the agent REJECTED with argReason and clears both
        // deferred intents in this one lock, so the drain never selects it again for that refusal.
        bool rejectMint(const std::string& argRid, const std::string& argReason);

        // Game thread: claims argOperationId's single request. Checks request NONE, the state (PREPARED
        // for a POST; AWAIT_RESULT or UNCERTAIN for a receipt), attempts left, the global outstanding
        // cap, claimToken below UINT32_MAX, and for argProbe also that no claim is out at all. Then
        // records claimedFrom, sets the state (QUEUED for a POST) and request, counts the attempt, the
        // token and outstandingRequests, and returns a copy holding the token and body, before anything
        // is queued. argRefusal, when given, says why nothing was claimed.
        std::optional<RegistrationOperation> claimRequest(const std::string& argRid, const std::string& argOperationId,
            RegistrationOperation::Request argKind, bool argProbe, ClaimRefusal* argRefusal = nullptr);

        // Game thread: ApiClient refused the request just claimed, so no callback will ever run for it.
        // Undoes exactly that claim (same operation, same token, request still out): its attempt
        // counter, outstandingRequests and the marker. claimedFrom is restored only while the state is
        // still the claimed one, so an UNCERTAIN set meanwhile by a WebSocket failed, or a settle, is
        // kept. The token is not lowered.
        bool refuseClaim(const std::string& argRid, const std::string& argOperationId, std::uint32_t argToken);

        // API worker: the one finish of an accepted claim, called exactly once by its own callback with
        // everything the callback learned. Releases the marker, then, in the same lock, sets the link
        // pause from argFinish.connected (not for WITHDRAWN, and only while the operation's epoch is
        // current), then applies the transition unless the operation is terminal already.
        FinishResult finishClaim(const std::string& argRid, const std::string& argOperationId, std::uint32_t argToken,
            const ClaimFinish& argFinish);

        // Socket thread: a validated WebSocket "failed" for argOperationId (same ID, origin, current
        // epoch). Moves QUEUED, AWAIT_RESULT or UNCERTAIN to UNCERTAIN and sets waitPasses 0. Writes no
        // agent field and keeps the body, the request marker and every counter. False for PREPARED and
        // terminal operations.
        bool markUncertain(const std::string& argRid, const std::string& argOperationId, const ConfirmedLoadOrigin& argOrigin);

        // Socket thread (validated WebSocket result) or game thread (the drain's local UNKNOWN settles,
        // with the operation's own origin): settles argOperationId to a terminal state, only while it is
        // the agent's non-terminal operation of argOrigin and that epoch is current. Writes the operation
        // and the agent in this one lock and empties the body. Never touches the request marker, the
        // token or outstandingRequests.
        bool settleRegistration(const std::string& argRid, const std::string& argOperationId, const ConfirmedLoadOrigin& argOrigin,
            const RegistrationAnswer& argAnswer);

        // Game thread, periodic drain only: ages every AWAIT_RESULT or UNCERTAIN operation with request
        // NONE by one waitPass.
        void ageWaitingRegistrations();

        // Game thread: candidates for one drain pass, ordered by rid. Copies of agents that are UNSENT
        // without an operation, hold a non-terminal operation, or carry a deferred intent (including a
        // new manual intent on an agent REJECTED by rejectMint). The copies carry no body: claimRequest
        // returns it.
        std::vector<Agent> registrationCandidates() const;

        // Game thread: records a rename or manual intent on argRid. The previous name is the open
        // operation's frozen name, kept only from the first rename deferral. False for an unknown rid.
        bool deferIntent(const std::string& argRid, bool argRename, bool argManual);

        // Game thread: drops both deferred intents of argRid, only while its operation is still
        // argOperationId, terminal and released. False changes nothing.
        bool dropDeferredIntent(const std::string& argRid, const std::string& argOperationId);

        // Game thread (drain): true while the last matched, non-withdrawn claim callback of the current
        // epoch found the link disconnected. Only finishClaim sets it; clear() and resumeLink() reset it.
        bool isLinkPaused() const;

        // Game thread (NpcRegistration::sendUnfinished on reconnect or ready): ends the link pause.
        void resumeLink();

    private:
        AgentRegistry() = default;

        // Writes argAnswer to argAgent and its operation; the caller holds the lock and has checked them.
        void applySettle(Agent& argAgent, const RegistrationAnswer& argAnswer);

        mutable std::mutex                     mutex;
        std::unordered_map<std::string, Agent> agents;
        // Operations held here that are not terminal, and those with a request marker out.
        std::size_t                            activeOperations = 0;
        std::size_t                            outstandingRequests = 0;
        // The registration link pause. Kept under this lock so that only a callback whose claim matched
        // here, of the epoch current at that moment, can set it, and clear() resets it with the agents:
        // an old-epoch or replaced operation can never pause the next one.
        bool                                   linkPaused = false;
    };
}
