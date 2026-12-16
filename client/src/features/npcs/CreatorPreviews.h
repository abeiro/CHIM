// Phantasm pictures for Create Character: worn-armour stills for the outfit cards and a live, turnable view of a
// placed character. The outfit card shows its main piece (the body armour, else the piece with the most slots) as
// worn by a man or a woman on CHIM's star field, rendered one at a time because the game refuses to save while an item
// still draws (about half a second each). Finished stills stay in memory for the life of the process, keyed by the
// armour and the wearer's sex. The live view shows only an actor the creator placed in this save, and follows its equipment.
// Without Phantasm, or with a UI host that cannot show its images, the page keeps its static pictures.

#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace PHANTASM_API {
    struct Event;
    struct Still;
}

namespace chim {
    // One creator page at a time; everything but onEquip() runs on the game thread.
    class CreatorPreviews {
    public:
        // Calls a function of the creator page with one JSON argument, while that page is still the one that asked.
        using PageSink = std::function<void(const char* argFunction, const nlohmann::json& argData)>;

        // Stills waiting for their turn; an older request is dropped when a newer one arrives past this.
        static constexpr std::size_t MAX_WAITING = 24;
        // Finished stills kept in memory, oldest forgotten first.
        static constexpr std::size_t MAX_STILLS = 192;
        // Size of an outfit still in pixels, the 5:8 shape of the outfit cards.
        static constexpr unsigned STILL_WIDTH = 240;
        static constexpr unsigned STILL_HEIGHT = 384;

        // The one instance, created on first use.
        static CreatorPreviews& get();

        // Connects the live-view events. Call once after data is loaded.
        static void install();

        // What the page may ask for here: worn-armour stills, and a live view (it also needs a UI host that shows
        // Phantasm's images).
        static bool stillsAvailable();
        static bool viewsAvailable();

        // One page command, {"op": "still" | "open" | "orbit" | "zoom" | "close", ...}; malformed ones are ignored.
        // Answers reach the page through argSink as chim4CreatorStill and chim4CreatorView.
        void handle(const nlohmann::json& argCommand, PageSink argSink);

        // The page went away, the menu closed or the game is ending: closes the view and drops waiting stills.
        void reset();

        // Any thread: an actor's equipment changed, so a live view of that actor takes the new look.
        void onEquip(RE::FormID argActor);

    private:
        CreatorPreviews() = default;

        // One armour still to render, and the outfit cards waiting for it.
        struct StillJob {
            RE::FormID armor = 0;
            bool female = false;
            std::vector<std::string> outfits;
        };

        // Queues the worn still of the main piece of argPieces for the card argOutfit, or answers from memory.
        void requestStill(const std::string& argOutfit, const std::vector<std::string>& argPieces, bool argFemale);
        // Starts the next waiting still when none is drawing.
        void startNext();
        // A still ended: remembers it (argUrl is empty for no picture) and tells the waiting cards.
        void finishStill(std::uint32_t argRequest, std::string argUrl, bool argRemember);
        // Opens the live view of the placed character argRid at a size in device pixels.
        void openView(const std::string& argRid, unsigned argWidth, unsigned argHeight);
        // Closes the live view, if one is open.
        void closeView();

        static void onStill(const PHANTASM_API::Still* argStill, void* argUser);
        static void onViewEvent(const PHANTASM_API::Event& argEvent);

        PageSink sink;
        std::deque<StillJob> waiting;
        StillJob drawing;
        std::uint32_t drawingRequest = 0;
        std::unordered_map<std::uint64_t, std::string> stills;
        std::deque<std::uint64_t> stillOrder;
        // Read by onEquip() on any thread.
        std::atomic<std::uint32_t> view{0};
        std::atomic<RE::FormID> viewActor{0};
    };
}
