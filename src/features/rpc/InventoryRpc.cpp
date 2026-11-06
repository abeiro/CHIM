// actor.inventory.get. See InventoryRpc.h.

#include "features/rpc/InventoryRpc.h"

#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "features/observations/ObservationCapture.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "skyrim/ActorInventory.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <string>

namespace chim {
    namespace {
        // The seven origin fields the server sends and expects back unchanged.
        constexpr const char* ORIGIN_UUID_KEYS[] = {"playthrough_id", "client_load_id", "binding_id", "assignment_id", "operation_id"};
        constexpr const char* ORIGIN_COUNTER_KEYS[] = {"load_generation", "assignment_revision"};
        constexpr std::size_t ORIGIN_KEY_COUNT = std::size(ORIGIN_UUID_KEYS) + std::size(ORIGIN_COUNTER_KEYS);
        // 2^63: the first value a signed 64-bit gamets cannot hold.
        constexpr double GAMETS_LIMIT = 9223372036854775808.0;

        // A canonical lowercase UUID as the server writes it: 8-4-4-4-12 hexadecimal digits. The version
        // and variant digits are not checked, as the server does not check them either.
        bool isCanonicalUuid(const nlohmann::json& argValue) {
            if (!argValue.is_string()) {
                return false;
            }
            const auto& text = argValue.get_ref<const std::string&>();
            if (text.size() != 36) {
                return false;
            }
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
                if (dash ? c != '-' : !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
                    return false;
                }
            }
            return true;
        }

        // A rid exactly as ReferenceResolver::toRid writes it: 8 uppercase hexadecimal digits.
        bool isCanonicalRid(const nlohmann::json& argValue) {
            if (!argValue.is_string()) {
                return false;
            }
            const auto& text = argValue.get_ref<const std::string&>();
            return text.size() == 8 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); });
        }

        // A JSON integer from 1 to INT64_MAX. The JSON parser stores positive numbers as unsigned, so
        // both forms are accepted inside that range; floats, booleans, strings and null are not numbers here.
        bool isPositiveInt64(const nlohmann::json& argValue) {
            if (argValue.is_number_unsigned()) {
                const auto value = argValue.get<std::uint64_t>();
                return value >= 1 && value <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
            }
            return argValue.is_number_integer() && argValue.get<std::int64_t>() >= 1;
        }
    }

    void InventoryRpc::install() {
        // Inventories are engine data, so the call runs on the game thread.
        RpcDispatcher::get().add(METHOD, RpcDispatcher::Thread::Game, getInventory);
    }

    bool InventoryRpc::validOriginRequest(const nlohmann::json& argParams) {
        // Exactly {rid, origin}: no plugin/refid form and no other key, so nothing is silently ignored.
        if (!argParams.is_object() || argParams.size() != 2 || !argParams.contains("rid") || !argParams.contains("origin")) {
            return false;
        }
        if (!isCanonicalRid(argParams["rid"])) {
            return false;
        }
        // Exactly the seven origin fields, each in its own form.
        const auto& origin = argParams["origin"];
        if (!origin.is_object() || origin.size() != ORIGIN_KEY_COUNT) {
            return false;
        }
        for (const auto* key : ORIGIN_UUID_KEYS) {
            const auto field = origin.find(key);
            if (field == origin.end() || !isCanonicalUuid(*field)) {
                return false;
            }
        }
        for (const auto* key : ORIGIN_COUNTER_KEYS) {
            const auto field = origin.find(key);
            if (field == origin.end() || !isPositiveInt64(*field)) {
                return false;
            }
        }
        return true;
    }

    RpcOutcome InventoryRpc::getInventory(const nlohmann::json& argParams) {
        // An origin key, even null, asks for the strict form; it never falls back to the forms below.
        if (argParams.contains("origin")) {
            return getOriginInventory(argParams);
        }

        // The plugin form is the normal one; rid exists for references created while the game runs.
        const auto plugin = argParams.value("plugin", nlohmann::json());
        const auto refid = argParams.value("refid", nlohmann::json());
        const auto rid = argParams.value("rid", nlohmann::json());
        RE::Actor* actor = nullptr;
        if (plugin.is_string() && refid.is_string()) {
            const auto localFormId = ReferenceResolver::parseRid(refid.get<std::string>());
            if (!localFormId) {
                return RpcOutcome::failure("bad_params", "refid must be 1 to 8 hexadecimal digits.");
            }
            actor = ReferenceResolver::findActor(plugin.get<std::string>(), *localFormId);
        } else if (rid.is_string()) {
            const auto formId = ReferenceResolver::parseRid(rid.get<std::string>());
            if (!formId) {
                return RpcOutcome::failure("bad_params", "rid must be 1 to 8 hexadecimal digits.");
            }
            actor = ReferenceResolver::findActor(*formId);
        } else {
            return RpcOutcome::failure("bad_params", "plugin and refid, or rid, are required.");
        }
        if (!actor) {
            return RpcOutcome::failure("actor_not_found", "No loaded actor matches the reference.");
        }

        auto result = ActorInventory::toJson(ActorInventory::read(actor));
        result["actor"] = {{"rid", ReferenceResolver::toRid(actor->GetFormID())}, {"name", Text::from(actor->GetDisplayFullName())}};
        return RpcOutcome::success(std::move(result));
    }

    RpcOutcome InventoryRpc::getOriginInventory(const nlohmann::json& argParams) {
        // The request is checked whole and then kept as received: the reply echoes this origin and
        // rid, never values rebuilt from the game or the server's later state.
        if (!validOriginRequest(argParams)) {
            return RpcOutcome::failure("bad_params", "rid and origin must be exactly the origin form of the request.");
        }
        const nlohmann::json origin = argParams["origin"];
        const std::string    rid = argParams["rid"].get<std::string>();

        // The origin must name the load confirmed now. A load that changed or lost its confirmation
        // is stale even if it may come back; the server then must not use an older snapshot either.
        const auto load = confirmedLoadOf(origin);
        if (!load) {
            return RpcOutcome::failure("stale_load", "The request is not for the load being played.");
        }

        // Exactly the actor named: a different reference is never answered in its place.
        const auto formId = ReferenceResolver::parseRid(rid);
        RE::Actor* actor = formId ? ReferenceResolver::findActor(*formId) : nullptr;
        if (!actor || ReferenceResolver::toRid(actor->GetFormID()) != rid) {
            return RpcOutcome::failure("actor_not_found", "No loaded actor matches the reference.");
        }

        // The time and the sequence number are taken right before the read, time first, so a bad
        // calendar uses no sequence number. A refused number means nothing is read.
        const auto gamets = captureGamets();
        if (!gamets) {
            return RpcOutcome::failure("internal_error", "The game time could not be read.");
        }
        const auto allocation = ObservationCapture::allocateSnapshotSequence(*load);
        switch (allocation.result) {
        case ObservationRecorder::RecordResult::ACCEPTED:
            break;
        case ObservationRecorder::RecordResult::QUEUE_FULL:
            return RpcOutcome::failure("busy", "Too many observations are waiting to be sent.");
        case ObservationRecorder::RecordResult::SEQUENCE_EXHAUSTED:
            return RpcOutcome::failure("sequence_exhausted", "This load has no capture numbers left.");
        case ObservationRecorder::RecordResult::STALE_ORIGIN:
        case ObservationRecorder::RecordResult::CONTRADICTORY_ORIGIN:
            return RpcOutcome::failure("stale_load", "The request is not for the load being played.");
        default:
            return RpcOutcome::failure("internal_error", "The capture number could not be allocated.");
        }
        if (allocation.captureSeq <= 0) {
            return RpcOutcome::failure("internal_error", "The capture number could not be allocated.");
        }

        auto result = ActorInventory::toJson(ActorInventory::read(actor));
        result["actor"] = {{"rid", rid}, {"name", Text::from(actor->GetDisplayFullName())}};
        result["origin"] = origin;
        result["capture_seq"] = allocation.captureSeq;
        result["captured_gamets"] = *gamets;

        // The load may have lost its confirmation during the read. The used number stays used (the
        // server accepts gaps) and nothing is read again. The server still decides whether to store it.
        const auto loadAfterRead = confirmedLoadOf(origin);
        if (!loadAfterRead || *loadAfterRead != *load) {
            return RpcOutcome::failure("stale_load", "The load changed while the inventory was read.");
        }
        return RpcOutcome::success(std::move(result));
    }

    std::optional<ConfirmedLoadOrigin> InventoryRpc::confirmedLoadOf(const nlohmann::json& argOrigin) {
        // Only the load triple is compared; binding, assignment and operation are the server's and
        // mean nothing to the game.
        const auto epoch = LoadEpoch::ready();
        if (epoch == 0) {
            return std::nullopt;
        }
        auto confirmed = SaveState::confirmedOrigin(epoch);
        if (!confirmed || confirmed->playthroughId != argOrigin["playthrough_id"].get<std::string>() ||
            confirmed->loadGeneration != argOrigin["load_generation"].get<std::int64_t>() ||
            confirmed->clientLoadId != argOrigin["client_load_id"].get<std::string>()) {
            return std::nullopt;
        }
        return confirmed;
    }

    std::optional<std::int64_t> InventoryRpc::captureGamets() {
        // Same scale and rounding as SaveState::currentGamets(), but a missing calendar or a value that
        // cannot become a nonnegative signed 64-bit number is refused instead of turned into a number.
        const auto* calendar = RE::Calendar::GetSingleton();
        if (!calendar) {
            return std::nullopt;
        }
        const float days = calendar->GetCurrentGameTime();
        if (!std::isfinite(days) || days < 0.0f) {
            return std::nullopt;
        }
        const double scaled = static_cast<double>(days) * SaveState::GAMETS_PER_DAY;
        if (!std::isfinite(scaled) || scaled < 0.0 || scaled >= GAMETS_LIMIT) {
            return std::nullopt;
        }
        const auto gamets = std::llround(scaled);
        if (gamets < 0) {
            return std::nullopt;
        }
        return gamets;
    }
}
