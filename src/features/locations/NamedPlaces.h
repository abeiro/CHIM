// Named places: the player names the spot they stand on, and renames or removes such a place, from
// the Utilities window. The DLL sends only the player's position, the worldspace and the chosen
// name and size; the server stores the place, decides which place holds a position and tells NPCs
// about it in the dialogue scene. Places exist outdoors only: an interior has no map position.
// Server side: POST /api/v1/locations/place (chevo, managers/LocationManager/README.md).

#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace chim {
    // Single shared service. Every public method runs on the game thread; requests run on the
    // ApiClient worker and hand their answers back to the game thread, so the state is only touched there.
    class NamedPlaces {
    public:
        static constexpr auto PLACE_PATH = "/api/v1/locations/place";
        // The server takes names of at most 80 characters; in UTF-8 that is at most 320 bytes.
        static constexpr std::size_t MAX_NAME_BYTES = 320;
        // The server's radius range, in game units.
        static constexpr double MIN_RADIUS = 256.0;
        static constexpr double MAX_RADIUS = 8192.0;

        // What the Utilities window shows.
        struct State {
            // A request is on its way; the buttons wait for its answer.
            bool         busy = false;
            // The player stood outdoors, in a worldspace, when last looked at.
            bool         outdoors = false;
            // A named place holds the player's position.
            bool         hasPlace = false;
            std::int64_t placeId = 0;
            std::string  placeName;
            // "player" (this playthrough only) or "curated" (every playthrough).
            std::string  placeKind;
            // Places this playthrough has named, and how many it may name; 0 when not known yet.
            std::size_t  count = 0;
            std::size_t  limit = 0;
            std::string  message;
        };

        // Called on the game thread each time the state changes.
        using StateHandler = std::function<void(const State&)>;

        // Returns the shared service.
        static NamedPlaces& get();

        // Sets who hears about the state (the Utilities window). Call once, at kDataLoaded.
        void setStateHandler(StateHandler argHandler);

        // Asks the server which named place holds the player's position, such as when the window opens.
        void look();

        // Names the spot the player stands on. argShared keeps the place for every playthrough
        // instead of this one only.
        void create(const std::string& argName, double argRadius, bool argShared);

        // Renames the place with this server ID.
        void rename(std::int64_t argPlaceId, const std::string& argName);

        // Removes the place with this server ID.
        void remove(std::int64_t argPlaceId);

    private:
        NamedPlaces() = default;

        // The plain values of one server answer, copied on the worker thread.
        struct Answer {
            int          status = 0;
            bool         connected = false;
            bool         withdrawn = false;
            std::string  error;
            std::string  outcome;
            bool         hasPlace = false;
            std::int64_t placeId = 0;
            std::string  placeName;
            std::string  placeKind;
            std::size_t  count = 0;
            std::size_t  limit = 0;
        };

        // Game thread: adds the player's position to argBody and queues it. Says in the window why
        // nothing was sent when the player is indoors, no game is loaded or a request is on its way.
        // First drops the state and the waiting request of an earlier load. A non-zero
        // argShownPlaceId is the place a rename or removal was pressed for; nothing is sent unless
        // it is still the place shown.
        void send(nlohmann::json argBody, std::int64_t argShownPlaceId = 0);

        // Worker thread: copies what the window needs out of the server's answer.
        static Answer readAnswer(int argStatus, bool argConnected, bool argWithdrawn, const nlohmann::json& argBody, const std::string& argError);

        // Game thread: applies an answer to the state and tells the window, unless a load happened
        // since argOriginEpoch; then it frees the buttons and clears the state.
        void onAnswered(std::uint64_t argRequestId, std::uint64_t argOriginEpoch, const Answer& argAnswer);

        // The line shown for an answer: what happened, or why the server refused.
        static std::string messageFor(const Answer& argAnswer);

        // Game thread: passes the state to the handler.
        void report();

        StateHandler  onState;
        State         state;
        // Changes with every request, so the answer of an older one is ignored.
        std::uint64_t requestId = 0;
        // The ready LoadEpoch the state belongs to: the one read at the last request, 0 before the
        // first request or when it was asked during a load.
        std::uint64_t stateEpoch = 0;
    };
}
