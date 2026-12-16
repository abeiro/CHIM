// Shared access to Phantasm, the optional actor and item renderer another mod supplies. It finds the renderer's
// interface table and registers CHIM's one client ("chim") for its stills. Without Phantasm.dll, or with one too old,
// every call reports that nothing is available, and each feature keeps its own fallback.

#pragma once

#include <Phantasm_API.h>

#include <cstdint>

namespace chim {
    // One process-wide registration; any thread may call these.
    class Phantasm {
    public:
        // The renderer's interface table, or null when Phantasm is absent, serves another interface or reports no
        // version. A caller checks the version and the table size of each later function before using it.
        static const PHANTASM_API::Interface1* api();

        // CHIM's client, registered on first use; 0 when Phantasm is absent or refused the registration.
        static PHANTASM_API::ClientId client();
    };
}
