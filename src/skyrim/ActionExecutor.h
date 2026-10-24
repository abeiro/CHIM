// The Skyrim side of native actions: what ActionBridge may read from the running game. It
// resolves rids to loaded actors with ActorTargeting's placed provenance and checks the load
// through GameState. No action handler exists yet, so it implements no capability, offers no
// NPC and never acts; nothing in chim.ini can change that. Created at plugin load and never
// destroyed.

#pragma once

#include "features/actions/ActionBridge.h"
#include "skyrim/GameState.h"

#include <cstdint>
#include <string>
#include <vector>

namespace chim {
    // ActionWorld for chim.dll. capabilities() is any thread; every other method is game
    // thread only and reads, never changes, game objects.
    class ActionExecutor final : public ActionWorld {
    public:
        // Keeps a reference to the process-lifetime load state.
        explicit ActionExecutor(GameState& argState);

        ActionExecutor(const ActionExecutor&) = delete;
        ActionExecutor& operator=(const ActionExecutor&) = delete;

        // Empty until a real handler exists (batch 4), so nothing is registered or claimed.
        std::vector<std::string> capabilities() const override;

        // A game is loaded in exactly argLoadGeneration and no Main Menu or loading screen is open.
        bool loadCurrent(std::uint32_t argLoadGeneration) override;

        // Empty: no list of NPCs the server knows exists yet, and none is guessed.
        std::vector<ActionBinding> knownBindings() override;

        // A placed, loaded, enabled, living, non-player actor with unambiguous provenance.
        const char* loadedActor(std::uint32_t argRid, ActionBinding& argOut) override;

        // Never reached while capabilities() is empty; refuses without acting.
        ActionExecution perform(const ActionCommand& argCommand) override;

    private:
        GameState& memberState;
    };
}
