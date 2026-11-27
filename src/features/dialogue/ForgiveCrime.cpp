// Forgive crime. The engine calls are TESFaction::SetCrimeGold(0) and SetCrimeGoldViolent(0), the
// synchronous wrappers of PlayerCharacter::SetCrimeGoldValue in the pinned engine library. The
// donor command at CHIM 3764eea clears both amounts for the guard's crime faction and does not pay
// gold, remove theft, or send the player to jail. This attempt does that for the faction captured
// on the direct line, then reads both amounts again before it reports applied.

#include "features/dialogue/ForgiveCrime.h"

#include "core/AgentRegistry.h"
#include "features/connection/ServerHandshake.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GuardBounty.h"

#include <spdlog/spdlog.h>

#include <string_view>

namespace chim {
    namespace {
        // The text at argObject[argKey], or empty when it is missing or not a string.
        std::string text(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return {};
            }
            const auto found = argObject.find(argKey);
            return found != argObject.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        // The integer at argObject[argKey], or nothing when it is missing or not a JSON integer.
        std::optional<std::int64_t> integer(const nlohmann::json& argObject, const char* argKey) {
            if (!argObject.is_object()) {
                return std::nullopt;
            }
            const auto found = argObject.find(argKey);
            if (found == argObject.end() || !found->is_number_integer()) {
                return std::nullopt;
            }
            return found->get<std::int64_t>();
        }

        // ASCII case fold. Plugin file names differ only by case on Windows.
        char lowerAscii(unsigned char argCharacter) {
            if (argCharacter >= 'A' && argCharacter <= 'Z') {
                return static_cast<char>(argCharacter - 'A' + 'a');
            }
            return static_cast<char>(argCharacter);
        }

        // True when the two owning-plugin names are the same file, ignoring ASCII case.
        bool samePlugin(std::string_view argLeft, std::string_view argRight) {
            if (argLeft.size() != argRight.size() || argLeft.empty() || argLeft.size() > 255) {
                return false;
            }
            for (std::size_t index = 0; index < argLeft.size(); ++index) {
                if (lowerAscii(static_cast<unsigned char>(argLeft[index])) != lowerAscii(static_cast<unsigned char>(argRight[index]))) {
                    return false;
                }
            }
            return true;
        }

        // The managed character for this load, or nothing when the actor is not that agent.
        std::optional<std::int64_t> managedCharacter(const RE::Actor& argActor, const LoadSession& argSession, std::uint32_t argHandle) {
            const auto agent = AgentRegistry::get().find(ReferenceResolver::toRid(argActor.GetFormID()));
            if (!agent || agent->state != Agent::State::MANAGED || agent->characterId <= 0 || agent->sessionId != argSession.sessionId ||
                (agent->actorHandle != 0 && agent->actorHandle != argHandle)) {
                return std::nullopt;
            }
            return agent->characterId;
        }
    }

    ForgiveCrime& ForgiveCrime::get() {
        // One instance for the process. The offer is not saved.
        static ForgiveCrime instance;
        return instance;
    }

    bool ForgiveCrime::offer(RE::Actor& argActor, const LoadSession& argSession, const std::string& argChainId, std::uint64_t argConnection,
        RE::FormID argFactionId, const std::string& argFactionPlugin, std::int32_t argTotal, std::uint32_t argPlayerHandle) {
        // The flag is recorded only for the bounty this line is about to send. A later line replaces it.
        if (argChainId.empty() || argConnection == 0 || argFactionId == 0 || argFactionPlugin.empty() || argFactionPlugin.size() > 255 ||
            argTotal <= 0 || argPlayerHandle == 0 || !ActorCondition::onMainThread() || !LoadEpoch::matches(argSession)) {
            return false;
        }
        const auto reading = GuardBounty::read(&argActor, argActor.GetFormID());
        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto handle = argActor.GetHandle().native_handle();
        if (!reading || reading->factionId != argFactionId || !reading->total || *reading->total != argTotal || !player ||
            player->GetFormID() != 0x14 || player->GetHandle().native_handle() != argPlayerHandle || handle == 0 ||
            !samePlugin(ReferenceResolver::owningPlugin(argFactionId), argFactionPlugin)) {
            return false;
        }
        const auto characterId = managedCharacter(argActor, argSession, handle);
        if (!characterId) {
            return false;
        }
        std::lock_guard lock(mutex);
        capturedOffer = Offer{argSession, argChainId, ReferenceResolver::toRid(argActor.GetFormID()), argActor.GetFormID(), handle, *characterId,
            argConnection, player->GetFormID(), argPlayerHandle, argFactionId, argFactionPlugin, argTotal, std::nullopt};
        return true;
    }

    void ForgiveCrime::noteDirectLine(const std::string& argChainId, std::optional<std::uint64_t> argConnection) {
        // The captured chain stays only while this direct line still carries the same capability generation.
        std::lock_guard lock(mutex);
        activeChain = argChainId;
        activeConnection = argConnection;
        const bool same = capturedOffer && argConnection && capturedOffer->chainId == argChainId && capturedOffer->connection == *argConnection;
        if (!same) {
            capturedOffer.reset();
        }
    }

    void ForgiveCrime::withdrawOffer(const std::string& argChainId) {
        // The line never left the plugin, so an action for it is not one we offered.
        std::lock_guard lock(mutex);
        if (capturedOffer && capturedOffer->chainId == argChainId) {
            capturedOffer.reset();
        }
    }

    void ForgiveCrime::onAction(std::int64_t argMessageId, const LoadSession& argSession, const nlohmann::json& argPayload,
        std::optional<ActionReceipt> argReceipt) {
        // The action names the actor, the chain and the faction the direct line captured. The faction
        // object is only faction_rid and faction_plugin. A faction name is not read, and another field
        // is not an argument. The rid and the owning plugin have to be the captured pair.
        const auto result = argPayload.value("result", nlohmann::json::object());
        const auto crime = result.find(RESULT_FIELD);
        const bool crimeObject = crime != result.end() && crime->is_object() && crime->size() == 2;
        const auto requestId = text(argPayload, "origin_request_id");
        const auto chainId = text(argPayload, "chain_id");
        const auto owner = text(result, "owner_rid");
        const auto characterId = integer(result, "character_id");
        const auto actorId = ReferenceResolver::parseRid(owner);
        const auto factionRid = crimeObject ? text(*crime, "faction_rid") : std::string();
        const auto factionPlugin = crimeObject ? text(*crime, "faction_plugin") : std::string();
        const auto factionId = ReferenceResolver::parseRid(factionRid);
        const auto connection = ServerHandshake::get().forgiveCrimeGeneration();
        const bool bound = !requestId.empty() && !chainId.empty() && actorId && characterId && *characterId > 0 && factionId;
        if (!bound) {
            spdlog::info("forgive_crime_rejected message_id={} reason=binding_mismatch", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
            }
            return;
        }
        std::optional<Pending> ready;
        bool replay = false;
        bool superseded = false;
        bool mismatch = false;
        {
            std::lock_guard lock(mutex);
            if (capturedOffer && capturedOffer->acceptedMessageId && *capturedOffer->acceptedMessageId == argMessageId) {
                replay = true;
            } else if (!connection || activeChain != chainId || !activeConnection || *activeConnection != *connection || !capturedOffer ||
                capturedOffer->chainId != chainId || capturedOffer->connection != *connection || capturedOffer->session != argSession) {
                superseded = true;
            } else if (capturedOffer->acceptedMessageId || capturedOffer->ownerRid != owner || capturedOffer->actorId != *actorId ||
                capturedOffer->characterId != *characterId || capturedOffer->factionId != *factionId ||
                !samePlugin(capturedOffer->factionPlugin, factionPlugin)) {
                mismatch = true;
            } else {
                capturedOffer->acceptedMessageId = argMessageId;
                ready = Pending{argMessageId, argSession, chainId, owner, capturedOffer->actorId, capturedOffer->nativeHandle,
                    capturedOffer->characterId, capturedOffer->connection, capturedOffer->playerFormId, capturedOffer->playerHandle,
                    capturedOffer->factionId, capturedOffer->factionPlugin, capturedOffer->total, std::move(argReceipt)};
            }
        }
        if (replay) {
            spdlog::info("forgive_crime_replay message_id={}", argMessageId);
            return;
        }
        if (superseded) {
            spdlog::info("forgive_crime_rejected message_id={} reason=superseded", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::CANCELLED, "superseded");
            }
            return;
        }
        if (mismatch || !ready) {
            spdlog::info("forgive_crime_rejected message_id={} reason=binding_mismatch", argMessageId);
            if (argReceipt) {
                ActionReceipts::get().report(*argReceipt, ActionReceipts::Outcome::REFUSED, "binding_mismatch");
            }
            return;
        }
        schedule(std::move(*ready));
    }

    void ForgiveCrime::schedule(Pending argPending) {
        // The API worker must not touch crime gold. The task rechecks the captured line before the setters.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::info("forgive_crime_rejected message_id={} reason=helper_unavailable", argPending.messageId);
            if (argPending.receipt) {
                ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::FAILED, "helper_unavailable");
            }
            return;
        }
        tasks->AddTask([this, pending = std::move(argPending)]() { request(pending); });
    }

    void ForgiveCrime::request(const Pending& argPending) {
        // Game thread. One attempt: the captured guard, player, faction and total are read again, then
        // both setters run. A fresh violent and non-violent read decides applied. Anything uncertain
        // stays unknown and is not attempted again.
        if (!LoadEpoch::matches(argPending.session)) {
            spdlog::info("forgive_crime_unknown message_id={} reason=load", argPending.messageId);
            if (argPending.receipt) {
                ActionReceipts::get().discard(*argPending.receipt);
            }
            return;
        }
        if (!ActorCondition::onMainThread()) {
            spdlog::info("forgive_crime_rejected message_id={} reason=actors_unavailable", argPending.messageId);
            if (argPending.receipt) {
                ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::REFUSED, "actors_unavailable");
            }
            return;
        }
        const auto connection = ServerHandshake::get().forgiveCrimeGeneration();
        bool current = false;
        {
            std::lock_guard lock(mutex);
            current = capturedOffer && capturedOffer->acceptedMessageId && *capturedOffer->acceptedMessageId == argPending.messageId &&
                capturedOffer->chainId == argPending.chainId && capturedOffer->actorId == argPending.actorId &&
                capturedOffer->characterId == argPending.characterId && capturedOffer->connection == argPending.connection &&
                capturedOffer->session == argPending.session && capturedOffer->factionId == argPending.factionId &&
                capturedOffer->total == argPending.total && capturedOffer->playerHandle == argPending.playerHandle &&
                activeChain == argPending.chainId && connection && activeConnection && *activeConnection == *connection &&
                *connection == argPending.connection;
        }
        if (!current) {
            spdlog::info("forgive_crime_rejected message_id={} reason=superseded", argPending.messageId);
            if (argPending.receipt) {
                ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::CANCELLED, "superseded");
            }
            return;
        }
        auto* actor = RE::TESForm::LookupByID<RE::Actor>(argPending.actorId);
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!actor || actor->GetHandle().native_handle() != argPending.nativeHandle || !player || player->GetFormID() != argPending.playerFormId ||
            player->GetHandle().native_handle() != argPending.playerHandle) {
            spdlog::info("forgive_crime_rejected message_id={} reason=actors_unavailable", argPending.messageId);
            if (argPending.receipt) {
                ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::REFUSED, "actors_unavailable");
            }
            return;
        }
        const auto characterId = managedCharacter(*actor, argPending.session, argPending.nativeHandle);
        const auto reading = GuardBounty::read(actor, argPending.actorId);
        const auto plugin = reading && reading->factionId != 0 ? ReferenceResolver::owningPlugin(reading->factionId) : std::string();
        const bool stable = characterId && *characterId == argPending.characterId && reading && reading->factionId == argPending.factionId &&
            reading->total && *reading->total == argPending.total && argPending.total > 0 && samePlugin(plugin, argPending.factionPlugin);
        if (!stable) {
            const char* reason = reading ? "actor_not_eligible" : "actors_unavailable";
            spdlog::info("forgive_crime_rejected message_id={} reason={}", argPending.messageId, reason);
            if (argPending.receipt) {
                ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::REFUSED, reason);
            }
            return;
        }
        if (!LoadEpoch::matches(argPending.session)) {
            spdlog::info("forgive_crime_unknown message_id={} reason=load", argPending.messageId);
            if (argPending.receipt) {
                ActionReceipts::get().discard(*argPending.receipt);
            }
            return;
        }
        auto* faction = actor->GetCrimeFaction();
        if (!faction || faction->IsDeleted() || faction->GetFormID() != argPending.factionId) {
            spdlog::info("forgive_crime_rejected message_id={} reason=actor_not_eligible", argPending.messageId);
            if (argPending.receipt) {
                ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::REFUSED, "actor_not_eligible");
            }
            return;
        }
        // Both amounts, this faction only. PayFine, jail and ClearAllCrimeGold are not called.
        spdlog::info("forgive_crime_attempt message_id={} npc={:08X} faction={:08X}", argPending.messageId, argPending.actorId, argPending.factionId);
        faction->SetCrimeGold(0);
        faction->SetCrimeGoldViolent(0);

        const auto after = GuardBounty::read(actor, argPending.actorId);
        auto* confirmed = actor->GetCrimeFaction();
        const bool sameFaction = confirmed && !confirmed->IsDeleted() && confirmed->GetFormID() == argPending.factionId && player->GetFormID() == argPending.playerFormId &&
            player->GetHandle().native_handle() == argPending.playerHandle;
        const auto violent = sameFaction ? confirmed->GetCrimeGoldViolent() : std::int32_t{-1};
        const auto nonViolent = sameFaction ? confirmed->GetCrimeGoldNonViolent() : std::int32_t{-1};
        const auto confirmedPlugin = sameFaction ? ReferenceResolver::owningPlugin(confirmed->GetFormID()) : std::string();
        const bool cleared = sameFaction && after && after->factionId == argPending.factionId && after->total && *after->total == 0 && violent == 0 &&
            nonViolent == 0 && samePlugin(confirmedPlugin, argPending.factionPlugin);
        if (cleared) {
            spdlog::info("forgive_crime_applied message_id={} npc={:08X}", argPending.messageId, argPending.actorId);
            if (argPending.receipt) {
                ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::APPLIED, "bounty_cleared");
            }
            return;
        }
        const char* uncertain = sameFaction && after && after->total ? "not_observed" : "unobservable";
        spdlog::info("forgive_crime_unknown message_id={} reason={}", argPending.messageId, uncertain);
        if (argPending.receipt) {
            ActionReceipts::get().report(*argPending.receipt, ActionReceipts::Outcome::UNKNOWN, uncertain);
        }
    }

    void ForgiveCrime::clear() {
        // Local only. Crime gold is not changed from a load.
        std::lock_guard lock(mutex);
        capturedOffer.reset();
        activeChain.clear();
        activeConnection.reset();
    }
}
