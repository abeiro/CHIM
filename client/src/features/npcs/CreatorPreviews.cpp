// Phantasm pictures for Create Character. See CreatorPreviews.h.
#include "features/npcs/CreatorPreviews.h"

#include "core/Text.h"
#include "features/npcs/CharacterCreator.h"
#include "features/references/ReferenceResolver.h"
#include "skyrim/GameTask.h"
#include "skyrim/Phantasm.h"
#include "ui/UiHost.h"

#include <Windows.h>
#include <wincodec.h>
#include <winrt/base.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <thread>

namespace chim {
    namespace {
        namespace ph = PHANTASM_API;
        // The first Phantasm that draws an armour as worn (0.3.0).
        constexpr std::uint32_t WORN_VERSION = 300;
        // The live view keeps one slot of CHIM's client, so its image name never changes.
        constexpr auto VIEW_SLOT = "creator";
        constexpr unsigned MIN_VIEW_SIDE = 32;
        constexpr unsigned MAX_VIEW_SIDE = 2048;

        // Worker only. Phantasm's still is premultiplied by alpha in linear light, then sRGB-encoded; a PNG keeps
        // straight alpha, so the card's own background shows through. Empty when nothing was drawn.
        std::string encodePng(std::string argRgba, unsigned argWidth, unsigned argHeight) {
            auto* pixels = reinterpret_cast<std::uint8_t*>(argRgba.data());
            bool visible = false;
            for (std::size_t i = 0; i < argRgba.size(); i += 4) {
                const auto alpha = pixels[i + 3];
                visible |= alpha != 0;
                if (alpha != 0 && alpha != 255) {
                    for (int channel = 0; channel < 3; ++channel) {
                        const auto light = std::pow(pixels[i + channel] / 255.0, 2.2) / (alpha / 255.0);
                        pixels[i + channel] = static_cast<std::uint8_t>(255 * std::pow(std::min(1.0, light), 1.0 / 2.2) + 0.5);
                    }
                }
                std::swap(pixels[i], pixels[i + 2]);
            }
            if (!visible) {
                return {};
            }
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct Apartment {
                ~Apartment() { winrt::uninit_apartment(); }
            } apartment;
            winrt::com_ptr<IWICImagingFactory> factory;
            winrt::check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put())));
            winrt::com_ptr<IWICBitmap> bitmap;
            winrt::check_hresult(factory->CreateBitmapFromMemory(argWidth, argHeight, GUID_WICPixelFormat32bppBGRA, argWidth * 4,
                static_cast<UINT>(argRgba.size()), pixels, bitmap.put()));
            winrt::com_ptr<IStream> stream;
            winrt::check_hresult(CreateStreamOnHGlobal(nullptr, TRUE, stream.put()));
            winrt::com_ptr<IWICBitmapEncoder> encoder;
            winrt::check_hresult(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put()));
            winrt::check_hresult(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache));
            winrt::com_ptr<IWICBitmapFrameEncode> frame;
            winrt::check_hresult(encoder->CreateNewFrame(frame.put(), nullptr));
            winrt::check_hresult(frame->Initialize(nullptr));
            winrt::check_hresult(frame->WriteSource(bitmap.get(), nullptr));
            winrt::check_hresult(frame->Commit());
            winrt::check_hresult(encoder->Commit());
            STATSTG info{};
            winrt::check_hresult(stream->Stat(&info, STATFLAG_NONAME));
            if (!info.cbSize.QuadPart || info.cbSize.QuadPart > 2 * argRgba.size()) {
                throw std::runtime_error("creator_png_size");
            }
            LARGE_INTEGER start{};
            winrt::check_hresult(stream->Seek(start, STREAM_SEEK_SET, nullptr));
            std::string png(static_cast<std::size_t>(info.cbSize.QuadPart), '\0');
            ULONG read = 0;
            winrt::check_hresult(stream->Read(png.data(), static_cast<ULONG>(png.size()), &read));
            if (read != png.size()) {
                throw std::runtime_error("creator_png_read");
            }
            return png;
        }

        // A finite number from the page within argLimit either way, or nothing.
        std::optional<float> readNumber(const nlohmann::json& argCommand, const char* argKey, double argLimit) {
            const auto found = argCommand.find(argKey);
            if (found == argCommand.end() || !found->is_number()) {
                return std::nullopt;
            }
            const auto value = found->get<double>();
            if (!std::isfinite(value) || std::abs(value) > argLimit) {
                return std::nullopt;
            }
            return static_cast<float>(value);
        }

        // Text from the page, or empty when missing, not text or longer than argLimit.
        std::string readText(const nlohmann::json& argCommand, const char* argKey, std::size_t argLimit) {
            const auto found = argCommand.find(argKey);
            if (found == argCommand.end() || !found->is_string() || found->get_ref<const std::string&>().size() > argLimit) {
                return {};
            }
            return found->get<std::string>();
        }
    }

    CreatorPreviews& CreatorPreviews::get() {
        static auto* instance = new CreatorPreviews();
        return *instance;
    }

    void CreatorPreviews::install() {
        Phantasm::setViewEvents(&CreatorPreviews::onViewEvent);
    }

    bool CreatorPreviews::stillsAvailable() {
        // RequestItemStill and CancelStill were added after the first table: the size says whether they are there.
        const auto* api = Phantasm::api();
        return api && api->pluginVersion >= WORN_VERSION &&
            api->size >= offsetof(ph::Interface1, RequestItemStill) + sizeof(api->RequestItemStill) &&
            api->RequestItemStill && api->CancelStill;
    }

    bool CreatorPreviews::viewsAvailable() {
        // A live view is published as a Magelight texture image; PrismaUI and Magelight's CPU renderer cannot show it.
        const auto* api = Phantasm::api();
        return api && api->OpenView && api->CloseView && api->Orbit && api->Zoom && api->Refresh && UiHost::supportsPortraits();
    }

    void CreatorPreviews::handle(const nlohmann::json& argCommand, PageSink argSink) {
        // The newest page command names where answers go; each operation checks its own values.
        if (!argCommand.is_object()) {
            return;
        }
        sink = std::move(argSink);
        const auto operation = readText(argCommand, "op", 16);
        if (operation == "still") {
            const auto outfit = readText(argCommand, "outfit", 160);
            const auto sex = readText(argCommand, "sex", 8);
            const auto found = argCommand.find("pieces");
            if (outfit.empty() || (sex != "male" && sex != "female") || found == argCommand.end() || !found->is_array() ||
                found->size() > 32) {
                return;
            }
            std::vector<std::string> pieces;
            for (const auto& piece : *found) {
                if (piece.is_string() && piece.get_ref<const std::string&>().size() <= 160) {
                    pieces.push_back(piece.get<std::string>());
                }
            }
            requestStill(outfit, pieces, sex == "female");
        } else if (operation == "open") {
            const auto width = readNumber(argCommand, "width", MAX_VIEW_SIDE);
            const auto height = readNumber(argCommand, "height", MAX_VIEW_SIDE);
            if (width && height && *width >= MIN_VIEW_SIDE && *height >= MIN_VIEW_SIDE) {
                openView(readText(argCommand, "rid", 8), static_cast<unsigned>(*width), static_cast<unsigned>(*height));
            }
        } else if (operation == "orbit") {
            const auto dx = readNumber(argCommand, "dx", 720.0);
            const auto dy = readNumber(argCommand, "dy", 4000.0);
            const auto* api = Phantasm::api();
            if (dx && dy && api && view.load()) {
                api->Orbit(view.load(), *dx, *dy);
            }
        } else if (operation == "zoom") {
            const auto dz = readNumber(argCommand, "dz", 4000.0);
            const auto u = readNumber(argCommand, "u", 1.0);
            const auto v = readNumber(argCommand, "v", 1.0);
            const auto* api = Phantasm::api();
            if (dz && u && v && *u >= 0 && *v >= 0 && api && view.load()) {
                api->Zoom(view.load(), *dz, *u, *v);
            }
        } else if (operation == "close") {
            closeView();
        }
    }

    void CreatorPreviews::reset() {
        // The view is closed before the page goes away: Phantasm would keep drawing into a page being torn down.
        closeView();
        const auto* api = Phantasm::api();
        if (drawingRequest && api && stillsAvailable()) {
            api->CancelStill(Phantasm::client(), drawingRequest);
        }
        drawingRequest = 0;
        drawing = {};
        waiting.clear();
        sink = nullptr;
    }

    void CreatorPreviews::onEquip(RE::FormID argActor) {
        // Taken on the next game task, once the engine has applied the change to the actor's 3D.
        if (!argActor || viewActor.load() != argActor || !view.load()) {
            return;
        }
        GameTask::add(SKSE::GetTaskInterface(), [argActor] {
            auto& self = get();
            const auto* api = Phantasm::api();
            if (api && self.view.load() && self.viewActor.load() == argActor) {
                api->Refresh(self.view.load());
            }
        });
    }

    void CreatorPreviews::requestStill(const std::string& argOutfit, const std::vector<std::string>& argPieces, bool argFemale) {
        // 1. Pick the card's main piece: the body armour, else the piece covering the most slots.
        // 2. Answer from memory, join a still already queued for that piece, or queue a new one.
        const auto answer = [this, &argOutfit, argFemale](const std::string& argUrl) {
            if (sink) {
                sink("chim4CreatorStill", {{"outfit", argOutfit}, {"sex", argFemale ? "female" : "male"}, {"url", argUrl}});
            }
        };
        if (!stillsAvailable()) {
            answer("");
            return;
        }
        constexpr auto BODY = std::to_underlying(RE::BGSBipedObjectForm::BipedObjectSlot::kBody);
        RE::TESObjectARMO* main = nullptr;
        int best = -1;
        for (const auto& key : argPieces) {
            auto* armor = CharacterCreator::catalogArmor(key);
            const std::uint32_t mask = armor ? armor->GetSlotMask().underlying() : 0;
            const auto score = (mask & BODY) ? 64 : std::popcount(mask);
            if (armor && score > best) {
                main = armor;
                best = score;
            }
        }
        if (!main) {
            answer("");
            return;
        }
        const auto key = (static_cast<std::uint64_t>(main->GetFormID()) << 1) | (argFemale ? 1 : 0);
        if (const auto known = stills.find(key); known != stills.end()) {
            answer(known->second);
            return;
        }
        const auto same = [main, argFemale](const StillJob& argJob) { return argJob.armor == main->GetFormID() && argJob.female == argFemale; };
        if (drawingRequest && same(drawing)) {
            drawing.outfits.push_back(argOutfit);
            return;
        }
        if (const auto queued = std::find_if(waiting.begin(), waiting.end(), same); queued != waiting.end()) {
            queued->outfits.push_back(argOutfit);
            return;
        }
        // The page asks again for the cards it shows, so the oldest request is the one least likely still on screen.
        if (waiting.size() >= MAX_WAITING) {
            for (const auto& outfit : waiting.front().outfits) {
                if (sink) {
                    sink("chim4CreatorStill", {{"outfit", outfit}, {"sex", waiting.front().female ? "female" : "male"}, {"url", ""}});
                }
            }
            waiting.pop_front();
        }
        waiting.push_back({main->GetFormID(), argFemale, {argOutfit}});
        startNext();
    }

    void CreatorPreviews::startNext() {
        // One still at a time: saving is refused while an item draws, so the window stays as short as possible.
        const auto* api = Phantasm::api();
        const auto client = Phantasm::client();
        while (!drawingRequest && !waiting.empty()) {
            drawing = std::move(waiting.front());
            waiting.pop_front();
            const auto hints = std::string("worn=") + (drawing.female ? "female" : "male") + ";turn=15;pitch=5";
            std::uint32_t request = 0;
            if (api && client && api->RequestItemStill(client, drawing.armor, STILL_WIDTH, STILL_HEIGHT, hints.c_str(),
                    &CreatorPreviews::onStill, nullptr, &request) == ph::Result::Ok && request) {
                drawingRequest = request;
                return;
            }
            spdlog::warn("creator_still_refused armor={:08X}", drawing.armor);
            for (const auto& outfit : drawing.outfits) {
                if (sink) {
                    sink("chim4CreatorStill", {{"outfit", outfit}, {"sex", drawing.female ? "female" : "male"}, {"url", ""}});
                }
            }
            drawing = {};
        }
    }

    void CreatorPreviews::onStill(const ph::Still* argStill, void*) {
        // Game thread; the pixels live only for this call. Encoding runs on a worker and returns as a game task.
        auto& self = get();
        if (!argStill || !self.drawingRequest || argStill->requestId != self.drawingRequest) {
            return;
        }
        const auto request = argStill->requestId;
        const auto width = argStill->width;
        const auto height = argStill->height;
        if (!argStill->ok || !argStill->rgba || !width || !height || width > STILL_WIDTH || height > STILL_HEIGHT) {
            const std::string reason = argStill->reason ? argStill->reason : "";
            spdlog::info("creator_still_failed armor={:08X} reason={}", self.drawing.armor, reason);
            // An armour without a model never draws; a busy or cancelled one may next time.
            self.finishStill(request, {}, reason == "no-model" || reason == "missing");
            return;
        }
        std::string rgba(reinterpret_cast<const char*>(argStill->rgba), static_cast<std::size_t>(width) * height * 4);
        try {
            std::thread([request, width, height, rgba = std::move(rgba), tasks = SKSE::GetTaskInterface()]() mutable {
                std::string url;
                try {
                    const auto png = encodePng(std::move(rgba), width, height);
                    url = png.empty() ? std::string{} : "data:image/png;base64," + Text::base64(png);
                } catch (...) {
                    spdlog::warn("creator_still_encode_failed");
                }
                if (!GameTask::add(tasks, [request, url = std::move(url)]() mutable { get().finishStill(request, std::move(url), true); })) {
                    spdlog::warn("creator_still_dropped reason=task_queue");
                }
            }).detach();
        } catch (const std::system_error&) {
            self.finishStill(request, {}, false);
        }
    }

    void CreatorPreviews::finishStill(std::uint32_t argRequest, std::string argUrl, bool argRemember) {
        // A still of a page that closed meanwhile is dropped; its armour is drawn again when asked.
        if (!argRequest || argRequest != drawingRequest) {
            return;
        }
        const auto key = (static_cast<std::uint64_t>(drawing.armor) << 1) | (drawing.female ? 1 : 0);
        if (argRemember && !stills.contains(key)) {
            if (stills.size() >= MAX_STILLS) {
                stills.erase(stillOrder.front());
                stillOrder.pop_front();
            }
            stills.emplace(key, argUrl);
            stillOrder.push_back(key);
        }
        for (const auto& outfit : drawing.outfits) {
            if (sink) {
                sink("chim4CreatorStill", {{"outfit", outfit}, {"sex", drawing.female ? "female" : "male"}, {"url", argUrl}});
            }
        }
        drawingRequest = 0;
        drawing = {};
        startNext();
    }

    void CreatorPreviews::openView(const std::string& argRid, unsigned argWidth, unsigned argHeight) {
        // Only an actor the creator placed in this save is shown, so the page cannot open a view of anyone else.
        const auto formId = ReferenceResolver::parseRid(argRid);
        auto* actor = formId ? RE::TESForm::LookupByID<RE::Actor>(*formId) : nullptr;
        const auto* api = Phantasm::api();
        const auto client = Phantasm::client();
        const auto refuse = [this](const char* argReason) {
            if (sink) {
                sink("chim4CreatorView", {{"state", "ended"}, {"reason", argReason}});
            }
        };
        if (!viewsAvailable() || !client) {
            refuse("unavailable");
            return;
        }
        if (!actor || actor->IsDeleted() || CharacterCreator::keyOf(actor->GetFormID()).empty()) {
            refuse("missing");
            return;
        }
        ph::ViewId opened = 0;
        const auto result = api->OpenView(client, VIEW_SLOT, actor->GetFormID(), argWidth, argHeight, ph::Framing::Figure, &opened);
        if (result != ph::Result::Ok || !opened) {
            spdlog::warn("creator_view_refused actor={:08X} result={}", actor->GetFormID(), static_cast<int>(result));
            refuse("refused");
            return;
        }
        // Reopening the held slot keeps its id and points it at this actor and size.
        viewActor.store(actor->GetFormID());
        view.store(opened);
        spdlog::info("creator_view_opened actor={:08X} view={} size={}x{}", actor->GetFormID(), opened, argWidth, argHeight);
    }

    void CreatorPreviews::closeView() {
        const auto opened = view.exchange(0);
        viewActor.store(0);
        if (const auto* api = Phantasm::api(); opened && api) {
            api->CloseView(opened);
        }
    }

    void CreatorPreviews::onViewEvent(const ph::Event& argEvent) {
        // Game thread. Events are matched by view id: a game load's Ended can arrive after a newer view opened.
        auto& self = get();
        if (!argEvent.view || argEvent.view != self.view.load() || !self.sink) {
            return;
        }
        const std::string reason = argEvent.reason ? argEvent.reason : "";
        if (argEvent.kind == ph::EventKind::Shown) {
            self.sink("chim4CreatorView", {{"state", "shown"}, {"url", argEvent.imageUrl ? argEvent.imageUrl : ""}, {"lastSeen", argEvent.lastSeen}});
        } else if (argEvent.kind == ph::EventKind::Waiting) {
            self.sink("chim4CreatorView", {{"state", "waiting"}, {"reason", reason}});
        } else if (argEvent.kind == ph::EventKind::Ended) {
            spdlog::info("creator_view_ended view={} reason={}", argEvent.view, reason);
            self.view.store(0);
            self.viewActor.store(0);
            self.sink("chim4CreatorView", {{"state", "ended"}, {"reason", reason}});
        }
    }
}
