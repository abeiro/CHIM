// Reads the displayed objectives from the qualified Skyrim player journal.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace chim {
    struct QuestJournalReading {
        bool complete;
        std::vector<std::string> objectives;
    };

    class QuestJournal {
    public:
        static bool supported();
        static std::optional<QuestJournalReading> read(RE::PlayerCharacter& player);
    };
}
