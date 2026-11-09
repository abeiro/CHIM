// Push-to-talk. See PushToTalk.h. A take moves through: key down (listener chosen, pending server
// replies cancelled) -> NPC voices held quiet -> recording -> key up -> upload -> text handed to the
// input poll on the engine main thread -> hold released -> dialogue request.
// Any step drops a take that was replaced or cancelled meanwhile, or whose game window lost focus.

#include "features/dialogue/PushToTalk.h"

#include "audio/Microphone.h"
#include "core/Config.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "features/references/ReferenceResolver.h"
#include "features/narrator/NarratorDialogue.h"
#include "features/speech/SpeakerManager.h"
#include "net/ApiClient.h"
#include "skyrim/ActorCondition.h"
#include "ui/ChatView.h"

#include <Windows.h>

#include <format>

namespace chim {
    // Plain Win32 so the worker can check even while the game thread is suspended.
    bool PushToTalk::gameInForeground() {
        const auto window = GetForegroundWindow();
        DWORD      processId = 0;
        return window && GetWindowThreadProcessId(window, &processId) != 0 && processId == GetCurrentProcessId();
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
        if (!running) {
            spdlog::info("push_to_talk_press_refused reason=not_running");
            return;
        }
        if (!ActorCondition::onMainThread()) {
            spdlog::info("push_to_talk_press_refused reason=press_thread");
            return;
        }
        if (inputBlocked()) {
            spdlog::info("push_to_talk_press_refused reason=ui_blocked");
            return;
        }
        const auto previousTake = cancel("new_take");
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        std::optional<NarratorDialogue::Turn> narrator;
        std::optional<DialogueTarget> target;
        if (session && NarratorDialogue::isTarget(*session)) {
            narrator = NarratorDialogue::begin(*session);
            if (!narrator) {
                spdlog::info("push_to_talk_press_refused reason=narrator_unavailable");
                RE::DebugNotification("CHIM: Select a ready narrator before speaking.", nullptr, false);
                return;
            }
        } else {
            std::string problem;
            target = DialogueRequests::prepareTarget(problem, true);
            if (!target) {
                RE::DebugNotification(("CHIM: " + problem).c_str(), nullptr, false);
                return;
            }
            DialogueRequests::cancelRepliesForMicrophone();
        }
        std::uint64_t    takeId = 0;
        const auto       maxLength = std::chrono::milliseconds(static_cast<long long>(Config::get().voice.maxSeconds * 1000.0f));
        {
            std::lock_guard lock(mutex);
            if (!isCurrent(previousTake)) {
                return;
            }
            takeId = ++currentTake;
            heldTake = takeId;
            pending = Take{takeId, target.value_or(DialogueTarget{}), std::move(narrator), maxLength};
            transcript.reset();
            notice.clear();
        }
        wakeUp.notify_all();
        if (target) {
            spdlog::info("push_to_talk_pressed take={} listener={:08X} reason={}", takeId, target->listenerId, target->reason);
        } else {
            spdlog::info("push_to_talk_pressed take={} mode=narrator", takeId);
        }
    }

    void PushToTalk::onKeyUp() {
        // Only the release of a press that started a take finishes it.
        std::lock_guard lock(mutex);
        if (heldTake != 0) {
            releasedTake = heldTake;
            heldTake = 0;
        }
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

    std::uint64_t PushToTalk::cancel(const char* argReason) {
        // A new take ID makes every later step of the old take drop it, including a transcript already
        // on its way to the game thread. The upload is stopped without waiting for it.
        std::uint64_t    cancelledTake = 0;
        bool             active = false;
        std::stop_source upload{std::nostopstate};
        {
            std::lock_guard lock(mutex);
            cancelledTake = currentTake++;
            active = pending.has_value() || transcript.has_value() || (activeTake != 0 && activeTake == cancelledTake);
            heldTake = 0;
            pending.reset();
            transcript.reset();
            notice.clear();
            upload = uploadStop;
        }
        wakeUp.notify_all();
        upload.request_stop();
        if (active) {
            spdlog::info("push_to_talk_cancelled take={} reason={}", cancelledTake, argReason);
        }
        return cancelledTake + 1;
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
                activeTake = 0;
                wakeUp.wait(lock, [this]() { return pending.has_value(); });
                take = std::move(*pending);
                pending.reset();
                activeTake = take.id;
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
        // 3. Publish one transcript. The input poll ends the hold before sending. If the poll
        //    stalls, this worker clears the slot and releases the hold at the deadline.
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
        auto text = listen(argTake);
        if (text) {
            std::unique_lock lock(mutex);
            if (isCurrent(argTake.id)) {
                const auto expires = std::chrono::steady_clock::now() + DELIVERY_TIMEOUT;
                transcript.emplace(Transcript{argTake, std::move(*text), expires});
                if (!wakeUp.wait_until(lock, expires, [this, id = argTake.id]() { return !transcript || !isCurrent(id); })) {
                    transcript.reset();
                    spdlog::warn("push_to_talk_discarded take={} reason=input_poll_timeout", argTake.id);
                }
            }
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
        if (argTake.narrator && !ChatView::narratorAdmissionCurrent(argTake.narrator->admission)) {
            return std::nullopt;
        }

        // The upload is registered under the lock after the stale check, so a cancel either sees it
        // and stops it or happened before and is caught here. The input poll keeps checking focus and
        // menus during the upload.
        notify(argTake.id, "Transcribing...");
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
            response = ApiClient::get().postWav(argTake.narrator ? NarratorDialogue::TRANSCRIBE_PATH : TRANSCRIBE_PATH, recording.wav, stop.get_token(), uploadHeaders);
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

    void PushToTalk::onInputPoll() {
        if (!running || !ActorCondition::onMainThread()) {
            return;
        }
        std::optional<Transcript> completed;
        std::string              message;
        std::uint64_t            takeId;
        bool                     active;
        {
            std::lock_guard lock(mutex);
            takeId = currentTake.load();
            active = pending.has_value() || (activeTake != 0 && activeTake == takeId);
            completed.swap(transcript);
            message.swap(notice);
        }
        if (completed) {
            wakeUp.notify_all();
            // Release only this take's hold before a reply can arrive.
            SpeakerManager::get().releaseMicrophone(completed->take.id);
        }
        if (!message.empty() && isCurrent(takeId)) {
            RE::DebugNotification(message.c_str(), nullptr, false);
        }
        if (!active && !completed) {
            return;
        }

        const auto* main = RE::Main::GetSingleton();
        const bool  focusLost = !gameInForeground() || (main && !main->gameActive);
        if (focusLost || inputBlocked()) {
            cancel(focusLost ? "focus_lost" : "menu");
            return;
        }
        if (!completed || !isCurrent(completed->take.id) || std::chrono::steady_clock::now() >= completed->expires) {
            return;
        }
        const auto& take = completed->take;
        if (take.narrator) {
            if (!NarratorDialogue::sendLine(*take.narrator, std::move(completed->text))) {
                RE::DebugNotification("CHIM: The narrator changed. Nothing was sent.", nullptr, false);
            }
            return;
        }
        if (!DialogueRequests::sendPlayerLine(completed->text, take.target, take.id)) {
            RE::DebugNotification(("CHIM: " + take.target.listenerName + " can no longer hear you; nothing was sent.").c_str(), nullptr, false);
        }
    }

    std::optional<bool> PushToTalk::postVoice(std::uint64_t argTakeId, nlohmann::json argBody,
        ApiClient::Callback argCallback, const LoadSession& argSession, const std::string& argChainId) {
        if (!gameInForeground()) {
            return std::nullopt;
        }
        std::lock_guard lock(mutex);
        if (!isCurrent(argTakeId) || !LoadEpoch::matches(argSession)) {
            return std::nullopt;
        }
        SpeakerManager::get().setReadingChain(argChainId);
        return ApiClient::get().post(DialogueRequests::REQUEST_PATH, std::move(argBody), std::move(argCallback), argSession.localEpoch);
    }

    void PushToTalk::notify(std::uint64_t argTakeId, const std::string& argText) {
        std::lock_guard lock(mutex);
        if (isCurrent(argTakeId)) {
            notice = "CHIM: " + argText;
        }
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
