// Owns permanent character placements for this save. All access is on Skyrim's game thread.
#pragma once
#include <string>
#include <nlohmann/json.hpp>
#include <vector>

namespace chim::CharacterAssets {
    struct Pack;
}

namespace chim {
    class CharacterCreator {
    public:
        static constexpr std::uint32_t RECORD_TYPE = 'CCRT';
        // Register the load-bound placement call.
        static void install();
        // Restore persistent appearance bases on the data-loaded game thread.
        static void restoreFaces();
        // Replace the local allowlist from a completed scan. Game thread only.
        static void resolveAssets(const std::vector<CharacterAssets::Pack>& packs);
        // Metadata for the current creator request, never raw runtime form IDs.
        static const nlohmann::json& assets();
        // Every wearable armour and outfit of the installed plugins beyond Skyrim.esm, found on the first call (game
        // thread) and kept for the process: {"items", "outfits", "skipped"}. Sent with the creator's full catalog scan.
        static const nlohmann::json& detected();
        // Return a placement key, or an empty string for ordinary actors.
        static std::string keyOf(RE::FormID actor);
        // The wearable armour a creator catalog key names ("0136D5" in Skyrim.esm, or "plugin.esp:00ABCD" from
        // the current scan), resolved through the same allow lists as placement; null for anything else.
        static RE::TESObjectARMO* catalogArmor(const std::string& key);
        // Save only identity and completion, never inventory to replay.
        static void write(SKSE::SerializationInterface& stream);
        // Resolve the saved references against the current load order.
        static void read(SKSE::SerializationInterface& stream, std::uint32_t version, std::uint32_t length);
        // Forget the previous timeline.
        static void reset();
    };
}
