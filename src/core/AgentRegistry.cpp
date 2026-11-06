// AgentRegistry implementation. See AgentRegistry.h.

#include "core/AgentRegistry.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace chim {
    namespace {
        using OperationState = RegistrationOperation::State;
        using Request = RegistrationOperation::Request;

        // True when argAgent's registration may still change on the server: an open or UNKNOWN
        // operation, or an agent SENT without a settled operation.
        bool isUnsettled(const Agent& argAgent) {
            if (!argAgent.registration) {
                return argAgent.state == Agent::State::SENT;
            }
            return !argAgent.registration->isTerminal() || argAgent.registration->state == OperationState::UNKNOWN;
        }
    }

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
        // The old actor's operation leaves the registry: its counts go with it, and any request it still
        // has out becomes an orphan whose callback matches nothing. Its registration may still commit
        // after the new actor's, which the new agent remembers for the rest of the load.
        const auto& old = found->second;
        const bool  predecessorUnsettled = old.predecessorUnsettled || isUnsettled(old);
        if (old.registration && !old.registration->isTerminal()) {
            --activeOperations;
        }
        if (old.registration && old.registration->request != Request::NONE) {
            --outstandingRequests;
        }
        found->second = argAgent;
        found->second.registration.reset();
        found->second.deferredRename = false;
        found->second.deferredPreviousName.clear();
        found->second.deferredManual = false;
        found->second.predecessorUnsettled = predecessorUnsettled;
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
        activeOperations = 0;
        outstandingRequests = 0;
        linkPaused = false;
    }

    bool AgentRegistry::canAdmitRegistration() const {
        std::lock_guard lock(mutex);
        return activeOperations < MAX_ACTIVE_OPERATIONS;
    }

    bool AgentRegistry::beginRegistration(const std::string& argRid, RegistrationOperation argOperation, bool argPredecessorUnsettled) {
        // A previous operation still holding its marker blocks the next one, so a follow-up never
        // orphans a request of the same agent.
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end() || activeOperations >= MAX_ACTIVE_OPERATIONS) {
            return false;
        }
        auto& agent = found->second;
        if (agent.registration && (!agent.registration->isTerminal() || agent.registration->request != Request::NONE)) {
            return false;
        }
        argOperation.state = OperationState::PREPARED;
        argOperation.request = Request::NONE;
        agent.registration = std::move(argOperation);
        agent.state = Agent::State::SENT;
        agent.deferredRename = false;
        agent.deferredPreviousName.clear();
        agent.deferredManual = false;
        agent.predecessorUnsettled = agent.predecessorUnsettled || argPredecessorUnsettled;
        ++activeOperations;
        return true;
    }

    bool AgentRegistry::rejectMint(const std::string& argRid, const std::string& argReason) {
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end()) {
            return false;
        }
        auto& agent = found->second;
        agent.state = Agent::State::REJECTED;
        agent.reason = argReason;
        agent.deferredRename = false;
        agent.deferredPreviousName.clear();
        agent.deferredManual = false;
        return true;
    }

    std::optional<RegistrationOperation> AgentRegistry::claimRequest(const std::string& argRid, const std::string& argOperationId,
        RegistrationOperation::Request argKind, bool argProbe, ClaimRefusal* argRefusal) {
        // The claim is complete before ApiClient sees the request, so a callback that runs before
        // post() returns already finds its token.
        std::lock_guard lock(mutex);
        const auto refuse = [argRefusal](ClaimRefusal argWhy) -> std::optional<RegistrationOperation> {
            if (argRefusal) {
                *argRefusal = argWhy;
            }
            return std::nullopt;
        };
        const auto found = agents.find(argRid);
        if (found == agents.end() || !found->second.registration || found->second.registration->operationId != argOperationId) {
            return refuse(ClaimRefusal::NOT_DUE);
        }
        auto& operation = *found->second.registration;
        const bool post = argKind == Request::POST;
        const bool stateFits = post ? operation.state == OperationState::PREPARED
                                    : argKind == Request::RECEIPT &&
                                          (operation.state == OperationState::AWAIT_RESULT || operation.state == OperationState::UNCERTAIN);
        const bool attemptsLeft = post ? operation.postAttempts < MAX_POST_ATTEMPTS : operation.receiptReads < MAX_RECEIPT_READS;
        if (operation.request != Request::NONE || !stateFits || !attemptsLeft) {
            return refuse(ClaimRefusal::NOT_DUE);
        }
        if (operation.claimToken == std::numeric_limits<std::uint32_t>::max()) {
            return refuse(ClaimRefusal::TOKENS_EXHAUSTED);
        }
        if (outstandingRequests >= MAX_OUTSTANDING_REQUESTS) {
            return refuse(ClaimRefusal::OUTSTANDING_FULL);
        }
        if (argProbe && outstandingRequests != 0) {
            return refuse(ClaimRefusal::PROBE_BUSY);
        }
        operation.claimedFrom = operation.state;
        if (post) {
            operation.state = OperationState::QUEUED;
            ++operation.postAttempts;
        } else {
            ++operation.receiptReads;
        }
        operation.request = argKind;
        ++operation.claimToken;
        ++outstandingRequests;
        if (argRefusal) {
            *argRefusal = ClaimRefusal::NONE;
        }
        return operation;
    }

    bool AgentRegistry::refuseClaim(const std::string& argRid, const std::string& argOperationId, std::uint32_t argToken) {
        // Only a claim the queue positively never accepted is undone; uncertainty that arrived since
        // the claim, and any settle, are kept.
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end() || !found->second.registration) {
            return false;
        }
        auto& operation = *found->second.registration;
        if (operation.operationId != argOperationId || operation.request == Request::NONE || operation.claimToken != argToken) {
            return false;
        }
        const bool post = operation.request == Request::POST;
        if (post) {
            --operation.postAttempts;
        } else {
            --operation.receiptReads;
        }
        operation.request = Request::NONE;
        --outstandingRequests;
        const auto claimedState = post ? OperationState::QUEUED : operation.claimedFrom;
        if (!operation.isTerminal() && operation.state == claimedState) {
            operation.state = operation.claimedFrom;
        }
        return true;
    }

    FinishResult AgentRegistry::finishClaim(const std::string& argRid, const std::string& argOperationId, std::uint32_t argToken,
        const ClaimFinish& argFinish) {
        // The marker is released first and always, so no later claim can see it held; a terminal
        // operation is never downgraded or settled twice.
        using Transport = ClaimFinish::Transport;
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end() || !found->second.registration) {
            return {};
        }
        auto& agent = found->second;
        auto& operation = *agent.registration;
        if (operation.operationId != argOperationId || operation.request == Request::NONE || operation.claimToken != argToken) {
            return {};
        }
        const bool post = operation.request == Request::POST;
        operation.request = Request::NONE;
        --outstandingRequests;
        if (argFinish.transport != Transport::WITHDRAWN && LoadEpoch::current() == operation.origin.localEpoch) {
            linkPaused = !argFinish.connected;
        }
        FinishResult result{true, false};
        if (operation.isTerminal()) {
            return result;
        }
        switch (argFinish.transport) {
            case Transport::WITHDRAWN:
                if (post && operation.state == OperationState::QUEUED) {
                    operation.state = OperationState::PREPARED;
                } else if (!post) {
                    operation.waitPasses = 0;
                }
                break;
            case Transport::ACCEPTED_202:
                if (post && operation.state == OperationState::QUEUED) {
                    operation.state = OperationState::AWAIT_RESULT;
                    operation.waitPasses = 0;
                }
                break;
            case Transport::UNCERTAIN_ANSWER:
            case Transport::RECEIPT_RETRY:
                operation.state = OperationState::UNCERTAIN;
                operation.waitPasses = 0;
                break;
            case Transport::RECEIPT_EMPTY:
                operation.state = OperationState::PREPARED;
                operation.waitPasses = 0;
                break;
            case Transport::SETTLE:
                if (argFinish.answer && LoadEpoch::current() == operation.origin.localEpoch) {
                    applySettle(agent, *argFinish.answer);
                    result.settled = true;
                } else if (post) {
                    operation.state = OperationState::UNCERTAIN;
                    operation.waitPasses = 0;
                }
                break;
        }
        return result;
    }

    bool AgentRegistry::markUncertain(const std::string& argRid, const std::string& argOperationId, const ConfirmedLoadOrigin& argOrigin) {
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end() || !found->second.registration) {
            return false;
        }
        auto& operation = *found->second.registration;
        if (operation.operationId != argOperationId || !(operation.origin == argOrigin) || LoadEpoch::current() != argOrigin.localEpoch ||
            operation.state == OperationState::PREPARED || operation.isTerminal()) {
            return false;
        }
        operation.state = OperationState::UNCERTAIN;
        operation.waitPasses = 0;
        return true;
    }

    bool AgentRegistry::settleRegistration(const std::string& argRid, const std::string& argOperationId, const ConfirmedLoadOrigin& argOrigin,
        const RegistrationAnswer& argAnswer) {
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end() || !found->second.registration) {
            return false;
        }
        const auto& operation = *found->second.registration;
        if (operation.operationId != argOperationId || !(operation.origin == argOrigin) || LoadEpoch::current() != argOrigin.localEpoch ||
            operation.isTerminal() || argAnswer.state < OperationState::MANAGED) {
            return false;
        }
        applySettle(found->second, argAnswer);
        return true;
    }

    void AgentRegistry::applySettle(Agent& argAgent, const RegistrationAnswer& argAnswer) {
        // A follow-up of an agent managed earlier this load that ends UNKNOWN or CONFLICT keeps a plugin
        // actor's character for protocol 1 gameplay, decided here under the lock from the agent as it is
        // now. The operation itself stays terminal without a binding.
        auto& operation = *argAgent.registration;
        operation.state = argAnswer.state;
        operation.bodyText.clear();
        operation.bodyText.shrink_to_fit();
        --activeOperations;
        if (argAnswer.state == OperationState::MANAGED) {
            operation.bindingId = argAnswer.bindingId;
            operation.assignmentId = argAnswer.assignmentId;
            operation.assignmentRevision = argAnswer.assignmentRevision;
            operation.characterId = argAnswer.characterId;
        }
        const bool unsettledEnd = argAnswer.state == OperationState::UNKNOWN || argAnswer.state == OperationState::CONFLICT;
        if (unsettledEnd && argAgent.characterId > 0 && !argAgent.rid.starts_with("FF")) {
            argAgent.state = Agent::State::MANAGED;
            return;
        }
        argAgent.state = argAnswer.agentState;
        // A runtime rid renamed may be another actor on the server, so its old character is not borrowed.
        argAgent.reason = unsettledEnd && argAgent.characterId > 0 ? std::string("registration_unknown") : argAnswer.reason;
        if (argAnswer.agentState == Agent::State::MANAGED) {
            argAgent.characterId = argAnswer.characterId;
            argAgent.managedBy = argAnswer.managedBy;
        } else {
            argAgent.characterId = 0;
            argAgent.managedBy.clear();
        }
        if (argAnswer.active) {
            argAgent.active = *argAnswer.active;
            argAgent.activationReason = argAnswer.activationReason;
        }
    }

    void AgentRegistry::ageWaitingRegistrations() {
        std::lock_guard lock(mutex);
        for (auto& [rid, agent] : agents) {
            auto& operation = agent.registration;
            if (operation && operation->request == Request::NONE &&
                (operation->state == OperationState::AWAIT_RESULT || operation->state == OperationState::UNCERTAIN) &&
                operation->waitPasses < std::numeric_limits<int>::max()) {
                ++operation->waitPasses;
            }
        }
    }

    std::vector<Agent> AgentRegistry::registrationCandidates() const {
        // Bodies stay in the registry: a pass copies metadata only.
        std::vector<Agent> result;
        {
            std::lock_guard lock(mutex);
            for (const auto& [rid, agent] : agents) {
                const auto& operation = agent.registration;
                const bool  intent = agent.deferredRename || agent.deferredManual;
                const bool  candidate = operation ? !operation->isTerminal() || intent
                                                  : agent.state == Agent::State::UNSENT || (agent.state == Agent::State::REJECTED && agent.deferredManual);
                if (!candidate) {
                    continue;
                }
                Agent copy;
                copy.rid = agent.rid;
                copy.name = agent.name;
                copy.state = agent.state;
                copy.characterId = agent.characterId;
                copy.deferredRename = agent.deferredRename;
                copy.deferredManual = agent.deferredManual;
                copy.predecessorUnsettled = agent.predecessorUnsettled;
                if (operation) {
                    copy.registration.emplace();
                    auto& meta = *copy.registration;
                    meta.operationId = operation->operationId;
                    meta.origin = operation->origin;
                    meta.name = operation->name;
                    meta.notifyPlayer = operation->notifyPlayer;
                    meta.state = operation->state;
                    meta.request = operation->request;
                    meta.claimToken = operation->claimToken;
                    meta.postAttempts = operation->postAttempts;
                    meta.receiptReads = operation->receiptReads;
                    meta.waitPasses = operation->waitPasses;
                }
                result.push_back(std::move(copy));
            }
        }
        std::sort(result.begin(), result.end(), [](const Agent& argLeft, const Agent& argRight) { return argLeft.rid < argRight.rid; });
        return result;
    }

    bool AgentRegistry::deferIntent(const std::string& argRid, bool argRename, bool argManual) {
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end()) {
            return false;
        }
        auto& agent = found->second;
        if (argRename && !agent.deferredRename) {
            agent.deferredRename = true;
            agent.deferredPreviousName = agent.registration ? agent.registration->name : std::string();
        }
        agent.deferredManual = agent.deferredManual || argManual;
        return true;
    }

    bool AgentRegistry::dropDeferredIntent(const std::string& argRid, const std::string& argOperationId) {
        std::lock_guard lock(mutex);
        const auto found = agents.find(argRid);
        if (found == agents.end() || !found->second.registration) {
            return false;
        }
        auto& agent = found->second;
        if (agent.registration->operationId != argOperationId || !agent.registration->isTerminal() ||
            agent.registration->request != Request::NONE) {
            return false;
        }
        agent.deferredRename = false;
        agent.deferredPreviousName.clear();
        agent.deferredManual = false;
        return true;
    }

    bool AgentRegistry::isLinkPaused() const {
        std::lock_guard lock(mutex);
        return linkPaused;
    }

    void AgentRegistry::resumeLink() {
        std::lock_guard lock(mutex);
        linkPaused = false;
    }
}
