# Oghma map backdrop: sources

The NPC editor's Oghma map tab (`npc-oghma-map.js`, styled in `npc-cards.css`) draws these images behind the map.
They are made from textures in Skyrim Special Edition. All but one come from the Dragonborn DLC (Apocrypha).
They were read from the game's archives, resized and recompressed. The game files were not changed.

| File | Made from (archive: path) | How |
|---|---|---|
| `apocrypha-plate.webp` (1600×1000) | `Skyrim - Textures4.bsa`: `textures\dlc02\effects\dlc2cloudtile.dds`, `textures\dlc02\effects\dlc2brightcloudtile.dds`, `textures\dlc02\effects\apocryphaeyetile.dds` (sky); `textures\dlc02\effects\gradients\gradapocrypha.dds` (sky colours); `textures\dlc02\dungeons\apocrypha\bookwall01.dds` (book stacks); `textures\dlc02\effects\tentacletile.dds` (ink sea); `textures\dlc02\effects\apocryphagoop.dds` (book-stack edge); `textures\dlc02\dungeons\apocrypha\blacktomepages02.dds` (loose pages) | Tiled, tinted with the gradient's colours, layered and blurred 4 px |
| `oghma-infinium.webp` (512×512) | `Skyrim - Textures3.bsa`: `textures\clutter\books\largebookohgma01.dds` (the Oghma Infinium's own book texture, from the base game) | Resized |
| `apocrypha-ink.webp` (1600×320, with transparency) | `Skyrim - Textures4.bsa`: `textures\dlc02\effects\tentacletile.dds` (ink), `textures\dlc02\effects\apocryphagoop.dds` and `textures\dlc02\effects\apocryphagoopsoak.dds` (the ink's wavy edge) | Ink tile cut by the goop edges' alpha |

The page blurs, darkens and fades these further. No in-game screenshot is used.
