// The speech volume and mood of the player's next ordinary line. See PlayerLineDelivery.h.

#include "features/dialogue/PlayerLineDelivery.h"

#include "core/Config.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>

namespace chim {
    namespace {
        // The position of argValue in argList, or -1 when it is not there. Values are compared exactly.
        template <std::size_t N>
        int indexOf(const std::array<std::string_view, N>& argList, std::string_view argValue) {
            const auto found = std::find(argList.begin(), argList.end(), argValue);
            return found == argList.end() ? -1 : static_cast<int>(found - argList.begin());
        }
    }

    std::string_view PlayerLineDelivery::speechMode() {
        // An index outside the list cannot be stored, but normal is returned for it all the same.
        const auto choice = speechChoice.load();
        if (choice > 0 && choice < static_cast<int>(SPEECH_MODES.size())) {
            return SPEECH_MODES[static_cast<std::size_t>(choice)];
        }
        return SPEECH_MODES[0];
    }

    std::string_view PlayerLineDelivery::mood() {
        // The chat's choice wins; before the player chose, [Dialogue] PlayerMood is used.
        const auto choice = moodChoice.load();
        if (choice >= 0 && choice < static_cast<int>(MOODS.size())) {
            return MOODS[static_cast<std::size_t>(choice)];
        }
        // chim.ini's value is only lowercased when it is read, so an unlisted one counts as neutral here.
        const auto configured = indexOf(MOODS, Config::get().playerMood);
        return MOODS[configured < 0 ? 0 : static_cast<std::size_t>(configured)];
    }

    bool PlayerLineDelivery::setSpeechMode(std::string_view argMode) {
        // Only an exact listed value is kept, so the server never receives one it would refuse.
        const auto index = indexOf(SPEECH_MODES, argMode);
        if (index < 0) {
            return false;
        }
        speechChoice = index;
        return true;
    }

    bool PlayerLineDelivery::setMood(std::string_view argMood) {
        // Only an exact listed value is kept, so the server never receives one it would refuse.
        const auto index = indexOf(MOODS, argMood);
        if (index < 0) {
            return false;
        }
        moodChoice = index;
        return true;
    }

    bool PlayerLineDelivery::attach(nlohmann::json& argBody) {
        // Normal and neutral add nothing, so the field is left out rather than sent; null is never sent.
        if (!argBody.is_object() || !argBody.contains("dialogue") || !argBody["dialogue"].is_object()) {
            return false;
        }
        // The speech mode is taken and reset in one step, so one whisper never reaches two lines.
        const auto speech = speechChoice.exchange(0);
        const bool used = speech > 0 && speech < static_cast<int>(SPEECH_MODES.size());
        const auto current = mood();
        auto& dialogue = argBody["dialogue"];
        if (used) {
            dialogue[SPEECH_MODE_FIELD] = std::string(SPEECH_MODES[static_cast<std::size_t>(speech)]);
        }
        if (current != MOODS[0]) {
            dialogue[MOOD_FIELD] = std::string(current);
        }
        if (used || current != MOODS[0]) {
            spdlog::info("player_line_delivery speech_mode={} player_mood={}", used ? SPEECH_MODES[static_cast<std::size_t>(speech)] : SPEECH_MODES[0], current);
        }
        return used;
    }
}
