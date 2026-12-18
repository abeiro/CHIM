# ConfigManager: settings hierarchy

Status: implemented. The README describes how it works now.

## What was decided

- Keys are dotted, with the group as their first part (`context.max_events`).
  The old UPPER_SNAKE names are still accepted, and the stored rows were
  renamed by a migration.
- Each setting is declared once in `SETTINGS`: type, range, default, scopes
  and a description.
- Scopes are `global`, `profile` and `npc`. The value for an NPC is its own,
  else its profile's (or the legacy fallback profile's), else, for a profile-scoped
  key, the NPC defaults profile's, else the global one, else the default.
- The NPC defaults profile is a protected `core_profiles` row with the
  immutable role `npc_defaults`. Its settings apply per key; it is never a
  named or assignable profile. Its prompt is a structural Fallback Profile
  Prompt, edited separately, used when an NPC has no profile or its profile's
  prompt is null; a named profile's explicitly blank prompt blocks it.
- Profile and NPC overrides live in a `settings` object of their metadata,
  not in a table of their own.
- Every context event type that may be left out has a switch,
  `context.include.<type>`, with every scope.
- The Recollections (internally middle-term) switch became `memory.middle_term.enabled`, with every
  scope. `MemoryDAO` resolves it in SQL in the same order, NPC defaults
  included, with the global value passed in.

## Next steps

1. Check the `settings` object when a profile or an NPC is saved through the
   edit API, so an invalid override is refused instead of skipped.
2. Let the edit API show `explain()` for one NPC, so the UI can say
   "Global: on, profile Scholars: off".
3. Move other per-NPC switches into the hierarchy when they come up.
4. Global → profile → character settings: `SettingsProjection` previews the
   data change and checks parity; `SettingsMigration` applies and rolls it
   back, seeding the Global connector settings of the four dialogue modes,
   the NPC voice and vision from the legacy fallback profile row. The limits are in
   `SettingsProjection::LIMITATIONS`; see README.md, "Settings migration".
