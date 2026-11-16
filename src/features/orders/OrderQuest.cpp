// The owned order quest. See OrderQuest.h. The qualified alias helpers that fill and clear aliases
// have no version-independent address, so they are called only on the exact supported 1.6.1170
// executable, after the whole file and each helper's bytes match the build they were checked against.

#include "features/orders/OrderQuest.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <string_view>

#include <Windows.h>
#include <wincrypt.h>

namespace chim {
    namespace {
        constexpr REL::Version ORDER_RUNTIME{1, 6, 1170, 0};
        constexpr std::string_view EXECUTABLE_SHA256 = "c434208894f07f604b852f29b8edc3a58c4de63de783373733e72b2b73f33be9";
        constexpr std::uintptr_t FILL_RVA = 0x3CDEE0;
        constexpr DWORD FILL_SIZE = 721;
        constexpr std::string_view FILL_SHA256 = "052aeb3be769eb68bd2eba007202ecbd2e62ab34818eb5e95570ec514b220f14";
        constexpr std::uintptr_t CLEAR_RVA = 0x3CDB00;
        constexpr DWORD CLEAR_SIZE = 982;
        constexpr std::string_view CLEAR_SHA256 = "d800584ed021aa75b45648461ea2460b7612b112c31fa7def5ca6a730ea2b7c7";
        constexpr RE::FormID XMARKER_ID = 0x3B;
        constexpr std::uint32_t ACTOR_ALIAS = 0;
        constexpr std::uint32_t MARKER_ALIAS = 1;
        constexpr std::uint32_t ACTOR_ALIAS_FLAGS = (1u << 1) | (1u << 18);
        constexpr std::uint32_t MARKER_ALIAS_FLAGS = 1u << 1;
        // The Skyrim.esm templates the generated packages name (PKCU), and their number of data inputs.
        constexpr RE::FormID FOLLOW_TEMPLATE_ID = 0x19B2C;
        constexpr RE::FormID WAIT_TEMPLATE_ID = 0x503D0;
        constexpr std::uint16_t FOLLOW_INPUTS = 6;
        constexpr std::uint16_t WAIT_INPUTS = 1;

        // SHA-256 through the Windows CryptoAPI; the handles are released when it goes out of scope.
        class Sha256 {
        public:
            Sha256() {
                // A verify-only provider: no key container is created or used.
                ready = CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) &&
                        CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash);
            }

            ~Sha256() {
                // Release in reverse order of creation.
                if (hash) {
                    CryptDestroyHash(hash);
                }
                if (provider) {
                    CryptReleaseContext(provider, 0);
                }
            }

            Sha256(const Sha256&) = delete;
            Sha256& operator=(const Sha256&) = delete;

            // Adds argSize bytes; false when hashing failed.
            bool append(const unsigned char* argData, DWORD argSize) { return ready && CryptHashData(hash, argData, argSize, 0); }

            // True when the digest is exactly argExpected, as lowercase hex.
            bool matches(std::string_view argExpected) const {
                std::array<unsigned char, 32> bytes{};
                DWORD size = static_cast<DWORD>(bytes.size());
                if (!ready || !CryptGetHashParam(hash, HP_HASHVAL, bytes.data(), &size, 0) || size != bytes.size() ||
                    argExpected.size() != bytes.size() * 2) {
                    return false;
                }
                constexpr std::string_view HEX = "0123456789abcdef";
                for (std::size_t index = 0; index < bytes.size(); ++index) {
                    if (argExpected[2 * index] != HEX[bytes[index] >> 4] || argExpected[2 * index + 1] != HEX[bytes[index] & 0xF]) {
                        return false;
                    }
                }
                return true;
            }

        private:
            HCRYPTPROV provider = 0;
            HCRYPTHASH hash = 0;
            bool ready = false;
        };

        // Hashes the file behind the running executable once, before any helper is trusted.
        bool executableMatches() {
            std::array<wchar_t, 32768> path{};
            const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
            if (length == 0 || length >= path.size()) {
                return false;
            }
            std::ifstream input(std::filesystem::path(path.data()), std::ios::binary);
            Sha256 digest;
            if (!input) {
                return false;
            }
            std::array<char, 65536> buffer{};
            while (input.read(buffer.data(), buffer.size()) || input.gcount() > 0) {
                if (!digest.append(reinterpret_cast<const unsigned char*>(buffer.data()), static_cast<DWORD>(input.gcount()))) {
                    return false;
                }
            }
            return input.eof() && !input.bad() && digest.matches(EXECUTABLE_SHA256);
        }

        // The helper must be one whole function of the executable image (its unwind entry starts at
        // argRva and is argSize long), in committed executable memory, with exactly the expected bytes.
        bool helperMatches(std::uintptr_t argImage, std::uintptr_t argRva, DWORD argSize, std::string_view argHash) {
            const auto address = argImage + argRva;
            DWORD64 unwindImage = 0;
            const auto* unwind = RtlLookupFunctionEntry(address, &unwindImage, nullptr);
            MEMORY_BASIC_INFORMATION page{};
            if (!unwind || unwindImage != argImage || unwind->BeginAddress != argRva || unwind->EndAddress - unwind->BeginAddress != argSize ||
                !VirtualQuery(reinterpret_cast<const void*>(address), &page, sizeof(page)) ||
                page.AllocationBase != reinterpret_cast<void*>(argImage) || page.State != MEM_COMMIT || page.Type != MEM_IMAGE ||
                (page.Protect != PAGE_EXECUTE_READ && page.Protect != PAGE_EXECUTE_READWRITE && page.Protect != PAGE_EXECUTE_WRITECOPY) ||
                argSize > reinterpret_cast<std::uintptr_t>(page.BaseAddress) + page.RegionSize - address) {
                return false;
            }
            Sha256 digest;
            return digest.append(reinterpret_cast<const unsigned char*>(address), argSize) && digest.matches(argHash);
        }

        // An alias of argQuest with exactly argId, argFlags and argQuest as its owner, or nullptr.
        RE::BGSRefAlias* ownAlias(RE::TESQuest& argQuest, std::uint32_t argId, std::uint32_t argFlags) {
            if (argId >= argQuest.aliases.size()) {
                return nullptr;
            }
            auto* alias = argQuest.aliases[argId];
            if (!alias || alias->GetVMTypeID() != RE::BGSRefAlias::VMTYPEID || alias->owningQuest != &argQuest || alias->aliasID != argId ||
                static_cast<std::uint32_t>(*alias->flags) != argFlags) {
                return nullptr;
            }
            return static_cast<RE::BGSRefAlias*>(alias);
        }

        // Asks the AI to choose its package again now, when the actor has a process to do it.
        void reevaluate(RE::Actor& argActor) {
            if (argActor.Is3DLoaded() && argActor.GetActorRuntimeData().currentProcess) {
                argActor.EvaluatePackage(true, false);
            }
        }

        // The actor's handle as the alias stores it (a reference handle, not an actor handle).
        RE::ObjectRefHandle referenceHandle(RE::Actor& argActor) {
            return RE::ObjectRefHandle(static_cast<RE::TESObjectREFR*>(&argActor));
        }

        // A loaded actor with an AI process whose package slots can be read.
        bool hasReadableProcess(RE::Actor& argActor) {
            const auto* process = argActor.GetActorRuntimeData().currentProcess;
            return argActor.Is3DLoaded() && process && process->middleHigh;
        }

        // The loaded plugin named argName, as a full or a light plugin, or nullptr when it is not in
        // the load order. Both lists are read so an ESL-flagged copy of either plugin is still found.
        const RE::TESFile* loadedFile(RE::TESDataHandler& argData, std::string_view argName) {
            if (const auto* file = argData.LookupLoadedModByName(argName)) {
                return file;
            }
            return argData.LookupLoadedLightModByName(argName);
        }

        // True when argForm comes from argFile alone, so no other plugin overrides CHIM's record.
        bool onlyFrom(const RE::TESForm& argForm, const RE::TESFile* argFile) {
            const auto* files = argForm.sourceFiles.array;
            return files && files->size() == 1 && (*files)[0] == argFile;
        }

        // True when argItem is "argFunction(argParam) == argValue" on the package's actor, joined by AND.
        bool conditionIs(const RE::TESConditionItem* argItem, RE::FUNCTION_DATA::FunctionID argFunction, const void* argParam, float argValue) {
            if (!argItem) {
                return false;
            }
            const auto& data = argItem->data;
            return data.functionData.function == argFunction && data.functionData.params[0] == argParam && !data.flags.isOR &&
                   !data.flags.global && !data.flags.swapTarget && data.flags.opCode == RE::CONDITION_ITEM_DATA::OpCode::kEqualTo &&
                   data.object == RE::CONDITIONITEMOBJECT::kSelf && data.comparisonValue.f == argValue;
        }

        // True when argPackage is exactly the generated record: only from CHIM's plugin, owned by
        // argQuest, neutral flags, any time, the expected template and input count, and exactly the
        // conditions "mode is argMode, not in combat, not in a scene". The follow target, Wait location
        // and radius are data inputs the pinned SDK does not describe, so the generator checks them.
        bool packageMatches(const RE::TESPackage* argPackage, const RE::TESFile* argFile, const RE::TESQuest* argQuest,
            const RE::TESGlobal* argGlobal, OrderQuest::Mode argMode, RE::FormID argTemplate, std::uint16_t argInputs) {
            if (!argPackage || !onlyFrom(*argPackage, argFile) || argPackage->ownerQuest != argQuest ||
                argPackage->packData.packType != RE::PACKAGE_PROCEDURE_TYPE::kPackage || argPackage->packData.packFlags.underlying() != 0 ||
                argPackage->packData.foBehaviorFlags.underlying() != 0) {
                return false;
            }
            const auto& schedule = argPackage->packSched.psData;
            const auto* custom = skyrim_cast<RE::TESCustomPackageData*>(argPackage->data);
            if (schedule.month != -1 || schedule.dayOfWeek.underlying() != -1 || schedule.date != 0 || schedule.hour != -1 ||
                schedule.minute != -1 || schedule.duration != 0 || !custom || !custom->templateParent ||
                custom->templateParent->GetFormID() != argTemplate || custom->data.dataSize != argInputs) {
                return false;
            }
            const auto* first = argPackage->packConditions.head;
            const auto* second = first ? first->next : nullptr;
            const auto* third = second ? second->next : nullptr;
            using Function = RE::FUNCTION_DATA::FunctionID;
            return conditionIs(first, Function::kGetGlobalValue, argGlobal, static_cast<float>(argMode)) &&
                   conditionIs(second, Function::kIsInCombat, nullptr, 0.0f) && conditionIs(third, Function::kIsInScene, nullptr, 0.0f) &&
                   !third->next;
        }

        // The reference argHandle names, only while it still has argFormId.
        RE::TESObjectREFR* resolveOwned(const RE::ObjectRefHandle& argHandle, RE::FormID argFormId) {
            const auto reference = argHandle.get();
            return reference && reference->GetFormID() == argFormId ? reference.get() : nullptr;
        }
    }

    bool OrderQuest::qualify() {
        // One record set is selected before anything is read: the legacy plugin whenever it is loaded,
        // because existing saves name its records, otherwise CHIM.esp. If the selected set fails a
        // check, orders stay unavailable; the other set is never tried and never written.
        auto* data = RE::TESDataHandler::GetSingleton();
        const auto* legacyFile = data ? loadedFile(*data, LEGACY_RECORDS.pluginName) : nullptr;
        const auto& records = legacyFile ? LEGACY_RECORDS : CONSOLIDATED_RECORDS;
        const auto* recordSetName = legacyFile ? "legacy" : "consolidated";
        const RE::TESFile* file = legacyFile;
        if (!file && data) {
            file = loadedFile(*data, records.pluginName);
        }
        if (!file) {
            spdlog::info("companion_orders_unavailable reason=plugin_not_loaded plugin={} record_set={}", records.pluginName, recordSetName);
            return false;
        }

        // The mode global comes first: it is CHIM's own and disableMode() may use it on any runtime.
        auto* foundMode = data->LookupForm<RE::TESGlobal>(records.modeId, records.pluginName);
        if (!foundMode) {
            // No global at that ID: a CHIM.esp built without the order records (no Skyrim.esm at
            // build time) ends here, as does any plugin whose record there is not a global.
            spdlog::warn("companion_orders_unavailable reason=records_missing plugin={} record_set={}", records.pluginName, recordSetName);
            return false;
        }
        if (!onlyFrom(*foundMode, file)) {
            spdlog::warn("companion_orders_unavailable reason=records_differ plugin={} record_set={}", records.pluginName, recordSetName);
            return false;
        }
        mode = foundMode;
        auto* foundQuest = data->LookupForm<RE::TESQuest>(records.questId, records.pluginName);
        auto* foundFollow = data->LookupForm<RE::TESPackage>(records.followId, records.pluginName);
        auto* foundWait = data->LookupForm<RE::TESPackage>(records.waitId, records.pluginName);
        if (!foundQuest || !onlyFrom(*foundQuest, file) ||
            !packageMatches(foundFollow, file, foundQuest, foundMode, Mode::FOLLOW, FOLLOW_TEMPLATE_ID, FOLLOW_INPUTS) ||
            !packageMatches(foundWait, file, foundQuest, foundMode, Mode::WAIT, WAIT_TEMPLATE_ID, WAIT_INPUTS)) {
            spdlog::warn("companion_orders_unavailable reason=records_differ plugin={} record_set={}", records.pluginName, recordSetName);
            return false;
        }
        auto* foundActorAlias = foundQuest->aliases.size() == 2 ? ownAlias(*foundQuest, ACTOR_ALIAS, ACTOR_ALIAS_FLAGS) : nullptr;
        auto* foundMarkerAlias = foundActorAlias ? ownAlias(*foundQuest, MARKER_ALIAS, MARKER_ALIAS_FLAGS) : nullptr;
        markerBase = RE::TESForm::LookupByID<RE::TESObjectSTAT>(XMARKER_ID);
        if (!foundMarkerAlias || !markerBase) {
            spdlog::warn("companion_orders_unavailable reason=aliases_differ");
            return false;
        }
        quest = foundQuest;
        followPackage = foundFollow;
        waitPackage = foundWait;
        actorAlias = foundActorAlias;
        markerAlias = foundMarkerAlias;

        // Only now the native helpers, on the one executable they were checked on.
        const auto image = REL::Module::get().base();
        if (REL::Module::get().version() != ORDER_RUNTIME || image != reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))) {
            spdlog::info("companion_orders_unavailable reason=unsupported_runtime version={}", REL::Module::get().version().string("."));
            return false;
        }
        if (!executableMatches() || !helperMatches(image, FILL_RVA, FILL_SIZE, FILL_SHA256) ||
            !helperMatches(image, CLEAR_RVA, CLEAR_SIZE, CLEAR_SHA256)) {
            spdlog::warn("companion_orders_unavailable reason=executable_or_helper_fingerprint");
            return false;
        }
        clear = reinterpret_cast<Clear>(image + CLEAR_RVA);
        fill = reinterpret_cast<Fill>(image + FILL_RVA);
        spdlog::info("companion_orders_qualified plugin={} record_set={} runtime=1.6.1170", records.pluginName, recordSetName);
        return true;
    }

    void OrderQuest::disableMode() {
        // The packages' conditions read this value, so 0 stops both even while an alias is filled.
        if (mode) {
            mode->value = static_cast<float>(Mode::NONE);
        }
    }

    bool OrderQuest::ensureRunning() {
        // Start() is asked once per world; the quest then needs a few frames before it runs.
        if (!isQualified()) {
            return false;
        }
        if (!quest->IsEnabled() && !startRequested) {
            startRequested = true;
            const bool started = quest->Start();
            spdlog::info("companion_orders_quest_start returned={}", started);
        }
        return quest->IsEnabled() && quest->IsRunning() && !quest->IsStopped();
    }

    void OrderQuest::onWorldReplaced() {
        // Handles of the old world may name unrelated objects of the new one, so none is kept.
        startRequested = false;
        boundActor = {};
        releasedActor = {};
        createdMarker = {};
        scrub = true;
    }

    bool OrderQuest::isClean() const {
        // Either alias may still hold a reference of an earlier order or of a save.
        return isQualified() && !scrub && !boundActor && !releasedActor && !createdMarker && !binding(ACTOR_ALIAS) && !binding(MARKER_ALIAS);
    }

    bool OrderQuest::isEligible(RE::Actor& argActor, bool argOwned) const {
        // Anything another system may control, or that CHIM cannot read, refuses the order.
        if (!isQualified() || argActor.IsPlayerRef() || argActor.IsDeleted() || argActor.IsDisabled() || argActor.IsDead() ||
            argActor.IsPlayerTeammate() || argActor.IsCommandedActor() || argActor.IsInCombat() || argActor.GetCurrentScene() ||
            !hasReadableProcess(argActor)) {
            return false;
        }
        if (argOwned) {
            return holdsOrder(argActor) && entries(argActor).foreign == 0;
        }
        const auto found = entries(argActor);
        return !found.own && found.foreign == 0 && !runsOwnPackage(argActor);
    }

    bool OrderQuest::holdsOrder(RE::Actor& argActor) const {
        // The ledger, the alias fill and the actor's own alias entry must all name this actor.
        const auto handle = referenceHandle(argActor);
        return isQualified() && boundActor.handle == handle && boundActor.formId == argActor.GetFormID() && binding(ACTOR_ALIAS) == handle &&
               entries(argActor).ownExact;
    }

    bool OrderQuest::bind(RE::Actor& argActor) {
        // Nothing of an earlier order is left to take over, and the mode is off.
        if (!isClean() || mode->value != static_cast<float>(Mode::NONE) || !isEligible(argActor, false)) {
            return false;
        }
        fill(quest, ACTOR_ALIAS, &argActor);
        // Recorded before the check: whatever the fill did is undone by release().
        boundActor = {referenceHandle(argActor), argActor.GetFormID()};
        const auto found = entries(argActor);
        return binding(ACTOR_ALIAS) == boundActor.handle && found.ownExact && found.foreign == 0;
    }

    bool OrderQuest::follow(RE::Actor& argActor) {
        // Only the mode changes; the alias already carries the Follow package.
        if (!holdsOrder(argActor) || binding(MARKER_ALIAS) || createdMarker) {
            return false;
        }
        mode->value = static_cast<float>(Mode::FOLLOW);
        reevaluate(argActor);
        return true;
    }

    bool OrderQuest::wait(RE::Actor& argActor) {
        // The point is fixed where the actor stands now.
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* cell = argActor.GetParentCell();
        if (!data || !cell || !holdsOrder(argActor) || binding(MARKER_ALIAS) || createdMarker) {
            return false;
        }
        const auto anchor = argActor.GetPosition();
        const auto handle = data->CreateReferenceAtLocation(markerBase, anchor, argActor.GetAngle(), cell, argActor.GetWorldspace(), nullptr, nullptr, {},
            false, true);
        const auto marker = handle.get();
        if (!marker) {
            spdlog::warn("companion_orders_wait_point_refused reason=marker_not_created");
            return false;
        }
        // From here the marker is CHIM's: release() deletes it even when a check below fails.
        createdMarker = {handle, marker->GetFormID()};
        if (marker->GetBaseObject() != markerBase || marker->GetFormID() < 0xFF000000 || marker->GetParentCell() != cell ||
            marker->GetPosition().GetDistance(anchor) > 1.0f) {
            spdlog::warn("companion_orders_wait_point_refused reason=marker_differs");
            return false;
        }
        fill(quest, MARKER_ALIAS, marker.get());
        if (binding(MARKER_ALIAS) != handle || !holdsMarkerAlias(*marker)) {
            spdlog::warn("companion_orders_wait_point_refused reason=marker_fill_unconfirmed");
            return false;
        }
        mode->value = static_cast<float>(Mode::WAIT);
        reevaluate(argActor);
        return true;
    }

    OrderQuest::Release OrderQuest::release() {
        // The checked sequence: mode off, actor alias, AI choice, then the Wait point. Authority comes
        // from the ledger; only a scrub may clear a saved fill CHIM did not record.
        if (!isQualified()) {
            return Release::FAILED;
        }
        disableMode();
        if (const auto bound = binding(ACTOR_ALIAS); bound || boundActor) {
            if (bound && bound != boundActor.handle && (boundActor || !scrub)) {
                spdlog::warn("companion_orders_release_refused reason=alias_holds_other_reference");
                return Release::FAILED;
            }
            auto* reference = bound ? bound.get().get() : nullptr;
            if (boundActor) {
                reference = resolveOwned(boundActor.handle, boundActor.formId);
            }
            auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
            if (!actor || !hasReadableProcess(*actor)) {
                return Release::PENDING;
            }
            const auto before = entries(*actor);
            if (bound) {
                if (!before.ownExact) {
                    spdlog::warn("companion_orders_release_refused reason=alias_entry_not_owned");
                    return Release::FAILED;
                }
                clear(quest, actorAlias);
                const auto after = entries(*actor);
                if (binding(ACTOR_ALIAS) || after.own || after.foreign != before.foreign) {
                    spdlog::warn("companion_orders_release_refused reason=actor_clear_unconfirmed");
                    return Release::FAILED;
                }
            } else if (before.own) {
                spdlog::warn("companion_orders_release_refused reason=alias_entry_without_fill");
                return Release::FAILED;
            }
            releasedActor = {referenceHandle(*actor), actor->GetFormID()};
            boundActor = {};
            reevaluate(*actor);
        }
        if (releasedActor) {
            // An actor that cannot be read is never taken as free of CHIM packages.
            auto* reference = resolveOwned(releasedActor.handle, releasedActor.formId);
            auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
            if (!actor || !hasReadableProcess(*actor) || runsOwnPackage(*actor)) {
                return Release::PENDING;
            }
            releasedActor = {};
        }
        if (const auto point = binding(MARKER_ALIAS)) {
            // CHIM's own alias is cleared for any marker; only the recorded one is deleted below.
            const auto marker = point.get();
            if (!marker || !marker->GetParentCell() || !marker->GetParentCell()->IsAttached()) {
                return Release::PENDING;
            }
            clear(quest, markerAlias);
            if (binding(MARKER_ALIAS)) {
                spdlog::warn("companion_orders_wait_point_refused reason=marker_clear_unconfirmed");
                return Release::FAILED;
            }
            if (point != createdMarker.handle) {
                spdlog::info("companion_orders_wait_point_cleared deleted=false reason=not_created_here");
            }
        }
        if (createdMarker) {
            auto* marker = resolveOwned(createdMarker.handle, createdMarker.formId);
            if (!marker || !marker->GetParentCell() || !marker->GetParentCell()->IsAttached()) {
                return Release::PENDING;
            }
            marker->Disable();
            marker->SetDelete(true);
            createdMarker = {};
        }
        scrub = false;
        return Release::DONE;
    }

    RE::ObjectRefHandle OrderQuest::binding(std::uint32_t argId) const {
        // Reads the alias fill without changing it.
        RE::ObjectRefHandle handle;
        quest->CreateRefHandleByAliasID(handle, argId);
        return handle;
    }

    OrderQuest::AliasEntries OrderQuest::entries(RE::Actor& argActor) const {
        // Reads the actor's alias list under its lock. CHIM's entry must carry exactly its Follow and
        // Wait packages, once each; their order in the list is not relied on.
        AliasEntries found;
        auto* extra = argActor.extraList.GetByType<RE::ExtraAliasInstanceArray>();
        if (!extra) {
            return found;
        }
        const auto same = [](const RE::TESPackage* argPackage, const RE::TESPackage* argExpected) {
            return argPackage && argPackage->GetFormID() == argExpected->GetFormID() && argPackage->ownerQuest == argExpected->ownerQuest;
        };
        const RE::BSReadLockGuard lock(extra->lock);
        for (const auto* entry : extra->aliases) {
            if (!entry || entry->quest != quest || entry->alias != actorAlias) {
                ++found.foreign;
                continue;
            }
            const auto* packages = entry->instancedPackages;
            found.ownExact = !found.own && packages && packages->size() == 2 &&
                             ((same((*packages)[0], followPackage) && same((*packages)[1], waitPackage)) ||
                                 (same((*packages)[0], waitPackage) && same((*packages)[1], followPackage)));
            found.own = true;
        }
        return found;
    }

    bool OrderQuest::holdsMarkerAlias(RE::TESObjectREFR& argMarker) const {
        // The new marker holds alias 1, with no package, and no other alias.
        auto* extra = argMarker.extraList.GetByType<RE::ExtraAliasInstanceArray>();
        if (!extra) {
            return false;
        }
        const RE::BSReadLockGuard lock(extra->lock);
        const auto* entry = extra->aliases.size() == 1 ? extra->aliases[0] : nullptr;
        return entry && entry->quest == quest && entry->alias == markerAlias && (!entry->instancedPackages || entry->instancedPackages->empty());
    }

    bool OrderQuest::runsOwnPackage(RE::Actor& argActor) const {
        // The selected package can hide the other two slots, so all three are read.
        const auto* process = argActor.GetActorRuntimeData().currentProcess;
        const auto* middleHigh = process ? process->middleHigh : nullptr;
        const auto owned = [this](const RE::TESPackage* argPackage) { return argPackage && argPackage->ownerQuest == quest; };
        return owned(argActor.GetCurrentPackage()) || (process && owned(process->currentPackage.package)) ||
               (middleHigh && owned(middleHigh->runOncePackage.package));
    }
}
