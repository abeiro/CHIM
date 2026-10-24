# Local Controls

Master Menu > Controls shows seven retained actions in plan order. Only Prisma Chat and Master Menu have keyboard handlers in this client. The other five are Unavailable. This is a read-only startup view, independent of server settings, not full MCM parity.

Edit Data/SKSE/Plugins/chim.ini while Skyrim is stopped, then restart. [Chat] ToggleKey defaults to 66 (F8); [Menu] ToggleKey defaults to 67 (F9) only when omitted. Explicit 0 or -1 unbinds. Plain decimal keyboard codes 1..255 are accepted; empty, malformed, signed, hex, trailing junk, overflow and unsupported device codes disable only that action. Diagnostics never echo the invalid value. Duplicate entries use the last explicit value, consistent with the line parser.

The view distinguishes configured and effective codes, INI versus default, and closed reasons. Equal nonzero keys preserve Chat and disable Menu without rewriting either configured value. Disabled Menu may make the entire menu unreachable: restore a valid different Menu code in the INI and restart. Missing PrismaUI requires INI configuration. Disabled Chat key still allows the existing Master Menu Chat button, subject to normal chat availability.

No INI writes, live rebind, extra listeners, load-time registration, server call for Controls, save/VM lookup, serializer, ESP or automatic old-save migration. Human-known legacy keyboard choices can be transferred manually only to the two supported roles. Codes 256..281, controller/VR inputs and mixed legacy/new input ownership are unsupported. No old ESP removal/renaming or saved-state recovery is implied.
