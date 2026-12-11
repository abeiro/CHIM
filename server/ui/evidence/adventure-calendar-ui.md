# Adventure calendar UI

The Roleplay Adventure Log now opens native month counts and bounded day
records, using the contracts in `event-calendar-read.md` and
`event-calendar-day-read.md`. This replaces only the calendar/day placeholder.
People/location presentation, location grouping, complete downloads and event
types without native producers remain incomplete.

## Behavior

- Explicit saved playthrough selection is retained in month, day, page, refresh
  and full-record links. An absent selection uses the active playthrough once;
  an invalid or missing explicit selection never falls back. No calendar request
  is made without a resolved scope. Playthrough choices include later pages.
- UTC defaults to today's UTC date, with month navigation and a month input.
  Tamrielic time defaults to native game day zero (17 Last Seed, 4E 201), with
  month navigation and a game-day input. Month lengths/labels come from the
  server. Before-epoch dates are unavailable. Date cells are in ordinal order;
  no native weekday model is invented.
- Day pages show 50 stored narrative previews, exact event IDs, recorded times
  with their stored offsets and raw native game times. Text is escaped and
  truncation is explicit. Full-record links retain scope and use the existing
  Events viewer only within its safe numeric ID range. Larger IDs remain exact
  text with an explicit viewer limitation.
- Native forms and links reload the selection. Disposed pages ignore late
  responses. Responses are checked for scope, clock/day, paging, counts, duplicate
  IDs and preview shape before rendering. A day failure retains the calendar and
  offers retry. Month/day count changes are visible; multiple requests are not
  represented as a frozen snapshot or complete export.
- Calendar cells have accessible date/count names and current-date state. Focus
  styles and a scoped three-column narrow layout are supplied. These are source
  properties; actual browser keyboard/layout acceptance remains open.

## Evidence, 2026-11-14

- 19 focused simulated DOM groups execute the complete module. They cover UTC
  leap/month/year bounds, native epoch/next-month anchor, first/last/empty pages,
  scope retention, invalid selections before reads, more than 500 scope choices,
  foreign/malformed responses, escaped script-like text, exact oversized IDs,
  Unicode truncation, day retry, concurrent count changes and page disposal.
- 15 real isolated HTTP/composed DOM groups cover all three application mounts:
  actual PHP/Twig shell and asset routing, exact served client source, four
  neighboring Roleplay modules remaining separate, and both calendar clocks
  composed against real isolated GET APIs. Temporary data/content is not retained.
- JavaScript syntax, changed PHP lint and complete diff checks pass. No new
  repository tests or dependencies; no backend changes in this component.

Scratch probes/results live outside Git in
`artifacts/chevo-web-adventure-calendar-ui/`.

The UI worker remained unavailable within its reported quota window;
implementation used the user's explicit fallback. No independent review is claimed.
The official Windows browser environment remains policy-blocked; simulated DOM
and real HTTP checks do not establish visual, keyboard or browser navigation
acceptance. No production deployment, game/rig test or provider call occurred.

Base: day-record draft #195, `a0c4134d0d02a114d402bb8d59c2a924c27f508c`.
Fetched unstable remains `3a810f24c20d745774271be85e75f4a095bc5e44`;
this component does not claim target integration. The target's recent context,
prompt and profile-generator work remains separate from these UI paths.
