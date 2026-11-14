// Private narrator turns: typed and spoken input, replies, targets and the bound objects a player addresses.
#pragma once

#include "features/narrator/NarratorCheckpoint.h"

#include <functional>
#include <nlohmann/json.hpp>

namespace chim {
    class NarratorDialogue {
    public:
        static constexpr auto TRANSCRIBE_PATH = "/api/v1/narrator/transcribe";
        // The entry a turn speaks with, frozen when the turn begins: the selected narrator, or one bound
        // object with its exact binding. Replies and history are checked against this, never the selection.
        struct Addressee {
            std::string narratorId;
            std::string definitionId;
            nlohmann::json object;
        };
        // Local playback permission travels with the input, including through push-to-talk transcription.
        struct Turn {
            NarratorCheckpoint::Operation checkpoint;
            std::uint64_t admission;
            Addressee addressee;
        };
        using VoiceCommit = std::function<bool(const std::function<bool()>&)>;

        // Resolves the exact co-save token after the ordinary save synchronization is queued.
        static void onLoad(const LoadSession& argSession);
        // Any thread: a narrator reply is still being generated.
        static bool hasPendingReply();

        static void onMessageAvailable(const nlohmann::json& argFrame);
        static void cancel(const LoadSession& argSession);

        // The chat target is opt-in; choosing an NPC leaves the saved narrator selection intact. A non-empty
        // argObject addresses that bound object instead of the selected narrator; changing it cancels the turn.
        static void setTarget(const LoadSession& argSession, bool argNarrator, std::string argObject = {});
        static bool isTarget(const LoadSession& argSession);
        // The addressed object entry, or empty while the selected narrator or an NPC is the target.
        static std::string targetObject(const LoadSession& argSession);
        // Read the addressed object's saved transcript without advancing the persistent checkpoint.
        static bool refreshObjectHistory(const LoadSession& argSession, const std::string& argObject, std::string_view argExpectedParent);
        // Any thread, plain IDs only: the addressed object was moved, stored, taken or unloaded. Cancels its
        // turn, queued reply and playback while that turn is still the newest narrator work.
        static void onObjectChanged(std::uint32_t argReference, std::uint32_t argBase);
        static std::string status(const LoadSession& argSession);
        static std::optional<Turn> begin(const LoadSession& argSession, std::string_view argExpectedTarget = {});
        static std::optional<Turn> beginVoice(const LoadSession& argSession, std::uint64_t argAdmission);
        static bool voiceCurrent(const Turn& argTurn);
        static void voiceStatus(const Turn& argTurn, std::uint64_t argTake, std::string_view argText);
        static void retireVoiceStatus(std::uint64_t argTake);
        static bool sendLine(Turn argTurn, std::string argText);
        static bool sendVoice(Turn argTurn, std::string argText, VoiceCommit argCommit);
        static bool requestCommentary(Turn argTurn);
        // argObject is a new entry's binding from NarratorObject::capture, or null for an ordinary definition.
        static bool edit(const LoadSession& argSession, std::string argNarrator, nlohmann::json argSettings, std::string_view argExpectedParent,
            nlohmann::json argObject = nullptr);
        static bool select(const LoadSession& argSession, std::string argNarrator, std::string_view argExpectedParent);

    private:
        static std::optional<Turn> beginTurn(const LoadSession& argSession, std::string_view argExpectedTarget, std::uint64_t argAdmission, bool argVoice);
        static bool sendInput(Turn argTurn, std::string argText, VoiceCommit argCommit);
    };
}
