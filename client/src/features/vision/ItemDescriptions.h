// Gives an item the player looks at a description, once, so NPCs can talk about any item, modded ones included.
// When the player keeps the crosshair on a loose item for a moment, outside combat and menus, the server is asked
// whether it still needs a description of the item's base form (POST /api/v1/vision/item). The game's own item text
// goes along when the item has some, and the server keeps it as it is. Without it, when the server wants one,
// Phantasm draws the item alone on a transparent ground, the still is blended onto CHIM's star field and sent once to
// vision/describe (mode item), where the vision model describes it. Without Phantasm only the game's text is sent,
// and an item with neither is never asked about. Each item is asked about once per game start, one at a time; the
// server decides everything else (its off switch, hourly limit and retry time).
// While a still draws (about half a second) Phantasm keeps an item-menu carrier open and the game refuses to save.

#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace PHANTASM_API {
    struct Still;
}

namespace chim {
    // One shared instance; every method runs on the game thread, and answers from workers return as game tasks.
    class ItemDescriptions {
    public:
        // How often the player update looks at the crosshair.
        static constexpr std::chrono::milliseconds CHECK_INTERVAL{750};
        // The same item must be under the crosshair at this many checks in a row before it is asked about.
        static constexpr int DWELL_CHECKS = 2;
        // Pause after each item, and after a failure that gives no time of its own.
        static constexpr std::chrono::seconds PAUSE_AFTER{5};
        static constexpr std::chrono::seconds FAILURE_PAUSE{60};
        // An item still unanswered after this long is given up, and its late answers are dropped.
        static constexpr std::chrono::seconds GIVE_UP_AFTER{90};
        // Items asked about in one game start; past this, nothing more is asked until the next start.
        static constexpr std::size_t MAX_ASKED = 4096;
        // Size of the still in pixels; the server's vision connector gets it as a JPEG.
        static constexpr unsigned STILL_SIZE = 512;
        // The longest item name and game text sent, in bytes; the server keeps 128 and 4,000 characters.
        static constexpr std::size_t MAX_NAME_BYTES = 128;
        static constexpr std::size_t MAX_GAME_TEXT_BYTES = 4000;

        static ItemDescriptions& get();

        // Game thread, every player update: looks at the crosshair at most once per CHECK_INTERVAL and asks about an
        // item that stayed there.
        void onPlayerUpdate();

    private:
        using Clock = std::chrono::steady_clock;

        ItemDescriptions() = default;

        // Game thread: sends the question about argBase with its game text, if any. False when nothing was sent.
        bool ask(RE::TESBoundObject& argBase, bool argStills);
        // Game thread: the server's answer to job argJob; draws the still when it is wanted.
        void onAnswer(std::uint64_t argJob, int argStatus, const nlohmann::json& argBody);
        // Game thread: asks Phantasm for the still of the wanted item.
        void drawStill(std::uint64_t argJob, const std::string& argPlugin, const std::string& argBaseid);
        // Game thread, Phantasm's callback; the pixels live only for this call.
        static void onStill(const PHANTASM_API::Still* argStill, void* argUser);
        // Game thread: job argJob ended; the next item may be asked about after argWait.
        void finish(std::uint64_t argJob, std::chrono::seconds argWait);

        // The item being asked about: job counts up so a late answer of an earlier one is dropped.
        std::uint64_t job = 0;
        bool busy = false;
        Clock::time_point busySince;
        RE::FormID base = 0;
        std::string plugin;
        std::string baseid;
        std::uint32_t stillRequest = 0;

        Clock::time_point nextCheck;
        Clock::time_point resumeAt;
        // The item under the crosshair at the last checks, and at how many checks in a row.
        RE::FormID watched = 0;
        int watchedChecks = 0;
        // Bases already asked about in this game start.
        std::unordered_set<RE::FormID> asked;
    };
}
