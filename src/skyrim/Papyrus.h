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

        // Papyrus script with CHIM's global helper functions, papyrus/Source/CHIM_Helpers.psc.
        static constexpr auto HELPERS_SCRIPT = "CHIM_Helpers";

        // Game thread only. Queues CHIM_Helpers.FakeDialogueWith(npc, listener, 0, 1) as an NPC line
        // starts: it sends the CHIM_SpeechStarted mod event and makes speaker and listener look at
        // each other. The talking animation is not used yet (0). Does nothing without the VM or actors.
        static void fakeDialogueWith(RE::Actor* argNpc, RE::Actor* argListener);

        // Game thread only. Queues CHIM_Helpers.EndDialogue(npc) as an NPC line ends: it clears the
        // speaker's look-at and sends the CHIM_SpeechStopped mod event.
        static void endDialogue(RE::Actor* argNpc);

        // Game thread only. Queues CHIM_Helpers.ClearLookAt(npc): ends head tracking that
        // FakeDialogueWith set, for example on a listener once its vanilla voice comes back.
        static void clearLookAt(RE::Actor* argNpc);

        // Game thread only. Queues CHIM_Helpers.InspectTarget(npc, target, actionId): the NPC walks to the
        // target, kneels by a dead one, and calls sendActionObservation and requestActionDialogue.
        static void inspectTarget(RE::Actor* argNpc, RE::Actor* argTarget, const std::string& argActionId);

    private:
        // SKSE callback: binds every native function to SCRIPT_NAME. Runs once on the main thread
        // while the game starts. Returns false when the virtual machine is missing.
        static bool registerFunctions(RE::BSScript::IVirtualMachine* argVm);

        // CHIM_Functions.getChimServerVersion(). Stub for now: the server does not report its version
        // to the plugin yet, so it always returns UNKNOWN_SERVER_VERSION.
        static std::string getChimServerVersion(RE::StaticFunctionTag*);

        // CHIM_Functions.sendActionObservation(npc, target, actionId): reads what npc sees of target for the
        // started dialogue action actionId (DialogueActions::sendObservation). False when no such action runs.
        static bool sendActionObservation(RE::StaticFunctionTag*, RE::Actor* argNpc, RE::Actor* argTarget, std::string argActionId);

        // CHIM_Functions.requestActionDialogue(npc, actionId): asks the server for npc's comment on what it
        // saw (DialogueActions::requestDialogue) and ends the action. False when nothing was sent.
        static bool requestActionDialogue(RE::StaticFunctionTag*, RE::Actor* argNpc, std::string argActionId);
    };
}
