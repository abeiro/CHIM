// Shared access to Phantasm, the optional actor and item renderer another mod supplies. It finds the renderer's
// interface table, registers CHIM's one client ("chim") and hands the events of CHIM's live views to the feature
// that opened them. Without Phantasm.dll, or with one too old, every call reports that nothing is available, and
// each feature keeps its own fallback.

#pragma once

#include <Phantasm_API.h>

#include <cstdint>

namespace chim {
    // One process-wide registration; any thread may call these.
    class Phantasm {
    public:
        // Receives the events of CHIM's live views on the game thread. Stills report through their own callback.
        using ViewEvents = void (*)(const PHANTASM_API::Event& argEvent);

        // The renderer's interface table, or null when Phantasm is absent, serves another interface or reports no
        // version. A caller checks the version and the table size of each later function before using it.
        static const PHANTASM_API::Interface1* api();

        // CHIM's client, registered on first use; 0 when Phantasm is absent or refused the registration.
        static PHANTASM_API::ClientId client();

        // Sets the one receiver of live-view events. Call once at startup, before any view opens.
        static void setViewEvents(ViewEvents argReceiver);
    };
}
