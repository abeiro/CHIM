// Push-to-talk. See PushToTalk.h. A take moves through: key down (listener chosen, pending server
// replies cancelled) -> NPC voices held quiet -> recording -> key up -> upload -> text handed to the
// SKSE task -> hold released -> dialogue request if the task is on the engine main thread.
// Any step drops a take that was replaced or cancelled meanwhile, or whose game window lost focus.

#include "features/dialogue/PushToTalk.h"

#include "audio/Microphone.h"
#include "core/Config.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "features/references/ReferenceResolver.h"
#include "features/speech/SpeakerManager.h"
#include "net/ApiClient.h"
#include "skyrim/ActorCondition.h"
#include "ui/ChatView.h"

#include <Windows.h>

#include <format>

namespace chim {
    namespace {
        // True while a window of this process (the game) is the foreground window. Plain Win32, so the
        // worker can ask without the game thread, which may not run while the game is in the background.
        bool gameInForeground() {
            const auto window = GetForegroundWindow();
            DWORD      processId = 0;
            return window && GetWindowThreadProcessId(window, &processId) != 0 && processId == GetCurrentProcessId();
        }
    }

    PushToTalk& PushToTalk::get() {
        // Heap allocated and never deleted, so no destructor joins the worker at process exit.
        static auto* instance = new PushToTalk();
        return *instance;
    }

    bool PushToTalk::start() {
        // Off unless a key is set; GameEvents adds the key sink only in that case too.
        if (Config::get().voice.pushToTalkKey == 0.0f) {
            spdlog::info("push_to_talk_disabled reason=no_key");
            return false;
        }
        if (running) {
            return true;
        }
        try {
            worker = std::thread(&PushToTalk::run, this);
        } catch (const std::system_error& argError) {
            spdlog::error("push_to_talk_disabled reason=thread_start_failed code={}", argError.code().value());
            return false;
        }
        running = true;
        spdlog::info("push_to_talk_ready key={} max_seconds={}", Config::get().voice.pushToTalkKey, Config::get().voice.maxSeconds);
        return true;
    }

    void PushToTalk::onKeyDown() {
        // Presses in menus and the chat are ignored, as the key may mean something else there. The
        // listener is chosen now, when the player starts speaking, and kept for the whole take. Speaking
        // interrupts the NPCs: replies the server has not delivered yet are cancelled now, so none of
        // them is heard after this take, even when it records nothing.
        if (!running || inputBlocked()) {
            return;
        }
        std::string problem;
        const auto  target = DialogueRequests::prepareTarget(problem);
        if (!target) {
            RE::DebugNotification(("CHIM: " + problem).c_str(), nullptr, false);
            return;
        }
        keyHeld = true;
        DialogueRequests::cancelRepliesForMicrophone();
        const auto       takeId = ++currentTake;
        const auto       maxLength = std::chrono::milliseconds(static_cast<long long>(Config::get().voice.maxSeconds * 1000.0f));
        std::stop_source olderUpload{std::nostopstate};
        {
            std::lock_guard lock(mutex);
            pending = Take{takeId, *target, maxLength};
            olderUpload = uploadStop;
        }
        wakeUp.notify_one();
        // An older take still uploading is now stale; stopping it frees the worker sooner.
        olderUpload.request_stop();
        spdlog::info("push_to_talk_pressed take={} listener={:08X} reason={}", takeId, target->listenerId, target->reason);
    }

    void PushToTalk::onKeyUp() {
        // Only the release of a press that started a take finishes it.
        if (!keyHeld) {
            return;
        }
        keyHeld = false;
        releasedTake = currentTake.load();
    }

    void PushToTalk::onMenuOpened(std::string_view argMenuName) {
        // The menus named here do not all pause the game, but each takes the player out of speaking to the NPC.
        auto* ui = RE::UI::GetSingleton();
        if (!ui) {
            return;
        }
        const bool takesOver = argMenuName == RE::DialogueMenu::MENU_NAME || argMenuName == RE::Console::MENU_NAME || argMenuName == RE::InventoryMenu::MENU_NAME ||
                               argMenuName == RE::ContainerMenu::MENU_NAME || argMenuName == RE::BarterMenu::MENU_NAME || argMenuName == RE::GiftMenu::MENU_NAME;
        const auto menu = ui->GetMenu(argMenuName);
        if (takesOver || (menu && menu->PausesGame())) {
            cancel("menu");
        }
    }

    void PushToTalk::cancel(const char* argReason) {
        // A new take ID makes every later step of the old take drop it, including a transcript already
        // on its way to the game thread. The upload is stopped without waiting for it.
        const auto       cancelledTake = currentTake.load();
        bool             active = false;
        std::stop_source upload{std::nostopstate};
        ++currentTake;
        keyHeld = false;
        {
            std::lock_guard lock(mutex);
            active = pending.has_value() || busy;
            pending.reset();
            upload = uploadStop;
        }
        upload.request_stop();
        if (active) {
            spdlog::info("push_to_talk_cancelled take={} reason={}", cancelledTake, argReason);
        }
    }

    void PushToTalk::run() {
        // One take at a time. A take that throws is logged and its hold released; the worker goes on.
        // First, once, the recording devices are listed in the log on this worker (never the game
        // thread), so the player can copy an ID for [Voice] MicrophoneDeviceId. It cannot throw.
        Microphone::logCaptureDevices(Config::get().voice.microphoneDeviceId);
        while (true) {
            Take take;
            {
                std::unique_lock lock(mutex);
                busy = false;
                wakeUp.wait(lock, [this]() { return pending.has_value(); });
                take = std::move(*pending);
                pending.reset();
                busy = true;
            }
            try {
                process(take);
            } catch (const std::exception& argError) {
                spdlog::error("push_to_talk_failed take={} error={}", take.id, argError.what());
                SpeakerManager::get().releaseMicrophone(take.id);
                notify(take.id, "Voice input failed.");
            }
        }
    }

    void PushToTalk::process(const Take& argTake) {
        // 1. Silence NPC voices and keep them silent until the text is sent (SpeakerManager hold).
        // 2. Record and transcribe.
        // 3. Queue the transcript. Delivery ends the hold and sends only from the engine main thread.
        //    Every other way out ends the hold here, so it never outlives its take.
        if (!isCurrent(argTake.id)) {
            return;
        }
        auto& speaker = SpeakerManager::get();
        if (!speaker.holdForMicrophone(argTake.id, QUIET_TIMEOUT)) {
            notify(argTake.id, "NPC voices did not stop in time; nothing was recorded.");
            return;
        }
        if (!isCurrent(argTake.id)) {
            speaker.releaseMicrophone(argTake.id);
            return;
        }
        const auto  text = listen(argTake);
        const auto* tasks = SKSE::GetTaskInterface();
        if (text && tasks) {
            tasks->AddTask([take = argTake, line = *text]() { get().deliver(take, line); });
            return;
        }
        speaker.releaseMicrophone(argTake.id);
    }

    std::optional<std::string> PushToTalk::listen(const Take& argTake) {
        // Recording ends when the key is released; a replaced or cancelled take, or one whose game window
        // left the foreground, is discarded at once. Reaching the limit with the key still down usually
        // means its release was lost (such as alt-tab), so that recording is discarded rather than sent.
        notify(argTake.id, "Listening...");
        bool       focusLost = false;
        const auto recording = Microphone::record(
            Config::get().voice.microphoneDeviceId,
            [this, &argTake, &focusLost]() {
                if (!isCurrent(argTake.id)) {
                    return Microphone::Control::DISCARD;
                }
                if (!gameInForeground()) {
                    focusLost = true;
                    return Microphone::Control::DISCARD;
                }
                watch(argTake.id);
                return releasedTake.load() == argTake.id ? Microphone::Control::FINISH : Microphone::Control::KEEP_RECORDING;
            },
            argTake.maxLength);
        if (focusLost) {
            spdlog::info("push_to_talk_discarded take={} reason=focus_lost", argTake.id);
            notify(argTake.id, "The game lost focus; that recording was discarded.");
            return std::nullopt;
        }
        if (!isCurrent(argTake.id) || recording.discarded) {
            spdlog::info("push_to_talk_discarded take={} reason=cancelled", argTake.id);
            return std::nullopt;
        }
        if (!recording.error.empty()) {
            notify(argTake.id, recording.error);
            return std::nullopt;
        }
        spdlog::info("push_to_talk_recorded take={} seconds={:.2f} peak={} limit={}", argTake.id, recording.seconds, recording.peak, recording.reachedLimit);
        if (recording.reachedLimit) {
            notify(argTake.id, std::format("The key was held for {} seconds; that recording was discarded.", argTake.maxLength.count() / 1000));
            return std::nullopt;
        }
        if (recording.seconds < std::chrono::duration<double>(MIN_RECORDING).count()) {
            notify(argTake.id, "Hold the key while you speak.");
            return std::nullopt;
        }
        if (recording.peak < SILENCE_PEAK) {
            notify(argTake.id, "Nothing was heard.");
            return std::nullopt;
        }

        // The upload is registered under the lock after the stale check, so a cancel either sees it
        // and stops it or happened before and is caught here. One more game-thread check now catches a
        // menu or focus loss that came with the key release (alt-tab); it stops the upload if needed.
        notify(argTake.id, "Transcribing...");
        lastWatch = {};
        watch(argTake.id);
        std::stop_source stop;
        {
            std::lock_guard lock(mutex);
            if (!isCurrent(argTake.id)) {
                return std::nullopt;
            }
            uploadStop = stop;
        }
        // While the upload blocks, a scoped observer polls only the Win32 foreground window. Focus
        // lost even once stops this upload and fails the take, even if it is regained before the
        // answer. It touches only this upload's own stop source and flag, so it cannot change a newer
        // take, and it is stopped and joined when the block ends (also if postWav throws).
        std::atomic<bool> uploadFocusLost = false;
        // The headers come from the take's frozen target and nothing later. Both are sent or neither:
        // the server needs both, and without them it transcribes exactly as for an older client.
        ApiClient::Headers uploadHeaders;
        if (Uuid::isValid(argTake.target.session.playthroughId)) {
            uploadHeaders = {{LISTENER_RID_HEADER, ReferenceResolver::toRid(argTake.target.listenerId)},
                             {PLAYTHROUGH_ID_HEADER, argTake.target.session.playthroughId}};
        }
        ApiResponse response;
        {
            std::jthread observer([&uploadFocusLost, stop](std::stop_token argStop) mutable {
                while (!argStop.stop_requested()) {
                    if (!gameInForeground()) {
                        uploadFocusLost = true;
                        stop.request_stop();
                        return;
                    }
                    std::this_thread::sleep_for(Microphone::POLL_INTERVAL);
                }
            });
            response = ApiClient::get().postWav(TRANSCRIBE_PATH, recording.wav, stop.get_token(), uploadHeaders);
        }
        {
            std::lock_guard lock(mutex);
            uploadStop = std::stop_source(std::nostopstate);
        }
        if (!isCurrent(argTake.id)) {
            spdlog::info("push_to_talk_discarded take={} reason=stale_transcript", argTake.id);
            return std::nullopt;
        }
        if (uploadFocusLost || !gameInForeground()) {
            spdlog::info("push_to_talk_discarded take={} reason=focus_lost", argTake.id);
            notify(argTake.id, "The game lost focus; your words were not sent.");
            return std::nullopt;
        }
        const auto& body = response.body;
        if (response.status != 200 || !body.is_object() || !body.contains("text") || !body["text"].is_string()) {
            // The server's error texts are written for the player; nothing else from the answer is shown.
            // Without one, ApiResponse::connected tells a server that is down from one that was too slow.
            const bool hasError = body.is_object() && body.contains("error") && body["error"].is_string();
            spdlog::warn("push_to_talk_transcribe_failed take={} status={} connected={} error={}", argTake.id, response.status, response.connected,
                hasError ? body["error"].get<std::string>() : response.error);
            if (hasError) {
                notify(argTake.id, Text::limit(body["error"].get<std::string>(), 200));
            } else if (!response.connected) {
                notify(argTake.id, "The CHIM server could not be reached.");
            } else if (response.status == 0) {
                notify(argTake.id, "The CHIM server did not answer in time.");
            } else {
                notify(argTake.id, "Speech recognition failed.");
            }
            return std::nullopt;
        }
        const auto text = Text::limit(body["text"].get<std::string>(), ChatView::MAX_LINE_LENGTH);
        // Only the length is logged: the words are the player's.
        spdlog::info("push_to_talk_transcribed take={} bytes={}", argTake.id, text.size());
        if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
            notify(argTake.id, "No words were recognised.");
            return std::nullopt;
        }
        return text;
    }

    void PushToTalk::deliver(const Take& argTake, const std::string& argText) {
        // The hold ends before the line is sent, so the reply can be heard. A take replaced or
        // cancelled while its text was on the way only ends its own hold (a newer take's is kept).
        // The last check before sending: the game must have focus and no blocking menu or chat may be
        // open, so a transcript never sends itself while the player is away.
        SpeakerManager::get().releaseMicrophone(argTake.id);
        if (!isCurrent(argTake.id)) {
            spdlog::info("push_to_talk_discarded take={} reason=stale_before_send", argTake.id);
            return;
        }
        // SKSE can run this task on a gameplay worker. Refuse before reading any live request data.
        if (!ActorCondition::onMainThread()) {
            spdlog::warn("push_to_talk_discarded take={} reason=off_main_thread_before_send", argTake.id);
            return;
        }
        const auto* main = RE::Main::GetSingleton();
        const bool  focusLost = !gameInForeground() || (main && !main->gameActive);
        if (focusLost || inputBlocked()) {
            spdlog::info("push_to_talk_discarded take={} reason={}", argTake.id, focusLost ? "focus_lost_before_send" : "menu_before_send");
            RE::DebugNotification(focusLost ? "CHIM: The game lost focus; your words were not sent." : "CHIM: A menu is open; your words were not sent.",
                nullptr, false);
            return;
        }
        if (!DialogueRequests::sendPlayerLine(argText, argTake.target)) {
            RE::DebugNotification(("CHIM: " + argTake.target.listenerName + " can no longer hear you; nothing was sent.").c_str(), nullptr, false);
        }
    }

    void PushToTalk::notify(std::uint64_t argTakeId, const std::string& argText) const {
        // The text is copied into the task; a take that is stale by then shows nothing.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return;
        }
        tasks->AddTask([argTakeId, message = "CHIM: " + argText]() {
            if (get().isCurrent(argTakeId)) {
                RE::DebugNotification(message.c_str(), nullptr, false);
            }
        });
    }

    void PushToTalk::watch(std::uint64_t argTakeId) {
        // At most one check in flight and one per WATCH_INTERVAL. gameActive is the engine's own flag
        // for the game window having focus.
        const auto now = std::chrono::steady_clock::now();
        if (now - lastWatch < WATCH_INTERVAL || watchPending.exchange(true)) {
            return;
        }
        lastWatch = now;
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            watchPending = false;
            return;
        }
        tasks->AddTask([argTakeId]() {
            auto& self = get();
            self.watchPending = false;
            if (!self.isCurrent(argTakeId)) {
                return;
            }
            const auto* main = RE::Main::GetSingleton();
            if (main && !main->gameActive) {
                self.cancel("focus_lost");
            } else if (inputBlocked()) {
                self.cancel("menu");
            }
        });
    }

    bool PushToTalk::inputBlocked() {
        // Menus that pause the game, the vanilla dialogue, item menus, the console and the chat window.
        auto* ui = RE::UI::GetSingleton();
        if (ChatView::isVisible() || !ui) {
            return true;
        }
        return ui->GameIsPaused() || ui->IsItemMenuOpen() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::Console::MENU_NAME);
    }
}
