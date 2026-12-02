// How the player delivers their next line: the speech volume (whisper, normal, shout) and the player's mood,
// chosen in the chat window. They are sent as dialogue.speech_mode and dialogue.player_mood on ordinary typed
// and spoken lines only (input_mode "standard" or "voice"). "normal" and "neutral" are never sent, so the
// request is then exactly what it was before; a server that does not know the fields ignores them.
// The speech volume is for one line: it returns to normal once a line carries it. The mood stays until the
// player changes it; it starts at [Dialogue] PlayerMood. Nothing is saved with the game.

#pragma once

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <atomic>
#include <string_view>

namespace chim {
    class PlayerLineDelivery {
    public:
        // The request fields inside "dialogue", as the server names them.
        static constexpr auto SPEECH_MODE_FIELD = "speech_mode";
        static constexpr auto MOOD_FIELD = "player_mood";
        // Every value the server accepts, in the order the chat shows them. The first of each is the default
        // and is never sent.
        static constexpr std::array<std::string_view, 3> SPEECH_MODES{"normal", "whisper", "shout"};
        static constexpr std::array<std::string_view, 16> MOODS{"neutral", "happy", "sad", "angry", "fearful",
            "surprised", "disgusted", "calm", "amused", "proud", "grateful", "hopeful", "worried", "ashamed",
            "affectionate", "curious"};

        // Any thread: the speech mode and mood the next ordinary line would carry.
        static std::string_view speechMode();
        static std::string_view mood();
        // Any thread: uses the value when it is one of the lists above and returns false otherwise.
        static bool setSpeechMode(std::string_view argMode);
        static bool setMood(std::string_view argMood);

        // Adds the fields to argBody["dialogue"] when they are not normal or neutral, and puts the speech mode
        // back to normal. The caller passes only an ordinary typed or spoken line. Returns true when the speech
        // mode was used up by this line, so the chat can show Normal again.
        static bool attach(nlohmann::json& argBody);

    private:
        // Indexes into SPEECH_MODES and MOODS; -1 for the mood means [Dialogue] PlayerMood is in use.
        static inline std::atomic<int> speechChoice{0};
        static inline std::atomic<int> moodChoice{-1};
    };
}
