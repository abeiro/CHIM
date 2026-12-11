// Old Papyrus natives that CHIM_API replaced (docs/extensions/game-api.md, "Aliases and deprecation"). Each old
// name stays registered as an alias: it does exactly what the new call does and logs one warning per game load
// naming the new call. DeprecatedAlias wraps a native function, so an alias needs no hand-written copy.

#pragma once

#include "core/LoadEpoch.h"

#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace chim {
    // Remembers which old names already warned in the current load. Any thread.
    class DeprecatedNatives {
    public:
        // Logs one warning for argOldName per game load (and one before the first load).
        static void warnOnce(const char* argOldName, const char* argNewName) {
            const auto epoch = LoadEpoch::current();
            {
                std::lock_guard lock(mutex);
                const auto [found, added] = warned.try_emplace(argOldName, epoch);
                if (!added && found->second == epoch) {
                    return;
                }
                found->second = epoch;
            }
            spdlog::warn("papyrus_deprecated_call old={} new={}", argOldName, argNewName);
        }

    private:
        static inline std::mutex                                     mutex;
        static inline std::unordered_map<std::string, std::uint64_t> warned;
    };

    // Primary template; only the specialization below, for a Papyrus native function pointer, is defined.
    template <auto NATIVE, const char* OLD_NAME, const char* NEW_NAME>
    struct DeprecatedAlias;

    // call() is registered under the old name: it warns once per load, then runs NATIVE with the same arguments.
    template <typename Result, typename... Args, Result (*NATIVE)(RE::StaticFunctionTag*, Args...), const char* OLD_NAME, const char* NEW_NAME>
    struct DeprecatedAlias<NATIVE, OLD_NAME, NEW_NAME> {
        static Result call(RE::StaticFunctionTag* argTag, Args... argArgs) {
            DeprecatedNatives::warnOnce(OLD_NAME, NEW_NAME);
            return NATIVE(argTag, std::move(argArgs)...);
        }
    };
}
