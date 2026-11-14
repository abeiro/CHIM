// Private narrator turns. See NarratorDialogue.h. Object turns freeze their entry and binding when they
// begin; engine reads happen only on the game thread, and network or audio callbacks use plain witnesses.
#include "features/dialogue/DialogueRequests.h"
#include "features/narrator/NarratorDialogue.h"
#include "features/narrator/NarratorObject.h"

#include "audio/WavData.h"
#include "core/Text.h"
#include "features/context/ContextEvents.h"
#include "features/trading/ConfirmedTrading.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/WorldObservation.h"
#include "features/speech/SpeakerManager.h"
#include "ui/ChatView.h"
#include "net/ApiClient.h"

#include <Windows.h>
#include <wincrypt.h>

namespace chim {
    namespace {
        using Operation = NarratorCheckpoint::Operation;
        using Manifest = NarratorCheckpoint::Manifest;
        using Addressee = NarratorDialogue::Addressee;
        using Json = nlohmann::json;

        constexpr auto PATH = "/api/v1/narrator/checkpoint";
        constexpr auto MESSAGE_PATH = "/api/v1/messages/";
        constexpr std::size_t MAX_AUDIO = 4 * 1024 * 1024;
        std::atomic<std::uint64_t> targetEpoch{0};

        struct PendingReply {
            Operation operation;
            std::string id;
            std::uint64_t admission;
            Addressee addressee;
            bool fetching = false;
        };

        // Plain IDs of the addressed object and the checkpoint generation of its newest turn. Event
        // callbacks on any thread compare these; they never look up the object itself.
        struct ObjectWitness {
            LoadSession session;
            std::uint64_t generation;
            std::uint32_t reference;
            std::uint32_t base;
        };

        std::mutex pendingMutex;
        std::optional<PendingReply> pending;
        std::uint64_t statusEpoch = 0;
        std::uint64_t statusTake = 0;
        std::string statusText;
        // Guarded by pendingMutex. The object id counts only while targetEpoch names the same load.
        std::string targetObjectId;
        std::optional<ObjectWitness> objectWitness;

        std::string field(const Json& argBody, const std::string& argField) {
            if (argBody.is_object()) {
                const auto value = argBody.find(argField);
                if (value != argBody.end() && value->is_string()) {
                    return value->get<std::string>();
                }
            }
            return {};
        }

        // Each response must echo the frozen identifiers; never use whichever load is current later.
        bool matches(const Json& argBody, const Operation& argOperation, std::string_view argId) {
            return argBody.is_object() && argBody.contains("parent") && argBody.contains("operation_id") &&
                   (argOperation.parent.empty() ? argBody["parent"].is_null() : field(argBody, "parent") == argOperation.parent) &&
                   (argId.empty() ? argBody["operation_id"].is_null() : field(argBody, "operation_id") == argId) &&
                   field(argBody, "session_id") == argOperation.session.sessionId &&
                   field(argBody, "playthrough_id") == argOperation.session.playthroughId &&
                   NarratorCheckpoint::current(argOperation);
        }

        // Only capture notices carry a take ID. Other narrator statuses belong to their operation.
        void setStatus(const Operation& argOperation, std::string_view argText, std::uint64_t argTake = 0) {
            std::lock_guard lock(pendingMutex);
            if (NarratorCheckpoint::current(argOperation)) {
                statusEpoch = argOperation.session.localEpoch;
                statusTake = argTake;
                statusText = argText;
            }
        }

        // The display name of one entry; empty when the entry or its name is missing.
        std::string entryName(const Json& argNarrators, const std::string& argId) {
            const auto entry = argNarrators.find(argId);
            if (entry == argNarrators.end() || !entry->is_object()) {
                return {};
            }
            const auto settings = entry->find("settings");
            return settings == entry->end() ? std::string() : field(*settings, "name");
        }

        // The selection may be null when only bound objects exist. Every entry, its optional binding and the
        // optional history of one addressed object are bounded and checked before anything is kept.
        std::optional<Manifest> manifestOf(const Json& argBody) {
            if (!argBody.is_object()) {
                return std::nullopt;
            }
            const auto token = field(argBody, "token");
            const auto selected = argBody.find("selected");
            const auto narrators = argBody.find("narrators");
            const auto history = argBody.find("history");
            if (!Uuid::isValid(token) || selected == argBody.end() || (!selected->is_null() && !selected->is_string()) ||
                narrators == argBody.end() || !narrators->is_object() || narrators->size() > 32 ||
                history == argBody.end() || !history->is_array() || history->size() > 32) {
                return std::nullopt;
            }
            for (const auto& [id, entry] : narrators->items()) {
                const auto name = entryName(*narrators, id);
                const bool bound = entry.is_object() && entry.contains("object");
                if (!Uuid::isValid(id) || !Uuid::isValid(field(entry, "definition_id")) || name.empty() || name.size() > 120 ||
                    (bound && (!entry["object"].is_object() || entry["object"].size() != 4))) {
                    return std::nullopt;
                }
            }
            Manifest manifest{token, {}, {}, {}, *narrators, *history, {}, Json::array()};
            if (selected->is_string()) {
                // An object entry can never be the selected narrator.
                manifest.narratorId = selected->get<std::string>();
                const auto entry = narrators->find(manifest.narratorId);
                if (entry == narrators->end() || entry->contains("object")) {
                    return std::nullopt;
                }
                manifest.definitionId = field(*entry, "definition_id");
                manifest.name = entryName(*narrators, manifest.narratorId);
            }
            const auto addressed = argBody.find("addressed_id");
            if (addressed != argBody.end()) {
                const auto addressedHistory = argBody.find("addressed_history");
                const auto entry = addressed->is_string() ? narrators->find(addressed->get<std::string>()) : narrators->end();
                if (entry == narrators->end() || !entry->contains("object") || addressedHistory == argBody.end() ||
                    !addressedHistory->is_array() || addressedHistory->size() > 32) {
                    return std::nullopt;
                }
                manifest.addressedId = addressed->get<std::string>();
                manifest.addressedHistory = *addressedHistory;
            }
            return manifest;
        }

        // The entry a turn addresses in a manifest: the selected narrator when argObject is empty,
        // otherwise that bound object with its exact binding.
        std::optional<Addressee> addresseeOf(const Manifest& argManifest, const std::string& argObject) {
            if (argObject.empty()) {
                if (argManifest.narratorId.empty()) {
                    return std::nullopt;
                }
                return Addressee{argManifest.narratorId, argManifest.definitionId, nullptr};
            }
            const auto entry = argManifest.narrators.find(argObject);
            if (entry == argManifest.narrators.end() || !entry->is_object() || !entry->contains("object")) {
                return std::nullopt;
            }
            return Addressee{argObject, field(*entry, "definition_id"), entry->at("object")};
        }

        // A child still speaks with the frozen entry, definition and binding, and the selection did not move.
        bool speaksAs(const Manifest& argChild, const Manifest& argApplied, const Addressee& argAddressee) {
            const auto speaker = addresseeOf(argChild, argAddressee.object.is_null() ? std::string() : argAddressee.narratorId);
            return speaker && speaker->narratorId == argAddressee.narratorId && speaker->definitionId == argAddressee.definitionId &&
                   speaker->object == argAddressee.object && argChild.narratorId == argApplied.narratorId;
        }

        // A refusal before any operation exists, kept for the next chat opening of the same load.
        void noteStatus(const LoadSession& argSession, std::string_view argText) {
            std::lock_guard lock(pendingMutex);
            if (LoadEpoch::matches(argSession)) {
                statusEpoch = argSession.localEpoch;
                statusTake = 0;
                statusText = argText;
            }
        }

        Json request(const Operation& argOperation, const char* argAction, const std::string& argId = {}) {
            Json body{{"action", argAction}, {"playthrough_id", argOperation.session.playthroughId},
                {"session_id", argOperation.session.sessionId}, {"parent", argOperation.parent.empty() ? Json(nullptr) : Json(argOperation.parent)}};
            if (!argId.empty()) {
                body["operation_id"] = argId;
            }
            return body;
        }

        void discardReply(const Operation& argOperation, const std::string& argId) {
            std::lock_guard lock(pendingMutex);
            if (pending && pending->id == argId && pending->operation.session == argOperation.session) {
                pending.reset();
            }
        }

        std::shared_ptr<const WavData> parseAudio(const Json& argBody) {
            const auto audio = field(argBody, "audio");
            if (audio.empty() || audio.size() > ((MAX_AUDIO + 2) / 3) * 4) {
                return {};
            }
            DWORD size = 0;
            if (!CryptStringToBinaryA(audio.data(), static_cast<DWORD>(audio.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                    nullptr, &size, nullptr, nullptr) || size == 0 || size > MAX_AUDIO) {
                return {};
            }
            std::string bytes(size, '\0');
            if (!CryptStringToBinaryA(audio.data(), static_cast<DWORD>(audio.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                    reinterpret_cast<BYTE*>(bytes.data()), &size, nullptr, nullptr)) {
                return {};
            }
            bytes.resize(size);
            std::string error;
            const auto wav = WavData::parse(std::move(bytes), error);
            return wav && wav->durationSeconds() <= 30.0 ? wav : nullptr;
        }

        void present(const PendingReply& argReply, const ApiResponse& argResponse) {
            const auto& operation = argReply.operation;
            if (!ChatView::narratorAdmissionCurrent(argReply.admission)) {
                return;
            }
            if (argResponse.status != 200 || !matches(argResponse.body, operation, argReply.id)) {
                setStatus(operation, "The narrator reply is no longer available.");
                return;
            }
            auto child = manifestOf(argResponse.body);
            const auto text = field(argResponse.body, "reply");
            // The server names the entry that spoke. It must be the frozen addressee, never the current selection.
            if (!child || child->token == operation.parent || field(argResponse.body, "narrator_id") != argReply.addressee.narratorId ||
                !speaksAs(*child, *operation.applied, argReply.addressee) || text.empty() || text.size() > 1024) {
                return;
            }
            const auto wav = parseAudio(argResponse.body);
            if (!wav || !NarratorCheckpoint::current(operation)) {
                setStatus(operation, "The narrator audio is unavailable.");
                return;
            }
            SpeechLine line;
            line.text = text;
            line.utteranceId = argReply.id;
            line.originEpoch = operation.session.localEpoch;
            line.microphoneEpoch = SpeakerManager::get().microphoneEpoch();
            line.narrator = NarratorPresentation{entryName(child->narrators, argReply.addressee.narratorId), wav, argReply.admission,
                [operation, admission = argReply.admission]() {
                    return NarratorCheckpoint::current(operation) && ChatView::narratorAdmissionCurrent(admission);
                }};
            line.onEnded = [operation, admission = argReply.admission, child = std::move(*child)](SpeechOutcome argOutcome) {
                if (argOutcome == SpeechOutcome::OUTPUT_COMPLETED) {
                    ChatView::withNarratorAdmission(admission, false, [&]() { return NarratorCheckpoint::apply(operation, child); });
                } else {
                    setStatus(operation, "The narrator reply could not be played.");
                }
            };
            if (!SpeakerManager::get().say(std::move(line))) {
                setStatus(operation, "The narrator reply could not be queued for playback.");
            }
        }

        // Capture only plain location values, and only when the caller is on the engine thread.
        Json currentScene() {
            if (!ActorCondition::onMainThread()) {
                return nullptr;
            }
            const auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player) {
                return nullptr;
            }
            const auto snapshot = WorldObservation::read(player->GetCurrentLocation(), player->GetParentCell());
            auto scene = ContextEvents::locationJson(snapshot);
            scene.erase("location_rid");
            scene.erase("cell_rid");
            for (const auto* key : {"name", "hold"}) {
                if (scene.contains(key)) {
                    scene[key] = Text::limit(scene[key].get<std::string>(), 256);
                }
            }
            return scene.empty() ? Json(nullptr) : std::move(scene);
        }

        // Requests the reply of the turn's frozen addressee; an object repeats its exact binding.
        bool generate(NarratorDialogue::Turn argTurn, Json argScene, bool argCommentary = false, bool argVoice = false) {
            const auto& operation = argTurn.checkpoint;
            const auto admission = argTurn.admission;
            if (!operation.applied || !NarratorCheckpoint::current(operation) || !ChatView::narratorAdmissionCurrent(admission)) {
                return false;
            }
            const auto id = Uuid::random();
            auto body = request(operation, "generate", id);
            body["narrator_id"] = argTurn.addressee.narratorId;
            if (!argTurn.addressee.object.is_null()) {
                body["object"] = argTurn.addressee.object;
            }
            if (argCommentary) {
                body["commentary"] = true;
            }
            if (!argScene.is_null()) {
                body["scene"] = std::move(argScene);
            }
            {
                std::lock_guard lock(pendingMutex);
                if (!NarratorCheckpoint::current(operation)) {
                    return false;
                }
                pending = PendingReply{operation, id, admission, argTurn.addressee};
            }
            const auto post = [&]() {
                if (argVoice && (!NarratorDialogue::isTarget(operation.session) || !NarratorCheckpoint::current(operation))) {
                    return false;
                }
                return ApiClient::get().post(PATH, std::move(body), [operation, id](const ApiResponse& argResponse) {
                    if (argResponse.status != 202) {
                        discardReply(operation, id);
                        setStatus(operation, "The narrator model or voice is unavailable.");
                    }
                }, operation.session.localEpoch);
            };
            const auto queued = argVoice ? ChatView::withNarratorAdmission(admission, true, post) : post();
            if (!queued) {
                discardReply(operation, id);
            }
            return queued;
        }

        bool mutate(const LoadSession& argSession, const char* argAction, std::string argNarrator, std::string_view argExpectedParent, Json argSettings = {},
            Json argObject = nullptr) {
            if (!Uuid::isValid(argNarrator)) {
                return false;
            }
            const auto operation = NarratorCheckpoint::begin(argSession, true, argExpectedParent);
            if (!operation) {
                return false;
            }
            setStatus(*operation, {});
            SpeakerManager::get().stopObsoleteNarrator();
            if (!operation->parent.empty() && !operation->applied) {
                NarratorCheckpoint::abandon(*operation);
                return false;
            }
            const auto id = Uuid::random();
            auto body = request(*operation, argAction, id);
            body["narrator_id"] = std::move(argNarrator);
            if (!argSettings.is_null()) {
                body["settings"] = std::move(argSettings);
            }
            if (!argObject.is_null()) {
                body["object"] = std::move(argObject);
            }
            const auto queued = ApiClient::get().post(PATH, std::move(body), [operation = *operation, id](const ApiResponse& argResponse) {
                if (argResponse.status == 200 && matches(argResponse.body, operation, id)) {
                    if (auto child = manifestOf(argResponse.body)) {
                        if (NarratorCheckpoint::apply(operation, std::move(*child))) {
                            return;
                        }
                    }
                }
                setStatus(operation, "The narrator change could not be saved.");
                NarratorCheckpoint::abandon(operation);
            }, argSession.localEpoch);
            if (!queued) {
                NarratorCheckpoint::abandon(*operation);
            }
            return queued;
        }
    }

    void NarratorDialogue::onLoad(const LoadSession& argSession) {
        if (NarratorCheckpoint::view(argSession)) {
            return;
        }
        const auto operation = NarratorCheckpoint::begin(argSession, true);
        if (!operation) {
            return;
        }
        if (operation->parent.empty()) {
            NarratorCheckpoint::abandon(*operation);
            return;
        }
        const auto queued = ApiClient::get().post(PATH, request(*operation, "resolve"), [operation = *operation](const ApiResponse& argResponse) {
            if (argResponse.status == 200 && matches(argResponse.body, operation, {})) {
                if (auto saved = manifestOf(argResponse.body)) {
                    setStatus(operation, {});
                    if (NarratorCheckpoint::restore(operation, std::move(*saved))) {
                        return;
                    }
                }
            }
            setStatus(operation, "The saved narrator is unavailable. Reopen chat to retry.");
            NarratorCheckpoint::abandon(operation);
        }, argSession.localEpoch);
        if (!queued) {
            NarratorCheckpoint::abandon(*operation);
        }
    }

    // Uses the existing pending reply; no new narrator state.
    bool NarratorDialogue::hasPendingReply() {
        std::lock_guard lock(pendingMutex);
        return pending && NarratorCheckpoint::current(pending->operation);
    }

    void NarratorDialogue::onMessageAvailable(const Json& argFrame) {
        if (field(argFrame, "message_type") != "narrator" || !argFrame.contains("message_id") ||
            !argFrame["message_id"].is_number_integer()) {
            return;
        }
        const auto epoch = LoadEpoch::ready();
        if (epoch == 0) {
            return;
        }
        const auto id = argFrame["message_id"].get<std::int64_t>();
        if (id < 1) {
            return;
        }
        ApiClient::get().get(MESSAGE_PATH + std::to_string(id), [epoch](const ApiResponse& argResponse) {
            if (argResponse.status != 200 || !argResponse.body.is_object() || !argResponse.body.contains("payload")) {
                return;
            }
            const auto& notice = argResponse.body["payload"];
            std::optional<PendingReply> reply;
            {
                std::lock_guard lock(pendingMutex);
                if (!pending || pending->fetching || pending->operation.session.localEpoch != epoch ||
                    field(notice, "session_id") != pending->operation.session.sessionId ||
                    field(notice, "playthrough_id") != pending->operation.session.playthroughId ||
                    field(notice, "operation_id") != pending->id || !NarratorCheckpoint::current(pending->operation)) {
                    return;
                }
                pending->fetching = true;
                reply = *pending;
            }
            if (field(notice, "outcome") != "ready") {
                discardReply(reply->operation, reply->id);
                setStatus(reply->operation, "The narrator could not prepare a reply.");
                return;
            }
            const auto body = request(reply->operation, "reply", reply->id);
            if (!ApiClient::get().post(PATH, body, [reply = *reply](const ApiResponse& argResult) {
                    present(reply, argResult);
                    discardReply(reply.operation, reply.id);
                }, epoch)) {
                discardReply(reply->operation, reply->id);
            }
        }, epoch);
    }

    void NarratorDialogue::cancel(const LoadSession& argSession) {
        {
            std::lock_guard lock(pendingMutex);
            NarratorCheckpoint::cancel(argSession);
            if (pending && pending->operation.session == argSession) {
                pending.reset();
            }
        }
        SpeakerManager::get().stopObsoleteNarrator();
    }

    void NarratorDialogue::setTarget(const LoadSession& argSession, bool argNarrator, std::string argObject) {
        if (!LoadEpoch::matches(argSession)) {
            return;
        }
        bool changed;
        {
            std::lock_guard lock(pendingMutex);
            const auto previous = targetEpoch.load() == argSession.localEpoch ? targetObjectId : std::string();
            if (!argNarrator) {
                argObject.clear();
            }
            changed = previous != argObject;
            targetObjectId = std::move(argObject);
            targetEpoch = argNarrator ? argSession.localEpoch : 0;
            if (changed) {
                objectWitness.reset();
            }
        }
        // Entering, leaving or switching an object retires the previous turn, its queued reply and playback.
        if (changed) {
            cancel(argSession);
        }
    }

    bool NarratorDialogue::isTarget(const LoadSession& argSession) {
        return targetEpoch.load() == argSession.localEpoch && LoadEpoch::matches(argSession);
    }

    std::string NarratorDialogue::targetObject(const LoadSession& argSession) {
        std::lock_guard lock(pendingMutex);
        return isTarget(argSession) ? targetObjectId : std::string();
    }

    // A same-token resolve fills only this object's view; a later turn, target or load discards the answer.
    bool NarratorDialogue::refreshObjectHistory(const LoadSession& argSession, const std::string& argObject,
        std::string_view argExpectedParent) {
        const auto view = NarratorCheckpoint::view(argSession);
        const auto addressee = view ? addresseeOf(*view, argObject) : std::nullopt;
        if (argObject.empty() || !addressee || targetObject(argSession) != argObject) {
            return false;
        }
        const auto operation = NarratorCheckpoint::begin(argSession, false, argExpectedParent,
            argObject + "/" + addressee->definitionId, true);
        if (!operation) {
            return false;
        }
        auto body = request(*operation, "resolve");
        body["addressed_id"] = argObject;
        const auto queued = ApiClient::get().post(PATH, std::move(body),
            [operation = *operation, object = argObject, addressee = *addressee](const ApiResponse& argResponse) {
                if (argResponse.status == 200 && matches(argResponse.body, operation, {}) &&
                    targetObject(operation.session) == object) {
                    auto refreshed = manifestOf(argResponse.body);
                    if (refreshed && refreshed->addressedId == object &&
                        speaksAs(*refreshed, *operation.applied, addressee) &&
                        NarratorCheckpoint::refresh(operation, std::move(*refreshed))) {
                        setStatus(operation, {});
                        ChatView::refreshObjectHistory(operation.session.localEpoch, operation.parent, object);
                        return;
                    }
                }
                setStatus(operation, "The object's saved history is unavailable. Reopen chat to retry.");
                NarratorCheckpoint::abandon(operation);
            }, argSession.localEpoch);
        if (!queued) {
            setStatus(*operation, "The object's saved history could not be queued. Reopen chat to retry.");
            NarratorCheckpoint::abandon(*operation);
        }
        return queued;
    }

    // Plain comparisons only: event sources may call this from worker threads during cell and container work.
    void NarratorDialogue::onObjectChanged(std::uint32_t argReference, std::uint32_t argBase) {
        bool cancelled = false;
        {
            std::lock_guard lock(pendingMutex);
            if (!objectWitness || ((argReference == 0 || argReference != objectWitness->reference) &&
                                      (argBase == 0 || argBase != objectWitness->base))) {
                return;
            }
            cancelled = NarratorCheckpoint::cancelGeneration(objectWitness->session, objectWitness->generation);
            if (cancelled && pending && pending->operation.session == objectWitness->session) {
                pending.reset();
            }
            objectWitness.reset();
        }
        if (cancelled) {
            SpeakerManager::get().stopObsoleteNarrator();
            spdlog::info("narrator_object_turn_cancelled reason=object_changed");
        }
    }

    std::string NarratorDialogue::status(const LoadSession& argSession) {
        std::lock_guard lock(pendingMutex);
        return statusEpoch == argSession.localEpoch ? std::string(statusText) : std::string();
    }

    std::optional<NarratorDialogue::Turn> NarratorDialogue::begin(const LoadSession& argSession, std::string_view argExpectedTarget) {
        return beginTurn(argSession, argExpectedTarget, ChatView::narratorAdmission(), false);
    }

    // Freeze the press's admission without substituting a newer foreground or load.
    std::optional<NarratorDialogue::Turn> NarratorDialogue::beginVoice(const LoadSession& argSession, std::uint64_t argAdmission) {
        return beginTurn(argSession, {}, argAdmission, true);
    }

    // An object turn first confirms, on the game thread and before any admission lock, that its exact
    // object is in reach. The turn then freezes the entry, definition and binding from the applied manifest.
    std::optional<NarratorDialogue::Turn> NarratorDialogue::beginTurn(const LoadSession& argSession, std::string_view argExpectedTarget,
        std::uint64_t argAdmission, bool argVoice) {
        noteStatus(argSession, {});
        // A voice take follows the target. A typed line or commentary names its entry, and becomes an object
        // turn only when it names the addressed object; any other name must be the selected narrator.
        const auto targeted = targetObject(argSession);
        const bool namesObject = argExpectedTarget.substr(0, argExpectedTarget.find('/')) == targeted;
        const auto object = argExpectedTarget.empty() || namesObject ? targeted : std::string();
        std::string expected(argExpectedTarget);
        std::optional<NarratorObject::Located> located;
        if (!object.empty()) {
            const auto view = NarratorCheckpoint::view(argSession);
            const auto addressee = view ? addresseeOf(*view, object) : std::nullopt;
            if (!addressee || (!expected.empty() && expected != object + "/" + addressee->definitionId)) {
                return std::nullopt;
            }
            expected = object + "/" + addressee->definitionId;
            located = NarratorObject::locate(addressee->object, argVoice ? nullptr : ChatView::objectSelection());
            if (!located) {
                noteStatus(argSession, "The object is out of reach. Look at it or hold it, then try again.");
                spdlog::info("narrator_object_turn_refused reason=not_in_reach voice={}", argVoice);
                return std::nullopt;
            }
        }
        std::optional<Operation> operation;
        ChatView::withNarratorAdmission(argAdmission, argVoice, [&]() {
            if (!LoadEpoch::matches(argSession) || (argVoice && !isTarget(argSession))) {
                return false;
            }
            operation = NarratorCheckpoint::begin(argSession, false, {}, expected, !object.empty());
            return operation.has_value();
        });
        if (operation) {
            setStatus(*operation, {});
            SpeakerManager::get().stopObsoleteNarrator();
        }
        auto addressee = operation && operation->applied ? addresseeOf(*operation->applied, object) : std::nullopt;
        if (!addressee) {
            return std::nullopt;
        }
        if (located) {
            {
                std::lock_guard lock(pendingMutex);
                if (targetObjectId != object) {
                    return std::nullopt;
                }
                objectWitness = ObjectWitness{argSession, operation->generation, located->reference, located->base};
            }
            // The event watcher is now installed. Re-read outside the lock so an event between the
            // first read and registration cannot admit a vanished object; later events hit the watcher.
            const auto confirmed = NarratorObject::locate(addressee->object, argVoice ? nullptr : ChatView::objectSelection());
            if (!confirmed || confirmed->reference != located->reference || confirmed->base != located->base) {
                onObjectChanged(located->reference, located->base);
                noteStatus(argSession, "The object is no longer available. Look at it or hold it, then try again.");
                return std::nullopt;
            }
        }
        return Turn{std::move(*operation), argAdmission, std::move(*addressee)};
    }

    // An owned-state check for capture and transcription, with no engine scene or actor lookup.
    bool NarratorDialogue::voiceCurrent(const Turn& argTurn) {
        return isTarget(argTurn.checkpoint.session) && NarratorCheckpoint::current(argTurn.checkpoint) &&
            ChatView::narratorVoiceAdmissionCurrent(argTurn.admission);
    }

    // Keep the capture notice attached to the take that produced it.
    void NarratorDialogue::voiceStatus(const Turn& argTurn, std::uint64_t argTake, std::string_view argText) {
        if (voiceCurrent(argTurn)) {
            setStatus(argTurn.checkpoint, argText, argTake);
        }
    }

    // Retirement cannot clear a newer take's notice or an unrelated operation's status.
    void NarratorDialogue::retireVoiceStatus(std::uint64_t argTake) {
        std::lock_guard lock(pendingMutex);
        if (argTake != 0 && statusTake == argTake) {
            statusTake = 0;
            statusText.clear();
        }
    }

    bool NarratorDialogue::sendLine(Turn argTurn, std::string argText) {
        return sendInput(std::move(argTurn), std::move(argText), {});
    }

    bool NarratorDialogue::sendVoice(Turn argTurn, std::string argText, VoiceCommit argCommit) {
        return argCommit && sendInput(std::move(argTurn), std::move(argText), std::move(argCommit));
    }

    // Voice deliberately omits scene. Input applies under the original admission before generating.
    bool NarratorDialogue::sendInput(Turn argTurn, std::string argText, VoiceCommit argCommit) {
        DialogueRequests::invalidateCompanionComment();
        ConfirmedTrading::get().cancelPending("narrator_line");
        const bool voice = static_cast<bool>(argCommit);
        auto& operation = argTurn.checkpoint;
        if (!operation.applied || argText.empty() || !NarratorCheckpoint::current(operation) ||
            !ChatView::narratorAdmissionCurrent(argTurn.admission)) {
            return false;
        }
        const auto id = Uuid::random();
        auto body = request(operation, "input", id);
        body["narrator_id"] = argTurn.addressee.narratorId;
        if (!argTurn.addressee.object.is_null()) {
            body["object"] = argTurn.addressee.object;
        }
        body["text"] = std::move(argText);
        const auto epoch = operation.session.localEpoch;
        auto scene = voice ? Json(nullptr) : currentScene();
        const auto admission = argTurn.admission;
        const auto post = [&]() {
            if (voice && (!isTarget(operation.session) || !NarratorCheckpoint::current(operation))) {
                return false;
            }
            return ApiClient::get().post(PATH, std::move(body),
                [operation = std::move(operation), id, admission, addressee = std::move(argTurn.addressee), scene = std::move(scene),
                    commit = std::move(argCommit)](const ApiResponse& argResponse) mutable {
                    if (argResponse.status != 200 || !matches(argResponse.body, operation, id)) {
                        setStatus(operation, "The narrator input could not be saved.");
                        return;
                    }
                    auto child = manifestOf(argResponse.body);
                    if (!child || !speaksAs(*child, *operation.applied, addressee)) {
                        return;
                    }
                    const auto apply = [&]() {
                        const bool applied = commit ? ChatView::withNarratorAdmission(admission, true, [&]() {
                            return isTarget(operation.session) && NarratorCheckpoint::apply(operation, *child);
                        }) : NarratorCheckpoint::apply(operation, *child);
                        if (applied) {
                            operation.parent = child->token;
                            setStatus(operation, {});
                            if (!generate(Turn{operation, admission, addressee}, std::move(scene), false, static_cast<bool>(commit))) {
                                setStatus(operation, "The narrator reply could not be queued.");
                            }
                        }
                        return applied;
                    };
                    if (commit) {
                        commit(apply);
                    } else {
                        apply();
                    }
                }, epoch);
        };
        return voice ? ChatView::withNarratorAdmission(admission, true, post) : post();
    }

    // Scene commentary belongs to the selected narrator; a bound object only answers the player.
    bool NarratorDialogue::requestCommentary(Turn argTurn) {
        DialogueRequests::invalidateCompanionComment();
        ConfirmedTrading::get().cancelPending("narrator_line");
        if (!argTurn.addressee.object.is_null()) {
            return false;
        }
        auto scene = currentScene();
        return !scene.is_null() && generate(std::move(argTurn), std::move(scene), true);
    }

    bool NarratorDialogue::edit(const LoadSession& argSession, std::string argNarrator, Json argSettings, std::string_view argExpectedParent, Json argObject) {
        return mutate(argSession, "edit", std::move(argNarrator), argExpectedParent, std::move(argSettings), std::move(argObject));
    }

    bool NarratorDialogue::select(const LoadSession& argSession, std::string argNarrator, std::string_view argExpectedParent) {
        return mutate(argSession, "select", std::move(argNarrator), argExpectedParent);
    }
}
