// Silences an NPC's vanilla voice while it speaks an AI line, so a greeting or bark does not play
// over the generated audio. The NPC's base gets CHIM_SilentVoiceType from CHIM.esp, a voice type
// with no audio that no vanilla line is written for, and gets its own voice type back when the line
// ends. Every change is undone before another game loads or starts, and the co-save lists the bases
// that were silent when the game was saved, so a save made mid-line never keeps a silent NPC.

#pragma once

#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace chim {
    // Game thread only, except originalVoice, which may be read from any thread.
    class VanillaVoiceMute {
    public:
        static constexpr std::uint32_t RECORD_TYPE = 'VMUT';
        static constexpr std::uint32_t RECORD_VERSION = 1;
        static constexpr auto          PLUGIN_FILE = "CHIM.esp";
        // Local FormID of CHIM_SilentVoiceType in CHIM.esp.
        static constexpr RE::FormID    SILENT_VOICE_LOCAL_ID = 0x801;

        // Silences argActor's vanilla voice and stops a vanilla line it is saying. Repeated calls for
        // the same actor change nothing. The player and actors without a base are left alone.
        static void mute(RE::Actor* argActor);

        // Gives argActorId's base its voice type back once no muted actor shares that base.
        static void unmute(RE::FormID argActorId);

        // Gives every muted base its voice type back: before a load or a new game.
        static void restoreAll(const char* argReason);

        // A vanilla line began: stops it when its speaker is muted (TESTopicInfoEvent begin).
        static void onTopicInfoBegin(RE::TESObjectREFR* argSpeaker);

        // argBase's own voice type: the one saved here while it is muted, otherwise its current one.
        static RE::BGSVoiceType* originalVoice(const RE::TESNPC* argBase);

        // True for CHIM_SilentVoiceType.
        static bool isSilentVoice(const RE::BGSVoiceType* argVoice);

        // Co-save: writes the bases muted at save time with their own voice types.
        static void write(SKSE::SerializationInterface& argInterface);

        // Co-save: gives the listed bases their voice types back when the save stored them silent.
        static void read(SKSE::SerializationInterface& argInterface, std::uint32_t argVersion, std::uint32_t argLength);

    private:
        // One muted base: its own voice type and how many muted actors share it.
        struct MutedBase {
            RE::FormID originalVoiceId = 0;
            int        speakers = 0;
        };

        // One entry of the co-save record.
        struct SavedBase {
            RE::FormID baseId = 0;
            RE::FormID originalVoiceId = 0;
        };

        // CHIM_SilentVoiceType, or nullptr when CHIM.esp is not loaded (looked up once).
        static RE::BGSVoiceType* silentVoice();

        // Sets argBaseId's voice back to argVoiceId, only while the base still has the silent voice:
        // a run-time FormID may belong to another base by now.
        static void restoreBase(RE::FormID argBaseId, RE::FormID argVoiceId);

        // Bases and actors are kept by FormID, never by pointer: run-time bases are freed on load.
        static inline std::mutex                                 mutex;
        static inline std::unordered_map<RE::FormID, MutedBase>  bases;
        static inline std::unordered_map<RE::FormID, RE::FormID> actors;  // actor FormID -> base FormID
    };
}
