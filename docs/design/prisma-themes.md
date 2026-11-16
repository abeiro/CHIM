# CHIM Prisma theme packs

All eleven CHIM pages in `Data/PrismaUI/views/CHIM4` share one look: dark translucent panels in the
kit's thin silver knotwork frame, off-white text and a white keyboard focus ring. Red (stop, danger),
green (online) and cool blue (Soulgaze) keep their meaning. A theme pack changes this look by replacing
one file. It cannot add controls or settings, and it changes no page logic.

## Files and load order

Each page links, in this order:

1. its own stylesheet(s), for example `chat.css`;
2. `theme/default.css`: the tokens below on `:root`, then rules scoped by each page's root element ID;
3. `theme/override.css`: shipped with no rules. A theme pack replaces this file.

`override.css` loads last, so a token it sets on `:root` wins over `default.css`. A rule in it wins
when its selector is at least as specific as the rule it replaces. Start every rule with the page's
root ID, as `default.css` does: `#focus-chatbox-shell`, `#chim-chatbox`, `#narrator-panel`,
`#narrator-cue`, `#master-modal`, `#utilities-modal`, `#settings-modal` (CHIM Actions),
`#chim-confirmation`, `#chim-status-hud`, `#chim-overlay`, `#chim-history-panel`, `#npc-view`
(Terminator View), `#settings-shell` and `#editor-modal` (Settings) and `#browser-container`.

## Package layout

A pack is loose files installed into `Data`. Its archive holds, from the archive root:

```
PrismaUI/views/CHIM4/theme/override.css
PrismaUI/views/CHIM4/theme/<pack images>.png     (optional)
```

`examples/prisma-theme-pack` in this repository is such a pack: a warm bronze accent set by tokens
only. It is an example and is not installed by the build or the deploy.

Only one pack can be active, because every pack writes the same `override.css`. When several are
installed, the mod manager's priority decides which file wins. Disable or remove the pack to return
to the default look: the shipped empty `override.css` is used again.

## Tokens

Set these on `:root` in `override.css`. Colours take any CSS colour; fills may be gradients.

| Group | Tokens |
| --- | --- |
| Surfaces | `--chim-surface`, `--chim-surface-strong`, `--chim-surface-sunken`, `--chim-surface-popover`, `--chim-surface-raised`, `--chim-surface-raised-hover`, `--chim-backdrop-band`, `--chim-option-fill` |
| Lines | `--chim-frame`, `--chim-frame-dim`, `--chim-frame-bright` |
| Text | `--chim-text`, `--chim-text-strong`, `--chim-text-muted`, `--chim-text-dim`, `--chim-heading`, `--chim-speaker-player`, `--chim-speaker-npc` |
| Focus | `--chim-focus`, `--chim-focus-halo` |
| Buttons | `--chim-button-fill`, `--chim-button-fill-hover`, `--chim-primary-fill`, `--chim-primary-fill-hover` |
| Switches, open tabs | `--chim-toggle-on-border`, `--chim-toggle-on-fill`, `--chim-toggle-on-fill-hover` |
| Meaning | `--chim-danger-border`, `--chim-danger-fill`, `--chim-danger-border-hover`, `--chim-danger-fill-hover`, `--chim-stop-border`, `--chim-stop-fill`, `--chim-stop-fill-hover`, `--chim-soulgaze-border`, `--chim-soulgaze-fill`, `--chim-soulgaze-border-hover`, `--chim-soulgaze-fill-hover`, `--chim-good-border`, `--chim-good-fill`, `--chim-good-text`, `--chim-bad-border`, `--chim-bad-fill`, `--chim-bad-text`, `--chim-progress-fill` |
| Type | `--chim-font-display` (headings and small labels only) |
| Art | `--chim-frame-image`, `--chim-frame-slice`, `--chim-close-image`, `--chim-close-hover-image`, `--chim-divider-image` |

Keep the meaning colours recognisable and keep the focus ring different from the switch On state:
players rely on both. Buttons, inputs and the mini HUD badges keep each page's own font, so their sizes
do not change. Some tints keep fixed values from the approved prototype, so tokens do not change
them: Chat's neutral and Stop hover buttons, small silver washes, the status card fill and Settings' marks.

## Images

A `url()` in `override.css` is relative to the `theme` folder, like those in `default.css`:
`url('../images/panel-small.png')` is the shipped kit art, `url('pack-frame.png')` is the pack's own
file beside `override.css`. Use local files only. Existing kit images do not need to be copied.

The panel frame is a nine-slice image drawn with `border-image` over each panel's existing border:

- The image is cut `--chim-frame-slice` pixels from each edge (28 for the kit's `panel-small.png`).
  The four corners are scaled evenly to the band width below, never distorted; the edges and centre
  stretch, so put ornaments in the corners and keep edges plain enough to stretch.
- The frame is painted in a 12 px band (14 px on the menus, 9 px on the mini HUD) that reaches 3 to
  5 px outside the panel. It does not change layout or click areas.
- Use a PNG with a transparent outside. Tokens do not recolour frame art; a different frame colour
  needs a different image.
- The divider is drawn at 114 x 22 px and the close images are fitted inside their buttons, unstretched.

## Fallback

- A missing or broken image leaves the plain `--chim-frame` border (or no ornament) in its place.
- `--chim-font-display` is a list of installed fonts. CHIM bundles no font; the default list names a
  condensed face first and ends with common system faces. A pack may name other installed fonts.
  Loading font files from a pack (`@font-face`) is not tested and not recommended.

Both were checked in a desktop browser only. Prisma in the game may differ.

## Limits

- **CSS is not a sandbox.** An override can hide, move or cover controls, remove the focus ring or
  make text unreadable. Packs are trusted local files: change appearance only, never `display`,
  `position`, sizes or `pointer-events`, and test every page with the keyboard.
- No remote URLs, `@import` or `!important`.
- The server browser themes only its local frame, buttons and close question. The server page inside
  the frame is remote content and keeps its own look.
- Whether Prisma reloads a changed `override.css` without restarting the game, and whether it caches
  it, is not known yet. Restart the game after installing, changing or removing a pack.
- Not yet verified in the game: `border-image-outset`, custom properties, `outline-offset`,
  `:focus-visible` and installed fonts in Prisma's renderer.
