// Which loaded game the plugin is serving. Every load or new game starts a new local epoch, and
// that epoch becomes ready only once the server confirmed the load. Work that began in one epoch
// carries its number and is dropped when the game has moved on since. Plain atomics: any thread
// may read them, only SaveState changes them: on the game thread, except that an undeliverable
// answer (reportLostAnswer, onDialogueRefusalUndelivered) may revoke its own ready epoch from another thread.

#pragma once

#include <atomic>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>

namespace chim {
    class SaveState;

    // The committed load a dialogue line belongs to: the local epoch it was confirmed in and the fence
    // the server's activation receipt confirmed for it. A plain copy, made on the game thread by
    // SaveSync::confirmedOrigin(); nothing changes it afterwards, so it may travel with queued work.
    struct ConfirmedLoadOrigin {
        std::uint64_t localEpoch = 0;
        std::string   playthroughId;
        std::int64_t  loadGeneration = 0;
        std::string   clientLoadId;

        bool operator==(const ConfirmedLoadOrigin&) const = default;
    };

    // Read-only view of the local load epoch and of the epoch the server confirmed.
    class LoadEpoch {
    public:
        // Newest local epoch; 0 before the first load or new game. Never saved or restored.
        static std::uint64_t current() { return latest.load(); }

        // The confirmed epoch while it is still the newest one, else 0: nothing may reach the
        // server's timeline while this is 0.
        static std::uint64_t ready() { return readyEpoch.load(); }

        // True when argOrigin is the confirmed epoch, so work that began in it still belongs to
        // the game being played.
        static bool isReady(std::uint64_t argOrigin) { return argOrigin != 0 && argOrigin == readyEpoch.load(); }

        // ready() as an opaque string for the chat page (a string, because JavaScript numbers lose
        // precision above 2^53); empty when no game is confirmed.
        static std::string readyToken() {
            const auto epoch = readyEpoch.load();
            return epoch == 0 ? std::string() : std::to_string(epoch);
        }

        // Reads a token made by readyToken(); 0 when it is empty or malformed.
        static std::uint64_t parseToken(std::string_view argToken) {
            std::uint64_t epoch = 0;
            const auto    result = std::from_chars(argToken.data(), argToken.data() + argToken.size(), epoch);
            return result.ec == std::errc() && result.ptr == argToken.data() + argToken.size() ? epoch : 0;
        }

    private:
        // Only SaveState publishes; see SaveState::invalidate() and SaveState::apply().
        friend class SaveState;

        static inline std::atomic<std::uint64_t> latest{0};
        static inline std::atomic<std::uint64_t> readyEpoch{0};
    };
}
