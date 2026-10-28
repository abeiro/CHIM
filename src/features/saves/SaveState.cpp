// Save timeline and playthrough ID. See SaveState.h.

#include "features/saves/SaveState.h"

#include "net/ApiClient.h"

#include <array>
#include <cmath>
#include <format>
#include <random>

namespace chim {
    bool SaveState::install() {
        // SKSE calls these on the main thread: onSave while writing a save, onRevert before a load
        // or a new game, and onLoad for each record of the loaded save's co-save.
        auto* serialization = SKSE::GetSerializationInterface();
        if (!serialization) {
            spdlog::error("save_state_disabled reason=no_serialization_interface");
            return false;
        }
        serialization->SetUniqueID(COSAVE_ID);
        serialization->SetSaveCallback(onSave);
        serialization->SetLoadCallback(onLoad);
        serialization->SetRevertCallback(onRevert);
        return true;
    }

    void SaveState::onNewGame() {
        // The server notices a new playthrough at its first save or load; a save/created right away
        // is the earliest point the game allows.
        currentPlaythroughId = newPlaythroughId();
        spdlog::info("playthrough_created playthrough_id={}", currentPlaythroughId);
        post(CREATED_PATH, "save.created", currentGamets());
        timelineReady = true;
    }

    void SaveState::onGameLoaded() {
        // onLoad already ran for this save. Without a stored ID the save predates this feature, so
        // it starts a new playthrough; its gamets is then unknown and the current time is sent.
        if (currentPlaythroughId.empty()) {
            currentPlaythroughId = newPlaythroughId();
            spdlog::info("playthrough_created playthrough_id={} reason=save_without_state", currentPlaythroughId);
        }
        post(LOADED_PATH, "save.loaded", loadedGamets >= 0 ? loadedGamets : currentGamets());
        timelineReady = true;
    }

    bool SaveState::isTimelineReady() {
        // Plain read; only the main thread writes and reads it.
        return timelineReady;
    }

    const std::string& SaveState::playthroughId() {
        // Plain read; only the main thread writes and reads it.
        return currentPlaythroughId;
    }

    std::int64_t SaveState::currentGamets() {
        // GameDaysPassed is a float of days; rounding gives a stable integer for the same moment.
        const auto* calendar = RE::Calendar::GetSingleton();
        if (!calendar) {
            return 0;
        }
        return std::llround(static_cast<double>(calendar->GetCurrentGameTime()) * GAMETS_PER_DAY);
    }

    void SaveState::onSave(SKSE::SerializationInterface* argInterface) {
        // The gamets written here is the exact value sent with save/created, because save/loaded
        // must send it back unchanged when this save is loaded.
        if (currentPlaythroughId.empty()) {
            currentPlaythroughId = newPlaythroughId();
            spdlog::info("playthrough_created playthrough_id={} reason=first_save", currentPlaythroughId);
        }
        const auto gamets = currentGamets();
        std::array<char, 36> id{};
        currentPlaythroughId.copy(id.data(), id.size());
        if (!argInterface->OpenRecord(RECORD_TYPE, RECORD_VERSION) || !argInterface->WriteRecordData(id.data(), static_cast<std::uint32_t>(id.size())) ||
            !argInterface->WriteRecordData(&gamets, sizeof(gamets))) {
            spdlog::error("save_state_write_failed playthrough_id={}", currentPlaythroughId);
        }
        post(CREATED_PATH, "save.created", gamets);
        timelineReady = true;
    }

    void SaveState::onLoad(SKSE::SerializationInterface* argInterface) {
        // Reads the one record this plugin writes; other types or versions are skipped, so a newer
        // record version never crashes an older plugin.
        std::uint32_t type = 0;
        std::uint32_t version = 0;
        std::uint32_t length = 0;
        while (argInterface->GetNextRecordInfo(type, version, length)) {
            if (type != RECORD_TYPE || version != RECORD_VERSION) {
                spdlog::warn("save_state_record_skipped type={:08X} version={}", type, version);
                continue;
            }
            std::array<char, 36> id{};
            std::int64_t         gamets = -1;
            if (argInterface->ReadRecordData(id.data(), static_cast<std::uint32_t>(id.size())) != id.size() ||
                argInterface->ReadRecordData(&gamets, sizeof(gamets)) != sizeof(gamets)) {
                spdlog::error("save_state_read_failed");
                continue;
            }
            currentPlaythroughId.assign(id.data(), id.size());
            loadedGamets = gamets;
            spdlog::info("save_state_loaded playthrough_id={} gamets={}", currentPlaythroughId, loadedGamets);
        }
    }

    void SaveState::onRevert(SKSE::SerializationInterface*) {
        // The previous game is gone: nothing may be placed on the timeline until the server knows
        // which save is played next.
        currentPlaythroughId.clear();
        loadedGamets = -1;
        timelineReady = false;
    }

    void SaveState::post(const char* argPath, const char* argType, std::int64_t argGamets) {
        // Both endpoints answer only after the server data matches the save. ApiClient sends in
        // order, so requests queued after this one reach the server once it has answered.
        nlohmann::json body = {{"type", argType}, {"playthrough_id", currentPlaythroughId}, {"gamets", argGamets}};
        const std::string path = argPath;
        const bool queued = ApiClient::get().post(path, std::move(body), [path](const ApiResponse& argResponse) {
            if (argResponse.status == 200) {
                spdlog::info("save_state_synchronized path={} answer={}", path, argResponse.body.dump());
            } else {
                spdlog::error("save_state_failed path={} status={} error={} answer={}", path, argResponse.status, argResponse.error,
                    argResponse.body.dump());
            }
        });
        if (queued) {
            spdlog::info("save_state_queued path={} playthrough_id={} gamets={}", path, currentPlaythroughId, argGamets);
        }
    }

    std::string SaveState::newPlaythroughId() {
        // 122 random bits with the version (4) and variant (10xx) bits set, as RFC 9562 describes.
        std::random_device                      device;
        std::mt19937_64                         generator((static_cast<std::uint64_t>(device()) << 32) ^ device());
        std::uniform_int_distribution<std::uint64_t> distribution;
        const auto high = (distribution(generator) & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
        const auto low = (distribution(generator) & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
        return std::format("{:08x}-{:04x}-{:04x}-{:04x}-{:012x}", high >> 32, (high >> 16) & 0xFFFF, high & 0xFFFF, low >> 48, low & 0xFFFFFFFFFFFFULL);
    }
}
