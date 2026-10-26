# Prisma appearance

The current CHIM appearance remains the default. An optional **SkyUI-inspired** palette uses original muted greys, restrained borders and clear focus/error colours in the same chat, Master Menu, Settings/details subpages, Status Bar and MiniHUD assets. It does not import third-party assets or detect installed UI mods. Layout, fonts, available features and command/input behavior stay unchanged.

## Select a theme

Edit `Data/SKSE/Plugins/chim.ini` while Skyrim is stopped, then restart:

```ini
[Appearance]
Theme=skyui_inspired
SurfaceOpacity=100
```

`Theme` is exactly `chim` or `skyui_inspired`. `SurfaceOpacity` is an integer from **85 through 100**, as a percentage of that theme's normal panel background alpha. It changes surfaces, not whole-view/text opacity. The inspired HUD uses a more opaque dark background for readability; CHIM's original HUD alpha remains the default. This is a bounded presentation preference, not a guarantee for every game scene or display.

Missing values use `chim` and `100`. Invalid explicit values use those defaults independently. Master Menu → Settings displays effective values, whether they came from the INI/default/invalid-setting fallback, and the restart requirement. The appearance indication does not write this file or any server setting; existing unrelated Settings controls retain their behavior. Older native clients omit appearance metadata: the pages keep the original CHIM appearance and explain that native appearance settings are unavailable.

## Boundaries

One shared `appearance.css` palette and `appearance.js` reader extend the existing asset tree. The native startup reader projects only a closed theme name, bounded opacity and fixed provenance labels. Its JSON contains no raw INI text, CSS, URL or path. Existing game-thread renders deliver it separately from unchanged feature snapshots. The page applies only known attributes and numeric alpha properties. Theme rendering sends no native command, opens no microphone, changes no target, takes no focus and makes no network request.

There is no live appearance editor, persistence in browser storage, arbitrary stylesheet loading, third-party theme integration, font/position editor, server-global setting or per-character appearance setting. Full editable appearance and compatibility work require a separately selected stage. Theme changes require restart; actual Prisma/Ultralight rendering and view lifecycle still need an authorized in-game test. A page reload receives the startup projection on its next native render; no instant hot-reload guarantee is made for otherwise unchanged passive views.

## Validation

Evidence is outside source under `D:/build/chim4-campaign/s99`. Actual startup parser/projection checks cover closed values, bounds, fallback and input preservation. Exact-source desktop/narrow browser checks compare default pixels with S98 across all four views, test both themes/opacity bounds, old-native omission, error/disabled/focus/draft/narrator states, inert styling and existing PTT/AUTO page behavior. A separate Settings check consumes compiled metadata; palette arithmetic is scoped to selected normal text. Browser screenshots do not prove native in-game pixels, focus, task timing or gameplay. No server changes, real provider/device, laptop/game, installed settings or deployment are included.
