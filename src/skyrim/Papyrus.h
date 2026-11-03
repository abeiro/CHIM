// Native functions that chim.dll offers to Papyrus, declared in papyrus/Source/CHIM_Functions.psc.
// CHIM's own scripts and other mods call them as global functions, for example
// CHIM_Functions.getChimServerVersion(). This file is the one place where they are registered.

#pragma once

#include <string>

namespace chim {
    // Registers the CHIM_Functions native functions with the Papyrus virtual machine and holds
    // their implementations. New functions are added here and to CHIM_Functions.psc together.
    class Papyrus {
    public:
        // Papyrus script that declares the native functions. Must match its Scriptname line.
        static constexpr auto SCRIPT_NAME = "CHIM_Functions";
        // Returned by getChimServerVersion until the plugin learns the server version.
        static constexpr auto UNKNOWN_SERVER_VERSION = "unknown";

        // Asks SKSE to call registerFunctions when the virtual machine is ready. Must be called from
        // the plugin entry point. Returns false, and logs why, when SKSE has no Papyrus interface;
        // the plugin still works, but scripts calling CHIM_Functions then fail.
        static bool install();

    private:
        // SKSE callback: binds every native function to SCRIPT_NAME. Runs once on the main thread
        // while the game starts. Returns false when the virtual machine is missing.
        static bool registerFunctions(RE::BSScript::IVirtualMachine* argVm);

        // CHIM_Functions.getChimServerVersion(). Stub for now: the server does not report its version
        // to the plugin yet, so it always returns UNKNOWN_SERVER_VERSION.
        static std::string getChimServerVersion(RE::StaticFunctionTag*);
    };
}
