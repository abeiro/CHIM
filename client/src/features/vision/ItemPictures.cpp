// Item pictures for the trade question and the chat's give lines. See ItemPictures.h.
#include "features/vision/ItemPictures.h"

#include "core/Text.h"
#include "features/vision/WindowCapture.h"
#include "skyrim/GameTask.h"
#include "skyrim/Phantasm.h"
#include "ui/ChatView.h"

#include <cstddef>
#include <cstring>
#include <system_error>
#include <thread>

namespace chim {
    namespace {
        namespace ph = PHANTASM_API;

        // The same raised, slightly turned angle as the talking-object portraits.
        constexpr auto STILL_HINTS = "pitch=35;turn=15";

        // Game thread. True when this Phantasm can draw an item still: RequestItemStill and CancelStill were added
        // after the first table, so its size says whether they are there.
        bool stillsAvailable(const ph::Interface1* argApi) {
            return argApi && argApi->size >= offsetof(ph::Interface1, RequestItemStill) + sizeof(argApi->RequestItemStill) &&
                argApi->RequestItemStill && argApi->CancelStill;
        }
    }

    ItemPictures& ItemPictures::get() {
        static auto* instance = new ItemPictures();
        return *instance;
    }

    void ItemPictures::request(RE::FormID argItem, PictureReady argReady) {
        // 1. Answer from memory; an item that can never be drawn answers nothing.
        // 2. Otherwise join the still already drawing or queued for that item, or queue a new one.
        if (!argItem || !argReady || !stillsAvailable(Phantasm::api())) {
            return;
        }
        if (const auto known = pictures.find(argItem); known != pictures.end()) {
            if (!known->second.empty()) {
                argReady(known->second);
            }
            return;
        }
        const auto join = [&argReady](Job& argJob) {
            if (argJob.callers.size() < MAX_CALLERS) {
                argJob.callers.push_back(std::move(argReady));
            }
        };
        if (drawingRequest && drawing.item == argItem) {
            join(drawing);
            return;
        }
        for (auto& job : waiting) {
            if (job.item == argItem) {
                join(job);
                return;
            }
        }
        // The newest item is the one most likely still on screen, so the oldest waiting one gives way.
        if (waiting.size() >= MAX_WAITING) {
            spdlog::info("item_picture_dropped item={:08X} reason=queue_full", waiting.front().item);
            waiting.pop_front();
        }
        waiting.push_back({argItem, {}});
        waiting.back().callers.push_back(std::move(argReady));
        startNext();
    }

    void ItemPictures::addChatLine(const std::string& argText, RE::FormID argItem) {
        // The line shows at once; its number lets the picture find it later, and the page ignores a picture whose
        // line is gone or belongs to an earlier game.
        static std::uint64_t lines = 0;
        const auto line = ++lines;
        ChatView::addLine({}, argText, "system", false, line);
        get().request(argItem, [line](const std::string& argUrl) { ChatView::setLinePicture(line, argUrl); });
    }

    void ItemPictures::startNext() {
        // One still at a time: saving is refused while an item draws, so that window stays as short as possible.
        const auto* api = Phantasm::api();
        const auto client = Phantasm::client();
        while (!drawingRequest && !waiting.empty()) {
            drawing = std::move(waiting.front());
            waiting.pop_front();
            std::uint32_t request = 0;
            if (stillsAvailable(api) && client &&
                api->RequestItemStill(client, drawing.item, SIDE, SIDE, STILL_HINTS, &ItemPictures::onStill, nullptr, &request) == ph::Result::Ok &&
                request) {
                drawingRequest = request;
                return;
            }
            spdlog::warn("item_picture_refused item={:08X}", drawing.item);
            drawing = {};
        }
    }

    void ItemPictures::onStill(const ph::Still* argStill, void*) {
        // Game thread; the pixels live only for this call. The model is centred on a full square card, then blended
        // onto the star field and encoded on a worker, which hands the picture back as a game task.
        auto& self = get();
        if (!argStill || !self.drawingRequest || argStill->requestId != self.drawingRequest) {
            return;
        }
        const auto request = argStill->requestId;
        const auto width = argStill->width;
        const auto height = argStill->height;
        if (!argStill->ok || !argStill->rgba || !width || !height || width > SIDE || height > SIDE) {
            const std::string reason = argStill->reason ? argStill->reason : "";
            spdlog::info("item_picture_failed item={:08X} reason={}", self.drawing.item, reason);
            // An item without a model never draws; a busy or cancelled one may next time.
            self.finish(request, {}, reason == "no-model" || reason == "missing");
            return;
        }
        std::string rgba(static_cast<std::size_t>(SIDE) * SIDE * 4, '\0');
        const auto left = (SIDE - width) / 2;
        const auto top = (SIDE - height) / 2;
        for (unsigned row = 0; row < height; ++row) {
            std::memcpy(rgba.data() + (static_cast<std::size_t>(top + row) * SIDE + left) * 4,
                argStill->rgba + static_cast<std::size_t>(row) * width * 4, static_cast<std::size_t>(width) * 4);
        }
        try {
            std::thread([rgba = std::move(rgba), request, tasks = SKSE::GetTaskInterface()]() mutable {
                // A still with nothing visible is remembered as no picture; a failed encoding may work next time.
                std::string url;
                bool encoded = false;
                try {
                    const auto jpeg = encodeActorStill(std::move(rgba), SIDE, SIDE, nullptr);
                    url = jpeg.empty() ? std::string{} : "data:image/jpeg;base64," + Text::base64(jpeg);
                    encoded = true;
                } catch (...) {
                    spdlog::warn("item_picture_encode_failed");
                }
                if (!GameTask::add(tasks, [request, url = std::move(url), encoded]() { get().finish(request, url, encoded); })) {
                    spdlog::warn("item_picture_dropped reason=task_queue");
                }
            }).detach();
        } catch (const std::system_error&) {
            self.finish(request, {}, false);
        }
    }

    void ItemPictures::finish(std::uint32_t argRequest, const std::string& argUrl, bool argRemember) {
        // Remembers the picture (or that the item never draws), hands it to every caller waiting for it, then starts
        // the next still.
        if (!argRequest || argRequest != drawingRequest) {
            return;
        }
        if (argRemember && !pictures.contains(drawing.item)) {
            if (pictures.size() >= MAX_PICTURES) {
                pictures.erase(pictureOrder.front());
                pictureOrder.pop_front();
            }
            pictures.emplace(drawing.item, argUrl);
            pictureOrder.push_back(drawing.item);
        }
        auto callers = std::move(drawing.callers);
        drawingRequest = 0;
        drawing = {};
        if (!argUrl.empty()) {
            for (const auto& caller : callers) {
                caller(argUrl);
            }
        }
        startNext();
    }
}
