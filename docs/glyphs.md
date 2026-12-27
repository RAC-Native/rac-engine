# The games' lettering and buttons at the output's resolution

`rac::glyphs` (`src/rac/glyphs/`, opt-in) draws the letters and the controller's buttons a game shows in its menus and HUD
from outlines, at the density the picture has. The outlines are drawn for RAC Native, after each game's look: nothing of a
game's font or icons is in this repository, traced or scaled.

RAC1, RAC2 and RAC3 each made this for themselves (their `icons/` are the same 17 drawings, their area filter the same code).
The module is RAC3's, moved; Deadlocked is the first to use it, with a face of its own (its lettering is narrower than Veldin).

| here | what |
|---|---|
| `glyphs.h` `Face` | a TrueType face from bytes in the program; `draw` fits a letter's ink into the cell the game's font gives it, so advances, kerning and baseline stay the game's |
| `Face::length`, `Face::write` | a line of text by the face's own advances and kerning, for a screen that is ours |
| `veldin()` | Veldin, the wide square letters of the third game (`art/veldin.py` writes the TTF, with fontTools) |
| `button(Button)` | the PlayStation buttons (`art/playstation/*.svg`), 16 pixels tall |
| `draw_icon` | a packed drawing at any density, filtered by area |
| `Embed.cmake` `rac_engine_embed` | a font's or a strip's bytes as an array in a header, for a game's own drawings too |
| `tools/glyphs/pack_svg.py` | SVGs to a strip (CairoSVG; builds do not need it, the strips are committed) |

## What stays in the game

Which texture is the font, which cell is which letter, when to swap. The usual way: keep the primitive, give it a texture of
our own as large as the game's sheet times the density, its cells drawn here, and scale the texel coordinates. The renderers
take a picture's own pixels, whatever TEX0 names, when its id has bit 62 set. The sheet is recognised by its pixels, not by its
address, and an unknown one is left alone.

## Editing the drawings

After changing an SVG or `veldin.py`:

```sh
python3 src/rac/glyphs/art/veldin.py
A=src/rac/glyphs/art
python3 tools/glyphs/pack_svg.py $A/playstation-1.abgr,$A/playstation-2.abgr --from $A/playstation \
  dpad:16x16 cross:16x16 circle:16x16 triangle:16x16 square:16x16 l1:24x16 r1:24x16 l2:24x16 r2:24x16 / \
  stick-l:16x16 stick-r:16x16 l3:16x16 r3:16x16 start:44x16 select:44x16 dpad-vertical:16x16 dpad-horizontal:16x16
```

`--check` compares instead (the committed strips are CairoSVG 2.9.1's, byte for byte).

## Checks

`tests/glyphs`: every letter of the five languages is there, a letter never leaves its cell, a button keeps its coverage at
every density. Against RAC3's own copy (its `src/host/ui_assets.h`, rac3 `700e548`), 18,851 letters and buttons at densities
2 to 8: the same pixels.
