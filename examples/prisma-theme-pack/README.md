# Example CHIM 4 theme pack: bronze

A small loose-file theme pack for the CHIM 4 Prisma pages. It warms the default dark look with a
bronze accent and adds three original images of its own: a panel frame, a header divider and a CHIM
icon. The red, green and blue states, the white keyboard focus ring and every layout stay as they are.
It is an example for pack authors; the CHIM build and deploy do not install it.

The full author guide is [docs/design/prisma-themes.md](../../docs/design/prisma-themes.md).

## What is in the pack

Only the `PrismaUI` folder is the pack. This README stays out of the archive.

```
PrismaUI/views/CHIM4/theme/override.css               tokens only, on :root
PrismaUI/views/CHIM4/theme/example-bronze-frame.png   96 x 96, nine-slice, cut 24 px from each edge
PrismaUI/views/CHIM4/theme/example-bronze-divider.png 228 x 44, drawn at 114 x 22
PrismaUI/views/CHIM4/theme/example-bronze-icon.png    64 x 64, shown in a 32 x 32 box
```

The images are simple geometry drawn for this example (a diamond-cornered double line, a line with a
centre diamond, a cog) and may be reused or changed freely. Their names start with `example-bronze-`
so they never replace a CHIM file or another pack's image.

## Install

1. Make an archive (zip or 7z) whose root holds the `PrismaUI` folder above, and nothing else.
2. Install it with your mod manager like any loose-file mod. It ends up as
   `Data/PrismaUI/views/CHIM4/theme/override.css` plus the three images.
3. CHIM ships its own empty `theme/override.css`, so the two conflict. Make this pack the winner of
   that conflict and confirm the winner in your mod manager's file-conflict view or rules.
   Only one pack can be active. This pack must also win over any other installed theme pack.
4. Restart the game. Prisma may keep the old file until the game restarts.

Without a mod manager, copy `PrismaUI` into the game's `Data` folder, after keeping a copy of CHIM's
`Data/PrismaUI/views/CHIM4/theme/override.css`.

## Uninstall

Disable or remove the pack in the mod manager and restart the game. CHIM's empty `override.css` is
used again and the default look returns exactly. Without a mod manager, put CHIM's `override.css`
back, delete the three `example-bronze-*.png` files and restart the game.

## Check it

- The CHIM menu shows the bronze cog beside its title, bronze diamond corners on its frame and a
  bronze divider under its header. The footer help line is a warm grey at rest and light gold while
  it shows help.
- Chat's neutral buttons are warmer; Send, Clear Text, Cancel reply, Soulgaze, Stop and the disabled
  buttons keep their meaning colours.
- Tab through every page: the white focus ring still shows on every control, and Escape still closes.
- If an image is missing, that panel shows a plain bronze line instead of the frame, and the icon box
  shows the engine's broken-picture sign. Nothing moves.

## Make your own from it

Change the token values in `override.css`, replace the images with your own (keep a prefix of your
own in their names) and follow the author checklist in the guide. To change the type, set
`--chim-font-body`, `--chim-font-control`, `--chim-font-hud` or `--chim-font-display` to a list of
installed faces that ends with a generic family, then check the narrow layout: a different face can
change heading heights and label widths. Do not bundle a font unless its licence allows it.
