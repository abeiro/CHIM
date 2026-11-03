# Coding standards for CHIM 4.0

The parent MonoRepo/AGENTS.md applies. These instructions add the user's repository-specific coding standards.

## Required build and review checklist

1. Read [coding_standards.txt](coding_standards.txt) before implementation or review. It contains separate PHP and C++ sections; apply the relevant language section and general principles.
2. Inspect the current architecture, interfaces and existing changes before editing. Preserve unrelated work.
3. Follow the supplied standards in new code. Review changed code for purpose comments, method comments, naming, formatting, ownership, error handling and resource/thread safety as applicable.
4. Include a **Coding standards check** in the build/review result: rules checked, remaining violations or justified exceptions, and exact validation performed. Do not claim compliance from a successful build alone.
5. The [baseline review](reference/docs/coding-standards-review.md) covers the previous implementation kept under `reference/`. Use it as a list of mistakes to avoid in new code; it does not describe the current source.

## C++ guidance

- Read the C++ Coding Principles section, including formatting, thread safety, ownership and game-thread requirements.
- New first-party code follows the supplied camelCase, UPPER_SNAKE_CASE, four-space and same-line brace rules. Existing naming differences are recorded gaps, not a reason to ask the user to choose the standard again.
- Preserve external SDK overrides, entry points and protocol names. Do not reformat the supplied PrismaUI_API.h SDK header for style.
- Inspect the target's C++ version and build configuration. Respect Skyrim thread affinity, resource lifetimes, bounded queues and cancellation.
- Build affected targets when implementation changes. A successful build is not in-game verification; do not launch the game without authorization.

## Scope and existing gaps

The supplied coding_standards.txt is retained verbatim in both ChimServer and CHIM_4. Keep their copies synchronized when the user changes the standards.

Keep external/API-required identifiers and wire formats stable. The suggested folder layout is guidance, not an instruction to move files automatically. Avoid mass formatting or architectural rewrites during unrelated feature work. Address existing gaps in focused changes and report deviations explicitly; the user has already selected these standards for new work.

The review report is dated evidence, not additional policy. Do not turn speculative review findings into permanent architectural rules. Never claim deployed, runtime-tested or in-game verified without matching evidence.