// The game side of the S37 action wire format, without the game: strict reading of the
// server's action.ready notification and of its one-use claim response, the claim and
// result request bodies, the registration body and the per-load record that stops one
// action from being claimed or run twice. It has no CommonLibSSE or game dependency, so it
// is part of chim_transport and can be checked outside Skyrim. Nothing here runs an action;
// the capabilities come only from an installed ActionSource (ActionSource.h), and none is
// installed by default.

#pragma once

#include "context.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace chim {
    // The catalogue action types the client understands. The server's names are
    // "chim:follow" and "chim:look_at"; they are stored identifiers and never change.
    enum class ActionType {
        FOLLOW,
        LOOK_AT
    };

    // chim:follow's distance parameter: the server's "near", "normal" and "far".
    enum class FollowDistance {
        NEAR_RANGE,
        NORMAL_RANGE,
        FAR_RANGE
    };

    // One action.ready notification. It names an action only; it never authorizes running it.
    struct ActionReady {
        std::string   actionId;
        std::string   instanceId;
        std::uint64_t contextRevision = 0;
        std::uint32_t loadGeneration = 0;
    };

    // The fences one claim is sent with: the notified action and the client's exact current context.
    struct ActionClaimRequest {
        std::string   actionId;
        std::string   instanceId;
        std::string   clientId;
        std::uint64_t contextRevision = 0;
        std::uint32_t loadGeneration = 0;
    };

    // The immutable request of a claimed action as typed values. A result must echo it
    // exactly, so it is rebuilt from these values rather than copied from the response.
    struct ActionRequest {
        ActionType     type = ActionType::FOLLOW;
        std::uint64_t  actorCharacterId = 0;
        std::uint64_t  targetCharacterId = 0;
        FollowDistance followDistance = FollowDistance::NORMAL_RANGE;  // chim:follow only
        std::uint32_t  lookSeconds = 0;                                // chim:look_at only, 1-10
    };

    // A successful claim: the only message that may lead to running an action. claimToken
    // is the secret a result must quote. It is never written to a log; use
    // ActionProtocol::logFields() for log lines.
    struct ActionClaim {
        std::string   actionId;
        std::string   instanceId;
        std::string   clientId;
        std::uint64_t contextRevision = 0;
        std::uint32_t loadGeneration = 0;
        ActionRequest request;
        std::uint32_t actorRid = 0;
        std::uint32_t targetRid = 0;
        // Milliseconds from the claim until the server's result deadline, measured on the
        // server's own clock (result_by minus claimed_at), so local and server clock offsets
        // do not matter. The server sets claimed_at while it handles the claim, after the
        // client sent it, so the caller adds the budget to its steady clock read immediately
        // BEFORE sending the claim, never to the time the response arrived (that could be up
        // to one claim round trip too late). The caller then subtracts the time it reserves for
        // the result POST to get the latest moment an action may start, and drops the action
        // unrun and unreported if that moment has passed when the response arrives.
        std::int64_t  resultBudgetMs = 0;
        std::string   claimToken;
    };

    // How a claim response was read.
    enum class ClaimStatus {
        CLAIMED,  // a valid 200 for exactly this claim; claim holds the action
        REFUSED,  // the server refused the claim; errorCode holds its allowlisted error
        INVALID   // the response is malformed or does not match the claim; errorCode says why
    };

    // The reading of one claim response. Only CLAIMED may lead to running the action. A
    // refused or invalid claim must never be retried: a second claim can never succeed, and
    // the server ends a claimed action it never hears about as outcome_unknown.
    struct ClaimResponse {
        ClaimStatus status = ClaimStatus::INVALID;
        std::string errorCode;
        ActionClaim claim;
    };

    // What the client's command did, as it will be reported. A completed outcome may carry
    // a message; a failed one must carry an upper snake case code and a message.
    struct ActionOutcome {
        bool        completed = false;
        std::string code;
        std::string message;
    };

    // The serialized result body, or an error code when the outcome cannot be reported as given.
    struct ResultBody {
        std::string body;
        std::string errorCode;  // empty when body is valid
    };

    // One NPC an action adapter can act on, copied from the game as plain values: its runtime
    // form ID and the stable provenance of its placed reference (defining plugin file name and
    // plugin-local form ID). Each binding is checked on its own before it is registered.
    struct ActionBinding {
        std::uint32_t rid = 0;
        std::string   plugin;
        std::uint32_t localFormId = 0;
    };

    // A binding the server confirmed at registration: the character ID it resolved the
    // binding's provenance to, and the binding exactly as this client sent it.
    struct RegisteredBinding {
        std::uint64_t characterId = 0;
        ActionBinding binding;
    };

    // One registration for an exact context, built from the adapter's values. Bindings and
    // capabilities that would be refused are left out one by one with a reason, so one bad
    // NPC does not cost the whole context its registration.
    struct Registration {
        std::string                body;          // empty when there is nothing to register
        std::vector<std::string>   capabilities;  // known, distinct and sorted
        std::vector<ActionBinding> bindings;      // the bindings in body, in the same order
        std::vector<std::string>   dropped;       // "<rid or name> reason", at most MAX_DROPPED_REPORTED
        std::size_t                droppedCount = 0;
    };

    // How a registration response was read. bindings is filled only when accepted.
    struct RegistrationResponse {
        bool                           accepted = false;
        bool                           duplicate = false;
        std::string                    errorCode;  // allowlisted server error or a local reason when not accepted
        std::vector<RegisteredBinding> bindings;   // one per binding sent, each with a distinct character ID
    };

    // Reads and builds S37 action messages. Holds no state; every method is pure and may be
    // called from any thread.
    class ActionProtocol {
    public:
        // The server's result deadline after dispatch (ActionsManager::RESULT_TTL_SECONDS);
        // a claim promising more time than this is refused as malformed.
        static constexpr std::int64_t RESULT_TTL_MS = 60000;
        // The server's result messages are 1-256 characters.
        static constexpr std::size_t MAX_MESSAGE_CHARS = 256;
        // JavaScript-safe integer bound used by the server for revisions and IDs.
        static constexpr std::uint64_t MAX_SAFE_INTEGER = 9007199254740991ULL;
        // The server's action schema in a claimed action record.
        static constexpr const char* ACTION_SCHEMA = "chim.action/2";
        // The fixed result route.
        static constexpr const char* RESULT_PATH = "/api/v1/game/actions/results";
        // The fixed registration route.
        static constexpr const char* REGISTER_PATH = "/api/v1/game/actions/register";
        // The server's limit on runtime bindings in one registration.
        static constexpr std::size_t MAX_BINDINGS = 32;
        // Adapter bindings examined for one registration; any beyond this are left out unread.
        static constexpr std::size_t MAX_BINDING_CANDIDATES = 64;
        // Dropped bindings or capabilities named individually in Registration::dropped.
        static constexpr std::size_t MAX_DROPPED_REPORTED = 8;

        // Builds the registration body for exactly argContext from an adapter's capabilities
        // and bindings. Only catalogue capabilities are kept. A binding is left out, with its
        // reason, when it is the player, a dynamic or malformed reference, has a plugin name
        // or plugin-local ID the server would refuse, or shares its rid or its provenance with
        // another binding (all of those are left out). At most MAX_BINDINGS are kept, in the
        // adapter's order. body is empty when no capability or no binding remains, because
        // such a registration could never let the server accept an action.
        static Registration buildRegistration(const ContextSnapshot& argContext, const std::vector<std::string>& argCapabilities,
            const std::vector<ActionBinding>& argBindings);

        // Reads a registration response: a 201 that registered or a 200 duplicate. Its
        // bindings must be exactly {character_id, rid}, one per binding in argSent: every
        // sent rid exactly once, no other rid, and a distinct character ID each. Any other
        // answer is not accepted, so no action is claimed against an unconfirmed mapping.
        static RegistrationResponse parseRegistrationResponse(int argHttpStatus, const std::string& argBody, const std::vector<ActionBinding>& argSent);

        // Checks a claim's actor and target against the bindings the server confirmed for the
        // context the claim was sent in: each claimed character ID must be registered, and to
        // exactly the claimed rid. Fills argActor and argTarget with the registered bindings
        // and returns an empty string, or the reason the claim does not match.
        static std::string matchClaimBindings(const ActionClaim& argClaim, const std::vector<RegisteredBinding>& argRegistered,
            ActionBinding& argActor, ActionBinding& argTarget);

        // True when a result response is a 200 that accepted this action with this status.
        static bool resultAcknowledged(int argHttpStatus, const std::string& argBody, const std::string& argActionId, bool argCompleted);

        // The server error code of a refused result, if allowlisted, else "unexpected_refusal".
        static std::string resultRefusal(const std::string& argBody);

        // Reads the "data" object of an action.ready notification. It must be exactly
        // {event, probe_id, action_id, game_instance_id, context_revision, load_generation}
        // with event "action.ready", probe_id equal to action_id, a valid action_id that is not
        // a reserved route word, a 32 hex instance ID and in-range fences. Returns an empty
        // string and fills argOut when valid, otherwise the reason it was refused.
        static std::string parseReady(const std::string& argDataJson, ActionReady& argOut);

        // Checks a parsed notification against the local context before any claim: same game
        // instance, connected, ready, exactly the current context revision and load
        // generation. Returns an empty string, or the reason the notification is stale.
        static std::string checkReadyContext(const ActionReady& argReady, const ContextSnapshot& argContext);

        // The claim fences for a notification that passed checkReadyContext().
        static ActionClaimRequest makeClaimRequest(const ActionReady& argReady, const ContextSnapshot& argContext);

        // The claim route for one action ID, which the caller has already validated.
        static std::string claimPath(const std::string& argActionId);

        // The claim body: exactly {game_instance_id, client_id, context_revision, load_generation}.
        static std::string claimBody(const ActionClaimRequest& argRequest);

        // Reads the HTTP status and body of one claim response against the claim that was
        // sent. A 200 must be exactly the server's {claimed, claim_token, execute, action}
        // shape for this action, client, revision and load, with a known type, typed
        // parameters, two distinct non-player NPC rids, two distinct character IDs, a
        // dispatched and claimed record and a result deadline within RESULT_TTL_MS.
        static ClaimResponse parseClaimResponse(int argHttpStatus, const std::string& argBody, const ActionClaimRequest& argRequest);

        // Builds the one result body for a claimed action, with the exact request echo.
        // Refuses an outcome the server would refuse: a failed outcome without a valid code
        // or message, or a message that is not 1-256 characters without control characters.
        static ResultBody buildResultBody(const ActionClaim& argClaim, const ActionOutcome& argOutcome);

        // The server's name for an action type, for example "chim:follow".
        static const char* typeName(ActionType argType);

        // The catalogue capability that lets the server send an action type, for example
        // "action.follow.v1".
        static const char* capabilityName(ActionType argType);

        // Log fields for a claimed action. Never includes the claim token.
        static std::string logFields(const ActionClaim& argClaim);
    };

    // What ActionLedger decided about a notification. (Not DUPLICATE: a full <windows.h>
    // defines that name as a NetBIOS macro, and plugin sources include it.)
    enum class LedgerAdmission {
        ADMITTED,      // new for this load; the caller may claim it once
        ALREADY_SEEN,  // already seen in this load; never claimed again
        WRONG_LOAD,    // the notification names another load generation than the ledger's
        SATURATED      // the ledger is full of actions that may still be live; refused, never evicted
    };

    // The per-load record of every action this client has seen, so a repeated notification
    // or claim never runs a command twice. It is bounded to MAX_TRACKED actions. An entry is
    // reused only when it is not being claimed or run and its retention, which outlasts the
    // server's result deadline, has passed; the server then refuses any claim for it, so no
    // reuse can let live work be claimed or run again. A claim in flight or a running action
    // is never removed: when nothing can be reused, new actions are refused. A new load starts
    // an empty ledger, because the server ends every claimed action of an older load as
    // outcome_unknown and refuses its claims and results.
    //
    // Not synchronized: one thread (the request worker) owns it. Times come from the caller's
    // steady clock so the rules can be checked without waiting.
    class ActionLedger {
    public:
        // Most actions recorded for one load.
        static constexpr std::size_t MAX_TRACKED = 64;
        // How long an unclaimed notification is kept. The server ends an unclaimed dispatched
        // action RESULT_TTL_MS after dispatch, and the notification arrives after dispatch.
        static constexpr std::chrono::milliseconds UNCLAIMED_RETENTION{ ActionProtocol::RESULT_TTL_MS + 5000 };
        // Extra time an entry is kept after its local result deadline, against relay and timing slack.
        static constexpr std::chrono::milliseconds DEADLINE_MARGIN{ 5000 };

        // Moves the ledger to a load generation. A newer generation clears every entry; the
        // same one changes nothing. Returns false, keeping the ledger unchanged, when the
        // generation went backwards, so older work cannot be readmitted.
        bool syncLoad(std::uint32_t argLoadGeneration);

        // Records a notification for the ledger's load, refusing duplicates, other loads and
        // a full ledger. An admitted entry waits for beginClaim().
        LedgerAdmission admit(const ActionReady& argReady, std::chrono::steady_clock::time_point argNow);

        // Marks an admitted action as being claimed. True only once per action; false for an
        // unknown action or one already claimed, running or finished.
        bool beginClaim(const std::string& argActionId);

        // Marks a claimed action as running, with the local deadline derived from its result
        // budget. True only for an action between beginClaim() and its first claim response.
        bool recordClaimed(const std::string& argActionId, std::chrono::steady_clock::time_point argLocalDeadline);

        // Ends an action's local life: claim refused, lost or invalid, or its result reported
        // or abandoned. It stays recorded until its retention passes, so it is never readmitted.
        void finish(const std::string& argActionId, std::chrono::steady_clock::time_point argNow);

        // Number of recorded actions, for diagnostics.
        [[nodiscard]] std::size_t size() const { return memberEntries.size(); }

    private:
        enum class EntryState {
            ADMITTED,
            CLAIMING,
            RUNNING,
            FINISHED
        };

        struct Entry {
            EntryState                            state = EntryState::ADMITTED;
            std::chrono::steady_clock::time_point keepUntil{};
        };

        // Removes admitted or finished entries whose retention has passed; true when one was removed.
        bool reclaimExpired(std::chrono::steady_clock::time_point argNow);

        std::unordered_map<std::string, Entry> memberEntries;
        std::uint32_t                          memberLoadGeneration = 0;
        bool                                   memberHasLoad = false;
    };
}
