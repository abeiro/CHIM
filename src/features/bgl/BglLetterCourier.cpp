// The courier that collects the player's letters to Background Life NPCs. See BglLetterCourier.h.

#include "features/bgl/BglLetterCourier.h"

#include "core/LoadEpoch.h"

#include <algorithm>
#include <format>
#include <limits>
#include <utility>

namespace chim {
    namespace {
        // Gold001, the only gold the courier takes.
        constexpr RE::FormID GOLD_FORM_ID = 0xF;

        // The string field argKey of argParams when it is 1 to argMax bytes long, else empty.
        std::string textOf(const nlohmann::json& argParams, const char* argKey, std::size_t argMax) {
            const auto found = argParams.find(argKey);
            if (found == argParams.end() || !found->is_string()) {
                return {};
            }
            auto value = found->get<std::string>();
            return value.size() <= argMax ? value : std::string();
        }

        // The integer field argKey of argParams within argMin to argMax, or a value below argMin when it is missing or outside.
        std::int64_t integerOf(const nlohmann::json& argObject, const char* argKey, std::int64_t argMin, std::int64_t argMax) {
            const auto found = argObject.find(argKey);
            if (found == argObject.end() || !found->is_number_integer()) {
                return argMin - 1;
            }
            const auto value = found->get<std::int64_t>();
            return value >= argMin && value <= argMax ? value : argMin - 1;
        }

        // How many plain Gold001 units the player carries; 0 when the inventory cannot be read.
        std::int64_t playerGold(RE::PlayerCharacter& argPlayer, RE::TESBoundObject& argGold) {
            auto inventory = argPlayer.GetInventory([&argGold](RE::TESBoundObject& argCandidate) { return &argCandidate == &argGold; });
            const auto found = inventory.find(&argGold);
            return found == inventory.end() ? 0 : std::max<std::int64_t>(0, found->second.first);
        }

        // True while the player can meet a courier: alive, out of combat, and the game running with no
        // dialogue or menu that pauses it.
        bool playerFree(RE::PlayerCharacter& argPlayer) {
            auto* ui = RE::UI::GetSingleton();
            return !argPlayer.IsDead() && !argPlayer.IsInCombat() && ui && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
        }
    }

    BglLetterCourier& BglLetterCourier::get() {
        // Heap allocated and never deleted: game tasks may still reference it while the process ends.
        static auto* instance = new BglLetterCourier();
        return *instance;
    }

    void BglLetterCourier::install() {
        // The player's gold is engine data, so the call runs on the game thread and keeps its connection.
        RpcDispatcher::get().add(COLLECT_METHOD, RpcDispatcher::Thread::BoundTask, collect);
    }

    RpcOutcome BglLetterCourier::collect(const nlohmann::json& argParams) {
        // 1. The whole call is checked first, so a malformed one charges nothing.
        // 2. Only the load being played may send a courier: another session is refused.
        // 3. A repeated request_id answers what its trip answered; a new one starts the trip.
        const auto playthroughId = textOf(argParams, "playthrough_id", MAX_ID);
        const auto sessionId = textOf(argParams, "session_id", MAX_ID);
        const auto requestId = textOf(argParams, "request_id", MAX_ID);
        const auto courierName = textOf(argParams, "courier_name", MAX_NAME);
        const auto fee = integerOf(argParams, "fee", 0, MAX_FEE);
        const auto letters = argParams.value("letters", nlohmann::json());
        if (playthroughId.empty() || sessionId.empty() || requestId.empty() || courierName.empty() || fee < 0 || !letters.is_array() ||
            letters.empty() || letters.size() > MAX_LETTERS) {
            return RpcOutcome::failure("bad_params", "The call needs the load scope, request_id, courier_name, fee and 1 to 20 letters.");
        }
        std::vector<std::int64_t> letterIds;
        for (const auto& letter : letters) {
            const auto letterId = letter.is_object() ? integerOf(letter, "letter_id", 1, std::numeric_limits<std::int64_t>::max()) : 0;
            if (letterId < 1 || std::ranges::find(letterIds, letterId) != letterIds.end()) {
                return RpcOutcome::failure("bad_params", "Each letter needs its own positive letter_id.");
            }
            letterIds.push_back(letterId);
        }
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!session || session->sessionId != sessionId || session->playthroughId != playthroughId) {
            return RpcOutcome::failure("wrong_session", "The call is for another load than the one being played.");
        }

        auto&       courier = get();
        const auto* known = courier.findTrip(sessionId, requestId);
        const auto  trip = known ? *known : courier.startTrip(sessionId, requestId, courierName, fee, std::move(letterIds));
        return RpcOutcome::success({{"playthrough_id", playthroughId}, {"session_id", sessionId}, {"request_id", requestId}, {"state", trip.state},
            {"letter_ids", trip.state == "collected" ? nlohmann::json(trip.letterIds) : nlohmann::json::array()}, {"charged", trip.charged}});
    }

    BglLetterCourier::Trip BglLetterCourier::startTrip(const std::string& argSessionId, const std::string& argRequestId, const std::string& argCourierName,
        std::int64_t argFee, std::vector<std::int64_t> argLetterIds) {
        // A player who cannot meet the courier now is asked again on the server's next call; nothing
        // is remembered, so that call starts the trip afresh. A player short of gold pays what they
        // have, as the old courier took it. The gold leaves the game with the courier.
        Trip trip{argSessionId, argRequestId, "pending", std::move(argLetterIds), 0};
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(GOLD_FORM_ID);
        if (!player || !gold || !gold->IsGold()) {
            trip.state = "failed";
            remember(trip);
            spdlog::warn("bgl_letter_courier_failed request={} reason=no_player_or_gold", argRequestId);
            return trip;
        }
        if (!playerFree(*player)) {
            spdlog::info("bgl_letter_courier_waiting request={} reason=player_busy", argRequestId);
            return trip;
        }

        trip.charged = std::min(argFee, playerGold(*player, *gold));
        if (trip.charged > 0) {
            static_cast<void>(player->RemoveItem(gold, static_cast<std::int32_t>(trip.charged), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr));
        }
        trip.state = "collected";
        remember(trip);
        const auto count = trip.letterIds.size();
        RE::DebugNotification(std::format("{} took {} letter{} for {} gold.", argCourierName, count, count == 1 ? "" : "s", trip.charged).c_str(), nullptr,
            false);
        spdlog::info("bgl_letter_courier_collected request={} letters={} fee={} charged={}", argRequestId, count, argFee, trip.charged);
        return trip;
    }

    const BglLetterCourier::Trip* BglLetterCourier::findTrip(const std::string& argSessionId, const std::string& argRequestId) const {
        // Few trips are kept, so a plain scan is enough.
        const auto found = std::ranges::find_if(trips, [&](const Trip& argTrip) { return argTrip.sessionId == argSessionId && argTrip.requestId == argRequestId; });
        return found == trips.end() ? nullptr : &*found;
    }

    void BglLetterCourier::remember(Trip argTrip) {
        // Bounded, so a long session never grows the list.
        trips.push_back(std::move(argTrip));
        while (trips.size() > REMEMBERED_TRIPS) {
            trips.pop_front();
        }
    }
}
