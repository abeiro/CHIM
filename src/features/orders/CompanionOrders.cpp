// Companion orders. See CompanionOrders.h.

#include "features/orders/CompanionOrders.h"

#include "core/AgentRegistry.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/references/ReferenceResolver.h"
#include "features/speech/SpeakerManager.h"
#include "skyrim/ActorCondition.h"

namespace chim {
    namespace {
        // The verb of a dialogue.result order, or nothing for any other value or type.
        std::optional<CompanionOrderCommand::Verb> verbOf(const nlohmann::json& argOrder) {
            const auto value = argOrder.find("verb");
            if (value == argOrder.end() || !value->is_string()) {
                return std::nullopt;
            }
            const auto& verb = value->get_ref<const std::string&>();
            if (verb == "follow") {
                return CompanionOrderCommand::Verb::FOLLOW;
            }
            if (verb == "wait") {
                return CompanionOrderCommand::Verb::WAIT;
            }
            if (verb == "release") {
                return CompanionOrderCommand::Verb::RELEASE;
            }
            return std::nullopt;
        }

        // True when argObject[argKey] is a string equal to argExpected.
        bool hasText(const nlohmann::json& argObject, const char* argKey, const std::string& argExpected) {
            const auto value = argObject.find(argKey);
            return value != argObject.end() && value->is_string() && value->get_ref<const std::string&>() == argExpected;
        }

        // True when argObject[argKey] is an integer equal to argExpected.
        bool hasInteger(const nlohmann::json& argObject, const char* argKey, std::int64_t argExpected) {
            const auto value = argObject.find(argKey);
            return value != argObject.end() && value->is_number_integer() && value->get<std::int64_t>() == argExpected;
        }

        // The verb's name for the log.
        const char* nameOf(CompanionOrderCommand::Verb argVerb) {
            switch (argVerb) {
                case CompanionOrderCommand::Verb::FOLLOW:
                    return "follow";
                case CompanionOrderCommand::Verb::WAIT:
                    return "wait";
                default:
                    return "release";
            }
        }

        // The loaded actor argHandle names, only while it is still argFormId.
        RE::Actor* resolve(const RE::ObjectRefHandle& argHandle, RE::FormID argFormId) {
            const auto reference = argHandle.get();
            auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
            if (!actor || actor->GetFormID() != argFormId || RE::TESForm::LookupByID<RE::Actor>(argFormId) != actor) {
                return nullptr;
            }
            return actor;
        }
    }

    CompanionOrders& CompanionOrders::get() {
        // One instance for the process, created on first use.
        static CompanionOrders instance;
        return instance;
    }

    bool CompanionOrders::install() {
        // Qualification reads the executable once, here, never on a player update.
        return orderQuest.qualify();
    }

    bool CompanionOrders::offer(RE::Actor& argListener, const LoadSession& argSession, const std::string& argChainId) {
        // Every new line closes the earlier offer and drops an order not yet applied. The ticket must
        // still be current when the offer is published, so a cancellation in between wins.
        std::uint64_t ticket = 0;
        {
            std::lock_guard lock(mutex);
            openOffer.reset();
            queued.reset();
            commandQueued = false;
            ticket = ++fence;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!available.load() || !ActorCondition::onMainThread() || !player || !LoadEpoch::matches(argSession) || loading.load() ||
            replaced.load() || retained.load() || cleanup || blocked || transition || !orderQuest.ensureRunning() ||
            player->GetPosition().GetDistance(argListener.GetPosition()) > DialogueRequests::MAX_LISTENER_DISTANCE) {
            return false;
        }
        // The order quest serves one NPC: another NPC is offered nothing while one holds an order.
        const RE::ObjectRefHandle handle(static_cast<RE::TESObjectREFR*>(&argListener));
        const bool owner = active && active->actor == handle && active->formId == argListener.GetFormID();
        if ((active && !owner) || (!active && !orderQuest.isClean()) || !orderQuest.isEligible(argListener, owner)) {
            return false;
        }
        const auto rid = ReferenceResolver::toRid(argListener.GetFormID());
        const auto agent = AgentRegistry::get().find(rid);
        if (!agent || agent->state != Agent::State::MANAGED || agent->sessionId != argSession.sessionId || agent->characterId <= 0) {
            return false;
        }
        std::lock_guard lock(mutex);
        if (fence.load() != ticket || !LoadEpoch::matches(argSession)) {
            return false;
        }
        openOffer = Offer{argChainId, argSession, handle, argListener.GetFormID(), rid, agent->characterId, Clock::now() + OFFER_LIFETIME};
        return true;
    }

    void CompanionOrders::withdrawOffer(const std::string& argChainId) {
        // Only the offer of that line; a newer line already replaced an older one.
        std::lock_guard lock(mutex);
        if (openOffer && openOffer->chainId == argChainId) {
            openOffer.reset();
        }
    }

    std::optional<CompanionOrderCommand> CompanionOrders::takeReplyOrder(const nlohmann::json& argResult, const SpeechLine& argLine,
        const std::string& argSessionId) {
        // Every field must name the offered line, NPC, character and session, with its JSON type; the
        // verb is the only thing the server chooses. A reply of the offered line closes the offer even
        // when it fails, so an order is taken at most once; a reply of another line leaves it open.
        const auto order = argResult.find(RESULT_FIELD);
        if (order == argResult.end()) {
            return std::nullopt;
        }
        std::lock_guard lock(mutex);
        if (!openOffer || !order->is_object() || argLine.chainId != openOffer->chainId || !hasText(*order, "chain_id", openOffer->chainId)) {
            spdlog::info("companion_order_rejected reason=no_matching_offer chain_id={}", argLine.chainId);
            return std::nullopt;
        }
        const auto offered = std::move(*openOffer);
        openOffer.reset();
        const auto verb = verbOf(*order);
        // Every NPC reply line carries its segment; the order belongs to the first one only.
        const auto segment = argResult.find("segment");
        const bool firstSegment = segment != argResult.end() && segment->is_object() && hasInteger(*segment, "index", 0);
        if (!verb || !firstSegment || !hasText(*order, "owner_rid", offered.rid) || ReferenceResolver::toRid(argLine.speakerId) != offered.rid ||
            argLine.speakerId != offered.formId || !hasInteger(*order, "character_id", offered.characterId) ||
            !hasInteger(argResult, "speaker_character_id", offered.characterId) || argSessionId != offered.session.sessionId ||
            !LoadEpoch::matches(offered.session) || Clock::now() >= offered.expires) {
            spdlog::info("companion_order_rejected reason=binding_mismatch chain_id={}", argLine.chainId);
            return std::nullopt;
        }
        return CompanionOrderCommand{*verb, offered.session, offered.actor, offered.formId, offered.chainId, argLine.requestId, fence.load()};
    }

    std::optional<CompanionOrderCommand> CompanionOrders::takeActionOrder(const nlohmann::json& argResult, const std::string& argChainId,
        const std::string& argRequestId, const std::string& argSessionId) {
        // The same binding as takeReplyOrder(), with the message's owner_rid and character_id in place of
        // the reply line's speaker; there are no segments, the message carries one action.
        const auto order = argResult.find(RESULT_FIELD);
        if (order == argResult.end()) {
            return std::nullopt;
        }
        std::lock_guard lock(mutex);
        if (!openOffer || !order->is_object() || argChainId != openOffer->chainId || !hasText(*order, "chain_id", openOffer->chainId)) {
            spdlog::info("companion_order_rejected reason=no_matching_offer chain_id={}", argChainId);
            return std::nullopt;
        }
        const auto offered = std::move(*openOffer);
        openOffer.reset();
        const auto verb = verbOf(*order);
        if (!verb || !hasText(*order, "owner_rid", offered.rid) || !hasText(argResult, "owner_rid", offered.rid) ||
            !hasInteger(*order, "character_id", offered.characterId) || !hasInteger(argResult, "character_id", offered.characterId) ||
            argSessionId != offered.session.sessionId || !LoadEpoch::matches(offered.session) || Clock::now() >= offered.expires) {
            spdlog::info("companion_order_rejected reason=binding_mismatch chain_id={}", argChainId);
            return std::nullopt;
        }
        return CompanionOrderCommand{*verb, offered.session, offered.actor, offered.formId, offered.chainId, argRequestId, fence.load()};
    }

    void CompanionOrders::queue(CompanionOrderCommand argCommand) {
        // A cancellation since the order was taken already dropped it.
        std::lock_guard lock(mutex);
        if (argCommand.fence != fence.load()) {
            spdlog::info("companion_order_rejected reason=cancelled chain_id={}", argCommand.chainId);
            return;
        }
        spdlog::info("companion_order_taken verb={} chain_id={} request_id={}", nameOf(argCommand.verb), argCommand.chainId, argCommand.requestId);
        queued = std::move(argCommand);
        commandQueued = true;
    }

    void CompanionOrders::cancelPending(const char* argReason) {
        // Raising the fence also refuses an order taken earlier but not yet queued or applied.
        std::lock_guard lock(mutex);
        if (openOffer || queued) {
            spdlog::info("companion_order_cancelled reason={}", argReason);
        }
        openOffer.reset();
        queued.reset();
        commandQueued = false;
        ++fence;
    }

    void CompanionOrders::onDisconnected() {
        // The player can no longer end the order by voice, so the order applied until now ends.
        cancelPending("disconnect");
        disconnectRelease = appliedGeneration.load();
    }

    void CompanionOrders::onGameEnding() {
        // Only fences change here; the game thread keeps the ledger until it knows whether the world
        // was replaced or kept.
        cancelPending("game_ending");
        loading = true;
    }

    void CompanionOrders::onGameStarted(bool argReplaced) {
        // The flag is set before loading ends, so the player update never sees neither.
        (argReplaced ? replaced : retained) = true;
        loading = false;
        // On the game thread the saved or kept mode is turned off at once, also on an unqualified runtime.
        if (ActorCondition::onMainThread()) {
            orderQuest.disableMode();
        }
    }

    void CompanionOrders::onPlayerUpdate(RE::PlayerCharacter& argPlayer) {
        // Idle cost: a few atomic reads. Game work happens only for a world change, a queued order, an
        // active order or a cleanup, and never while a load is under way.
        if (!available.load() || loading.load()) {
            return;
        }
        if (replaced.exchange(false)) {
            // A new world: nothing of the old one is kept, and the saved aliases are scrubbed first.
            retained = false;
            orderQuest.disableMode();
            orderQuest.onWorldReplaced();
            active.reset();
            transition.reset();
            appliedGeneration = 0;
            disconnectRelease = 0;
            blocked = false;
            cleanup = true;
            nextCheck = Clock::now();
        } else if (retained.exchange(false)) {
            // A failed load kept this world: its order ends and the ledger is cleaned up as usual. A
            // release that already failed is not tried again.
            transition.reset();
            if (blocked) {
                orderQuest.disableMode();
            } else {
                quarantine("load_failed");
            }
            nextCheck = Clock::now();
        }
        if (commandQueued.load()) {
            std::optional<CompanionOrderCommand> command;
            {
                std::lock_guard lock(mutex);
                command = std::move(queued);
                queued.reset();
                commandQueued = false;
            }
            if (command) {
                apply(*command, argPlayer);
            }
        }
        if (!active && !cleanup) {
            return;
        }
        const auto now = Clock::now();
        if (now < nextCheck) {
            return;
        }
        nextCheck = now + SUPERVISE_INTERVAL;
        supervise(argPlayer);
    }

    void CompanionOrders::apply(const CompanionOrderCommand& argCommand, RE::PlayerCharacter& argPlayer) {
        // Everything is checked again here, on the game thread, right before the aliases change.
        const auto verb = nameOf(argCommand.verb);
        auto* actor = resolve(argCommand.actor, argCommand.formId);
        const char* refusal = nullptr;
        if (argCommand.fence != fence.load() || !LoadEpoch::matches(argCommand.session)) {
            refusal = "stale";
        } else if (cleanup || blocked || transition) {
            refusal = "cleanup_pending";
        } else if (!actor || argPlayer.GetPosition().GetDistance(actor->GetPosition()) > DialogueRequests::MAX_LISTENER_DISTANCE) {
            refusal = "actor_unavailable";
        } else if (active && (active->actor != argCommand.actor || active->formId != argCommand.formId)) {
            refusal = "another_actor_holds_order";
        } else if (argCommand.verb != CompanionOrderCommand::Verb::RELEASE && !orderQuest.isEligible(*actor, active.has_value())) {
            refusal = "actor_not_eligible";
        }
        if (refusal) {
            spdlog::info("companion_order_refused verb={} reason={} chain_id={}", verb, refusal, argCommand.chainId);
            return;
        }

        if (argCommand.verb == CompanionOrderCommand::Verb::RELEASE) {
            if (!active) {
                spdlog::info("companion_order_unchanged verb=release reason=no_order chain_id={}", argCommand.chainId);
                return;
            }
            endOrder("player_release");
            return;
        }
        if (active && active->mode == OrderQuest::Mode::FOLLOW && argCommand.verb == CompanionOrderCommand::Verb::FOLLOW) {
            spdlog::info("companion_order_unchanged verb=follow reason=already_following chain_id={}", argCommand.chainId);
            return;
        }
        const auto generation = ++lastGeneration;
        if (!active) {
            start(argCommand, *actor, generation);
            return;
        }
        // A change of order releases the old one completely, then binds the same NPC again; it is
        // never changed in place. When the release needs more frames the new order waits for it.
        appliedGeneration = generation;
        const auto outcome = orderQuest.release();
        active.reset();
        if (outcome == OrderQuest::Release::DONE) {
            start(argCommand, *actor, generation);
            return;
        }
        cleanup = outcome == OrderQuest::Release::PENDING;
        blocked = outcome == OrderQuest::Release::FAILED;
        if (blocked) {
            appliedGeneration = 0;
            spdlog::warn("companion_order_failed verb={} reason=release_refused chain_id={}", verb, argCommand.chainId);
            return;
        }
        transition = Transition{argCommand, generation, Clock::now() + TRANSITION_LIMIT};
        spdlog::info("companion_order_transition_pending verb={} generation={} chain_id={}", verb, generation, argCommand.chainId);
    }

    void CompanionOrders::start(const CompanionOrderCommand& argCommand, RE::Actor& argActor, std::uint64_t argGeneration) {
        // The last gate before the aliases change, for an order applied at once and for one that
        // waited on a cleanup alike: its ticket, session, actor and generation must still be current,
        // or the order is dropped. The generation is published before the fence is read, so a
        // disconnect that raises the fence after this check still finds the order and ends it.
        const auto verb = nameOf(argCommand.verb);
        appliedGeneration = argGeneration;
        if (argCommand.fence != fence.load() || !LoadEpoch::matches(argCommand.session) || argGeneration != lastGeneration ||
            resolve(argCommand.actor, argCommand.formId) != &argActor) {
            appliedGeneration = 0;
            auto expected = argGeneration;
            disconnectRelease.compare_exchange_strong(expected, 0);
            spdlog::info("companion_order_refused verb={} reason=cancelled chain_id={}", verb, argCommand.chainId);
            return;
        }
        // From here the aliases change; any failure turns the mode off and leaves the ledger to the cleanup.
        const auto wanted = argCommand.verb == CompanionOrderCommand::Verb::FOLLOW ? OrderQuest::Mode::FOLLOW : OrderQuest::Mode::WAIT;
        const bool applied = orderQuest.bind(argActor) && (wanted == OrderQuest::Mode::FOLLOW ? orderQuest.follow(argActor) : orderQuest.wait(argActor));
        if (!applied) {
            spdlog::warn("companion_order_failed verb={} chain_id={}", verb, argCommand.chainId);
            quarantine("apply_failed");
            return;
        }
        active = ActiveOrder{argCommand.actor, argCommand.formId, wanted, argGeneration};
        appliedGeneration = argGeneration;
        const auto* package = argActor.GetCurrentPackage();
        spdlog::info("companion_order_applied verb={} actor={:08X} generation={} chain_id={} selected_package={:08X}", verb, argCommand.formId,
            argGeneration, argCommand.chainId, package ? package->GetFormID() : 0);
    }

    void CompanionOrders::endOrder(const char* argReason) {
        // DONE removes everything now; PENDING keeps the mode off and finishes in the cleanup.
        const auto outcome = orderQuest.release();
        spdlog::info("companion_order_released reason={} outcome={}", argReason,
            outcome == OrderQuest::Release::DONE ? "done" : (outcome == OrderQuest::Release::PENDING ? "pending" : "failed"));
        active.reset();
        appliedGeneration = 0;
        cleanup = outcome == OrderQuest::Release::PENDING;
        blocked = outcome == OrderQuest::Release::FAILED;
    }

    void CompanionOrders::quarantine(const char* argReason) {
        // The packages stop at once; the ledger is cleaned up once the NPC can be checked again.
        orderQuest.disableMode();
        spdlog::info("companion_order_quarantined reason={}", argReason);
        active.reset();
        appliedGeneration = 0;
        cleanup = true;
    }

    void CompanionOrders::supervise(RE::PlayerCharacter& argPlayer) {
        // Cleanup first: nothing new is offered until the ledger and both aliases are empty again. It
        // needs no ready session, so a world kept by a failed load is cleaned up too.
        if (cleanup) {
            if (!argPlayer.GetParentCell() || !orderQuest.ensureRunning()) {
                return;
            }
            const auto outcome = orderQuest.release();
            if (outcome == OrderQuest::Release::PENDING) {
                if (transition && Clock::now() >= transition->deadline) {
                    spdlog::info("companion_order_refused verb={} reason=transition_timeout chain_id={}", nameOf(transition->command.verb),
                        transition->command.chainId);
                    transition.reset();
                    appliedGeneration = 0;
                }
                return;
            }
            cleanup = false;
            blocked = outcome == OrderQuest::Release::FAILED;
            spdlog::info("companion_orders_cleanup outcome={}", blocked ? "failed" : "done");
            if (!transition) {
                return;
            }
            const auto staged = std::move(*transition);
            transition.reset();
            appliedGeneration = 0;
            // The change goes on only for the same NPC, session and generation, and not after a disconnect;
            // start() then checks the ticket, so a cancellation since the order was taken drops it.
            auto expected = staged.generation;
            auto* actor = resolve(staged.command.actor, staged.command.formId);
            const bool disconnected = disconnectRelease.compare_exchange_strong(expected, 0);
            if (blocked || disconnected || !LoadEpoch::matches(staged.command.session) || !actor ||
                argPlayer.GetPosition().GetDistance(actor->GetPosition()) > DialogueRequests::MAX_LISTENER_DISTANCE ||
                !orderQuest.isEligible(*actor, false)) {
                spdlog::info("companion_order_refused verb={} reason=transition_ended chain_id={}", nameOf(staged.command.verb),
                    staged.command.chainId);
                return;
            }
            start(staged.command, *actor, staged.generation);
            return;
        }
        if (!active) {
            return;
        }
        auto expected = active->generation;
        if (disconnectRelease.compare_exchange_strong(expected, 0)) {
            endOrder("disconnect");
            return;
        }
        auto* actor = resolve(active->actor, active->formId);
        if (!actor || !actor->Is3DLoaded() || actor->IsDisabled() || actor->IsDeleted()) {
            // The fixed sequence clears an alias only for a loaded actor.
            quarantine("actor_unloaded");
            return;
        }
        if (!orderQuest.holdsOrder(*actor)) {
            quarantine("alias_changed");
            return;
        }
        // Combat, a scene, another quest or the follower system now has the NPC: CHIM's order ends (mode
        // off first), and only CHIM's own alias is removed.
        if (actor->IsDead() || actor->IsPlayerTeammate() || actor->IsCommandedActor() || actor->IsInCombat() || actor->GetCurrentScene() ||
            orderQuest.isShared(*actor)) {
            endOrder("actor_taken_over");
        }
    }
}
