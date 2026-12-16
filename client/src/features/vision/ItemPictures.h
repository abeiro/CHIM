// Item pictures for the trade question and the chat's give lines: one Phantasm still of an item's model on CHIM's star
// field, the same blend as the NPC portraits. The game refuses to save while an item still draws (about half a second),
// so stills are drawn one at a time and each item only once: a finished picture stays in memory for the life of the
// process, keyed by the item's base form, which cannot change while the game runs. Callers show their text first and
// add the picture when it arrives. Without Phantasm nothing is drawn and no picture is ever handed out.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace PHANTASM_API {
    struct Still;
}

namespace chim {
    // One shared queue and memory; everything runs on the game thread.
    class ItemPictures {
    public:
        // Receives the picture as a data URL; called on the game thread, at most once per request.
        using PictureReady = std::function<void(const std::string& argUrl)>;

        // Items waiting for their still; the oldest is dropped when a newer one arrives past this.
        static constexpr std::size_t MAX_WAITING = 16;
        // Callers waiting on one item; later ones are not told.
        static constexpr std::size_t MAX_CALLERS = 8;
        // Pictures kept in memory, oldest forgotten first. A picture is about 20 KB.
        static constexpr std::size_t MAX_PICTURES = 128;
        // Side of the square picture in pixels: twice the 96 px the trade question shows it at.
        static constexpr unsigned SIDE = 192;

        // The one instance, created on first use.
        static ItemPictures& get();

        // Game thread. Hands argReady the picture of the base form argItem: at once when it was drawn before, else
        // once its still is ready. argReady is never called when Phantasm is missing, the item has no model or the
        // still failed, so the caller's text stays as it is.
        void request(RE::FormID argItem, PictureReady argReady);

        // Game thread. Shows argText as a system line in the chat and adds the picture of argItem to it once drawn.
        static void addChatLine(const std::string& argText, RE::FormID argItem);

    private:
        ItemPictures() = default;

        // One item to draw and the callers waiting for it.
        struct Job {
            RE::FormID item = 0;
            std::vector<PictureReady> callers;
        };

        // Starts the next waiting still when none is drawing.
        void startNext();
        // A still ended: remembers its picture (argUrl is empty for none) and hands it to the waiting callers.
        void finish(std::uint32_t argRequest, const std::string& argUrl, bool argRemember);

        static void onStill(const PHANTASM_API::Still* argStill, void* argUser);

        std::deque<Job> waiting;
        Job drawing;
        std::uint32_t drawingRequest = 0;
        // Finished pictures by base form; an empty one marks an item that can never be drawn.
        std::unordered_map<RE::FormID, std::string> pictures;
        std::deque<RE::FormID> pictureOrder;
    };
}
