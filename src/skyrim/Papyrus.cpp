// Registration and implementation of the native functions chim.dll offers to Papyrus.

#include "skyrim/Papyrus.h"

namespace chim {
    // Hands registerFunctions to SKSE, which calls it once the Papyrus virtual machine exists.
    bool Papyrus::install() {
        const auto* papyrus = SKSE::GetPapyrusInterface();
        if (!papyrus) {
            spdlog::error("papyrus_unavailable reason=no_papyrus_interface");
            return false;
        }
        if (!papyrus->Register(registerFunctions)) {
            spdlog::error("papyrus_unavailable reason=register_failed");
            return false;
        }
        return true;
    }

    // Binds each native function to its name in CHIM_Functions.psc. The last argument (false) makes
    // the virtual machine run the function in step with the game's main thread, so a function may
    // read game objects safely. Pass true only for a function that touches no game state.
    bool Papyrus::registerFunctions(RE::BSScript::IVirtualMachine* argVm) {
        if (!argVm) {
            spdlog::error("papyrus_functions_not_registered reason=no_virtual_machine");
            return false;
        }
        argVm->RegisterFunction("getChimServerVersion", SCRIPT_NAME, getChimServerVersion, false);
        spdlog::info("papyrus_functions_registered script={}", SCRIPT_NAME);
        return true;
    }

    // Placeholder until the server reports its version, for example in a future handshake;
    // scripts can already call it and check for "unknown".
    std::string Papyrus::getChimServerVersion(RE::StaticFunctionTag*) {
        return UNKNOWN_SERVER_VERSION;
    }
}
