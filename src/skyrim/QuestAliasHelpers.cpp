// The checked alias helpers. See QuestAliasHelpers.h.

#include "skyrim/QuestAliasHelpers.h"

#include <algorithm>

#include <array>
#include <string_view>

#include <Windows.h>
#include <wincrypt.h>

namespace chim {
    namespace {
        constexpr REL::Version HELPER_RUNTIME{1, 6, 1170, 0};
        constexpr std::uintptr_t FILL_RVA = 0x3CDEE0;
        constexpr DWORD FILL_SIZE = 721;
        constexpr std::string_view FILL_SHA256 = "052aeb3be769eb68bd2eba007202ecbd2e62ab34818eb5e95570ec514b220f14";
        constexpr std::uintptr_t CLEAR_RVA = 0x3CDB00;
        constexpr DWORD CLEAR_SIZE = 982;
        constexpr std::string_view CLEAR_SHA256 = "d800584ed021aa75b45648461ea2460b7612b112c31fa7def5ca6a730ea2b7c7";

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
    }

    std::optional<QuestAliasHelpers::Helpers> QuestAliasHelpers::find(const char* argLogPrefix) {
        // The runtime first, then each helper's own bytes; nothing is called before both match.
        const auto image = REL::Module::get().base();
        if (REL::Module::get().version() != HELPER_RUNTIME || image != reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))) {
            spdlog::info("{}_unavailable reason=unsupported_runtime version={}", argLogPrefix, REL::Module::get().version().string("."));
            return std::nullopt;
        }
        if (!helperMatches(image, FILL_RVA, FILL_SIZE, FILL_SHA256)) {
            spdlog::warn("{}_unavailable reason=helper_fingerprint helper=fill", argLogPrefix);
            return std::nullopt;
        }
        if (!helperMatches(image, CLEAR_RVA, CLEAR_SIZE, CLEAR_SHA256)) {
            spdlog::warn("{}_unavailable reason=helper_fingerprint helper=clear", argLogPrefix);
            return std::nullopt;
        }
        return Helpers{reinterpret_cast<Fill>(image + FILL_RVA), reinterpret_cast<Clear>(image + CLEAR_RVA)};
    }

    bool QuestAliasHelpers::putFirst(RE::Actor& argActor, const RE::TESQuest* argQuest) {
        // Only the order of the entries changes; no entry is added or removed.
        auto* extra = argActor.extraList.GetByType<RE::ExtraAliasInstanceArray>();
        if (!extra || !argQuest) {
            return false;
        }
        const RE::BSWriteLockGuard lock(extra->lock);
        auto& aliases = extra->aliases;
        for (std::uint32_t index = 1; index < aliases.size(); ++index) {
            if (aliases[index] && aliases[index]->quest == argQuest) {
                std::rotate(aliases.begin(), aliases.begin() + index, aliases.begin() + index + 1);
                return true;
            }
        }
        return false;
    }
}
