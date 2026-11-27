// Reads one CarriageSystemScript destination marker. See CarriageDestinations.h.

#include "features/trading/CarriageDestinations.h"

#include "skyrim/ActorCondition.h"

#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace chim {
    namespace {
        // DialogueCarriageSystem, local id in Skyrim.esm.
        constexpr RE::FormID DIALOGUE_CARRIAGE_SYSTEM = 0x00017F01;
        constexpr auto CARRIAGE_SYSTEM_SCRIPT = "CarriageSystemScript";

        // English wire name and the script property it selects. The property is the name with spaces
        // and apostrophes removed. GraniteHill and Heljarchen are intentionally absent.
        struct KnownDestination {
            std::string_view name;
            const char* property;
        };

        constexpr std::array<KnownDestination, 19> DESTINATIONS = {{
            {"Whiterun", "Whiterun"},
            {"Solitude", "Solitude"},
            {"Markarth", "Markarth"},
            {"Riften", "Riften"},
            {"Windhelm", "Windhelm"},
            {"Morthal", "Morthal"},
            {"Dawnstar", "Dawnstar"},
            {"Falkreath", "Falkreath"},
            {"Winterhold", "Winterhold"},
            {"Darkwater Crossing", "DarkwaterCrossing"},
            {"Dragon Bridge", "DragonBridge"},
            {"Ivarstead", "Ivarstead"},
            {"Karthwasten", "Karthwasten"},
            {"Kynesgrove", "Kynesgrove"},
            {"Old Hroldan", "OldHroldan"},
            {"Riverwood", "Riverwood"},
            {"Rorikstead", "Rorikstead"},
            {"Shor's Stone", "ShorsStone"},
            {"Stonehills", "Stonehills"},
        }};

        // True when argProperty is argName with spaces and apostrophes removed and nothing else changed.
        constexpr bool isNormalizedProperty(std::string_view argName, std::string_view argProperty) {
            std::size_t index = 0;
            for (const char character : argName) {
                if (character == ' ' || character == '\'') {
                    continue;
                }
                if (index >= argProperty.size() || character != argProperty[index]) {
                    return false;
                }
                ++index;
            }
            return index == argProperty.size() && !argProperty.empty();
        }

        // Compile-time proof that every stock property is only the English name with spaces and
        // apostrophes removed. A mismatched row does not compile.
        constexpr bool destinationsMatchProperties() {
            for (const auto& destination : DESTINATIONS) {
                if (!destination.property || !isNormalizedProperty(destination.name, destination.property)) {
                    return false;
                }
            }
            return !DESTINATIONS.empty();
        }

        static_assert(destinationsMatchProperties());

        // The Skyrim.esm form argLocalId as type T, or nullptr when it is missing or of another type.
        template <class T>
        T* skyrimForm(RE::FormID argLocalId) {
            auto* data = RE::TESDataHandler::GetSingleton();
            return data ? data->LookupForm<T>(argLocalId, "Skyrim.esm") : nullptr;
        }

        // The script property for an exact English name, or nothing. "ShorsStone" is not a name.
        const char* scriptProperty(std::string_view argName) {
            for (const auto& destination : DESTINATIONS) {
                if (argName == destination.name) {
                    return destination.property;
                }
            }
            return nullptr;
        }

        // True when argFormId belongs to a plugin-placed form. FF forms are created at runtime.
        bool placedForm(RE::FormID argFormId) {
            return argFormId != 0 && (argFormId >> 24) != 0xFF;
        }

        // The reference bound to one script object, or nullptr when it does not resolve to that type.
        template <class T>
        T* resolveBound(const RE::BSScript::Object& argObject) {
            return static_cast<T*>(argObject.Resolve(static_cast<RE::VMTypeID>(T::FORMTYPE)));
        }

        // CarriageSystemScript bound to DialogueCarriageSystem, when that quest and script are live.
        std::optional<RE::BSTSmartPointer<RE::BSScript::Object>> carriageScript() {
            auto* quest = skyrimForm<RE::TESQuest>(DIALOGUE_CARRIAGE_SYSTEM);
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
            if (!quest || quest->IsDeleted() || quest->GetFormID() != DIALOGUE_CARRIAGE_SYSTEM ||
                RE::TESForm::LookupByID<RE::TESQuest>(DIALOGUE_CARRIAGE_SYSTEM) != quest || !vm || !policy) {
                return std::nullopt;
            }
            // Same bound-object lookup PlayerFollowers uses, for this quest's own script.
            const auto handle = policy->GetHandleForObject(RE::FormType::Quest, quest);
            RE::BSTSmartPointer<RE::BSScript::Object> script;
            if (handle == policy->EmptyHandle() || !vm->FindBoundObject(handle, CARRIAGE_SYSTEM_SCRIPT, script) || !script ||
                !script->IsValid()) {
                return std::nullopt;
            }
            return script;
        }

        // The placed enabled marker argProperty names, with the worldspace and position it has now.
        std::optional<CarriageDestinations::Destination> readMarker(RE::BSScript::Internal::VirtualMachine& argVm,
            RE::BSTSmartPointer<RE::BSScript::Object>& argScript, const char* argProperty) {
            RE::BSScript::Variable markerValue;
            if (!argVm.GetPropertyValue(argScript, argProperty, markerValue) || !markerValue.IsObject() || markerValue.IsNoneObject()) {
                return std::nullopt;
            }
            const auto markerObject = markerValue.GetObject();
            auto* reference = markerObject && markerObject->IsValid() ? resolveBound<RE::TESObjectREFR>(*markerObject) : nullptr;
            if (!reference || reference->IsDeleted() || reference->IsDisabled() || !placedForm(reference->GetFormID()) ||
                RE::TESForm::LookupByID<RE::TESObjectREFR>(reference->GetFormID()) != reference) {
                return std::nullopt;
            }
            // GetWorldspace is null indoors, so a marker without an exterior cell cannot be an arrival point.
            auto* worldspace = reference->GetWorldspace();
            if (!worldspace || worldspace->IsDeleted() || !placedForm(worldspace->GetFormID()) ||
                RE::TESForm::LookupByID<RE::TESWorldSpace>(worldspace->GetFormID()) != worldspace) {
                return std::nullopt;
            }
            const auto position = reference->GetPosition();
            if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
                return std::nullopt;
            }
            // The handle a later check matches. An empty handle is not this marker.
            const RE::ObjectRefHandle marker(reference);
            const auto held = marker.get();
            if (!held || held.get() != reference || held->GetFormID() != reference->GetFormID()) {
                return std::nullopt;
            }
            return CarriageDestinations::Destination{marker, reference->GetFormID(), worldspace->GetFormID(), position};
        }
    }

    std::optional<CarriageDestinations::Destination> CarriageDestinations::resolve(std::string_view argName) {
        // Off the game thread the quest, script and marker are not read. An unknown name reads no property.
        if (!ActorCondition::onMainThread()) {
            return std::nullopt;
        }
        const auto* property = scriptProperty(argName);
        if (!property) {
            return std::nullopt;
        }
        auto script = carriageScript();
        auto* vm = script ? RE::BSScript::Internal::VirtualMachine::GetSingleton() : nullptr;
        return vm ? readMarker(*vm, *script, property) : std::nullopt;
    }

    std::vector<std::pair<std::string_view, CarriageDestinations::Destination>> CarriageDestinations::available() {
        if (!ActorCondition::onMainThread()) {
            return {};
        }
        auto script = carriageScript();
        auto* vm = script ? RE::BSScript::Internal::VirtualMachine::GetSingleton() : nullptr;
        if (!vm) {
            return {};
        }
        std::vector<std::pair<std::string_view, Destination>> choices;
        choices.reserve(DESTINATIONS.size());
        for (const auto& choice : DESTINATIONS) {
            if (auto marker = readMarker(*vm, *script, choice.property)) {
                choices.emplace_back(choice.name, *marker);
            }
        }
        return choices;
    }

    bool CarriageDestinations::idle() {
        if (!ActorCondition::onMainThread()) {
            return false;
        }
        auto script = carriageScript();
        auto* vm = script ? RE::BSScript::Internal::VirtualMachine::GetSingleton() : nullptr;
        RE::BSScript::Variable driver;
        return vm && vm->GetPropertyValue(*script, "currentDriver", driver) &&
               (driver.IsNoneObject() || (driver.IsObject() && !driver.GetObject()));
    }
}
