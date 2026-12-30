# Skins: one engine system for all four games

Status, 2026-12-16: S1 is built and merged here; S2 is built on rac1's `claude/project-thread-qqsctj` (463b2df7, from
`local/split-screen`), not merged; S2b and the later steps are not started. Daino's answers are in "Decided".

**Who works on it** (Daino, 2026-12-15): **S2b, the detail layers, is Codex's**, with their extension to 2D textures
(icons, HUD, menus, fonts): branches from `engine-1.0` here and from `native/1.0` in rac1. No other session starts work on
them. S2 and its merge into rac1's split screen stay with the sessions that wrote them. S3 touches the network code and S4
the native renderer: neither starts without Daino's word. rac1's HUD, Quick Select and menu look are Codex's too
(`options-menu.md`).

Asked by Daino on 2026-12-15 after Anya posted three prototype
multiplayer skins in rac1 issue #202 ("call for MP testers"). Branch `claude/project-thread-qqsctj`, from `engine-1.0` 0409424.

## Why

A skin changes how a player's character looks and nothing else. Today:

| Game | What the original has | What our port does with it | Engine side |
|------|----------------------|----------------------------|-------------|
| RAC1 | no skins | texture packs by content hash (`mods/<m>/textures/<hash>.png`, `src/game/render/texture_mods.*`): global, every copy of a texture changes, so every Ratchet changes together | none (`docs/modding.md` lists the texture pack as rac1's own) |
| RAC2 | armour sets that change Ratchet's look as he buys them (a different model for the hero) | the game's own code, recompiled; nothing native knows about it | none |
| RAC3 | skins in single player (unlocked, chosen in the game's menus) and character skins in multiplayer | the game's own code, recompiled; nothing native knows about it | none |
| Deadlocked | skins in single player, co-op and multiplayer | the game's own code, recompiled; nothing native knows about it | none |

The "original" column is what the games themselves offer, as players know them; where in each game's code the choice is
made is not located yet (step S5). A search of the five repositories (2026-12-15: rac-engine `engine-1.0`, `design/native`, `net`; rac1 `main`; rac2 `polish`;
rac3 `wip/view-once`; Deadlocked `main`) finds no skin or costume code of ours anywhere: every "skin" in the code is
*skinning* (posing a mesh by its joints). So the skins of RAC2, RAC3 and Deadlocked work only because the original's code
runs; RAC1 has none; and no game can give one player a look different from another's except through the original's own
multiplayer code.

What Daino wants: one skin system in the engine, so a skin can be put on any game's hero, RAC1 and RAC2 included, and in
online play every player sees the others' skins.

## What Anya posted

Three 512 x 512 images on rac1 #202 (2026-12-15 12:43Z): `pseudorivet`, `toastyplayer3`, `fadedplayer4`. In her words they
are prototype multiplayer skins that "should load fine as long as the player model uses these UVs overwriting Ratchet's
base": each is a full replacement of Ratchet's body texture, painted on his UV layout, one per extra player (players 2, 3, 4).
So the first kind of skin the engine must take is exactly this: **a texture painted on the hero's existing UVs, for one
player**. They are her work and stay hers: not committed here; a skin pack for testing is installed as a mod.

## The model

A **skin** is a named set of changes to one character model, applied to some objects and not others:

1. **Texture skin** (first, covers Anya's): for a model, a list of `texture -> replacement image` pairs. The texture is named
   by the content hash rac1's texture packs already use (FNV-1a 64 over width, height and the decoded RGBA, as
   `texture_mods.h`), so the existing dump (`RAC1_TEX_DUMP`) is how a painter finds Ratchet's textures and their UVs.
2. **Tint skin**: colours only, for the model's tinted parts (`Object::tint`, already in the scene contract) and an overall
   multiply. Cheap, needs no art: the default way to tell players apart when no skin is installed.
3. **Model skin** (later): another mesh on the same skeleton (the originals' own armours and skins are this kind). Needs the
   cooked models of `docs/modding.md` (`tools/cook/models.py`) and the same joint count and order.

The difference from a texture pack: a texture pack changes a texture **everywhere**; a skin changes it **on the objects it is
put on** (player 2's Ratchet and not player 1's).

### Files

A skin is a folder in a mod (`rac::content` finds it, with the mods' priority rules):

```
mods/<mod>/skins/<id>/skin.json
mods/<mod>/skins/<id>/<anything>.png
```

```json
{
  "name": "Pseudo Rivet",
  "game": "rac1",
  "character": "hero",
  "author": "...",
  "textures": { "3f2a9c...": "body.png" },
  "tint": "ffffff",
  "slot_default": 2
}
```

- `character` is a name the game gives (`hero`, `clank`, `qwark`, multiplayer characters): the game maps it to its
  model(s), so a skin does not name a game's internal class numbers.
- `game` may be a list, or `"*"` for a tint-only skin.
- `slot_default`: optional, the player number this skin is put on when the player has chosen none (Anya's three: 2, 3, 4).
- A skin's identity online is its id and the hash of its files (`stamp`), as the mods' stamps in `modding.md`.

### Optional eye colour

`"eyes": "#3aa0ff"` gives the peak colour of a pulse. Use exactly six hex
digits after `#`, in either case. The parser stores `Skin::eyes` as an
optional `0xRRGGBB`. Only RAC1's Clank renderer uses it today. A missing
value keeps the game's colour. An invalid value produces one `[skins]`
diagnostic and leaves valid textures usable.

```json
{"name":"Blue Clank","game":"rac1","character":"clank","eyes":"#3aa0ff","textures":{}}
```

A valid `eyes` allows the entire `textures` member to be omitted. If present
it must still be an object. Keep `"textures": {}` for older readers, which
ignore `eyes` but require that object. The file stamp already covers the
colour because it includes all of `skin.json`.

## Engine side

New module `rac::skin` (`src/rac/skin/`), no game code in it:

- `Catalog`: reads the skins of the mods that are on, checks them (sizes, power of two or not, the hash names well formed,
  `character` known to the game), keeps the decoded images with their mip chains (the `Image` of `texture_mods.h`, moved
  into the engine). Lists them for the menus.
- `Assignment`: which skin each player (and each object key) wears: `set(player, skin_id)`, `skin_of(object_key)`. The game
  says which objects are which player's hero; the engine does not guess.
- The lookup the renderers call: `const Image* replace(skin, texture_hash)`, and `tint_of(skin)`. Without skins on, one
  branch and nothing else (vanilla stays byte-identical).

Where it plugs in, by renderer:

1. **Native object renderer** (`rac::scene::ObjectRenderer`, `design/native`, N3): `Object` gets `std::uint16_t skin` (0:
   none). The renderer builds, once per skin and model, a second texture range for the replaced textures (their layers in
   the texture array), and an object with a skin reads those layers. One more draw group per (model, skin) in use: at most
   4 players, so at most 4 more groups. This is the target: RAC1 is the first game on it (`integ/rac1-scene`).
2. **MRP renderers of today** (rac1 `mrp_moby_renderer`, rac2/rac3/Deadlocked MRP on `rac::gs_gpu`): until each game's
   objects are on the native renderer, the moby draw that already looks a texture up by hash for texture packs asks the skin
   of the moby being drawn first. Same hash, same image type: the texture pack code becomes the "no skin" case of the skin
   lookup.
3. **The faithful (GS-emulated) path** gets no skins: it draws the original.

### Games

Each game gives the engine three small things (its adapter, in the game's repo):

| | RAC1 | RAC2 | RAC3 | Deadlocked |
|-|------|------|------|------------|
| which objects are player N's hero | each hero's moby, from the multi-hero work (to confirm where it is kept) | to find (single player: one hero) | its multiplayer player table (`docs/reversing/multiplayer.md`) | its player table |
| `character` -> models | `hero` -> Ratchet's class | `hero` -> Ratchet's class and the armour classes | `hero` + its MP characters | the same |
| the original's skins | none | armours: kept as they are; a skin is put over whatever armour is worn | kept as they are; a texture skin applies to the skin model in use if its hashes match, else is skipped (logged) | as RAC3 |

The original's own skin choice stays the game's (RAC3's and Deadlocked's menus, RAC2's armour). Making the originals' skins
selectable from the engine's menu (for example RAC3's skins in RAC1) is the model-skin step and the cross-game assets of
`modding.md`, not the first step.

### Online and split screen

- A skin is cosmetic: it never enters the simulation, so it does not touch lockstep or the RAM checks.
- Each player's choice travels with their name in the lobby's table as `SessionPlayer::look`, a string of the game's own
  (RAC1: the skin's stamp and id). It comes after the part an older peer reads, so no protocol version changes;
  `Session::set_local_looks` changes it at any time (engine.session 4).
- A peer that has the same skin (same stamp) shows it; one that has not shows that player's default (`slot_default` or the
  tint for that player number) and says so in the lobby row. Sending the skin's files to the peers (a few hundred KB) is a
  later step, through the host, with a size cap.
- Split screen: one catalog, one assignment per local player; the same.

### Menus

Real game menus, the game's style (Daino's rule for online UI): a "Skin" choice in the multiplayer lobby screen per local
player, and in single player in the options. Not in the debug menu (the debug menu may list and reload skins for painters).

## Plan

| Step | What | Where | Check |
|------|------|-------|-------|
| S0 | this document; Daino's OK | rac-engine | - |
| S1 | `rac::skin` module: catalog, `skin.json`, recipes (mask, recolour, overlay, diff) applied to the original, image decode and mips (texture_mods' `Image` moved in), assignment with the random free default; `tools/skin/make_recipe.py`; unit tests on made-up textures | rac-engine | tests on made-up skins (no game assets) |
| S2 | RAC1, MRP path: per-moby skin lookup beside the texture packs; player N's hero gets skin N; `RAC1_SKIN_P<n>=<id>` for testing | rac1 work branch | rac1 smoke + texture-pack tour byte-identical with skins off; Anya's three on players 2-4 in a split-screen run (her files, installed locally, never committed) |
| S2b (Codex) | detail layers, 3D and 2D textures: bilinear resize, layer list with blend modes and opacity, the setup step and the graphics option; region masks from Anya's UV regions; materials per region | rac-engine, rac1 | exact compositing tests on made-up textures; a run with the option on and off |
| S3 | lobby carries `{name, skin}`; online peers see each other's skins | rac-engine `net`, rac1 | 2-window online run |
| S4 | the native object renderer's `Object::skin` | rac-engine `design/native` | `tests/scene` with a made-up skin |
| S5 | RAC3, Deadlocked, RAC2 adapters (which object is whose hero) | their work branches | a smoke run each |
| S6 | menus in the game's style | per game | Daino plays |
| S7 | model skins and cross-game skins | rac-engine, with M8 of `modding.md` | - |

## Decided (Daino, 2026-12-15 12:52Z)

1. Skins in single player **and** multiplayer, in all four games.
2. A player who has chosen none gets one: with four skins and up to four players, a random one among those nobody chose.
   Two players may choose the same skin. The choice is in the game's options (and the lobby); defaults are fine for now.
3. Anya's PNGs are recolours of Ratchet's original texture, so they count as derived from the game's assets: **not
   committed**, not shipped as PNGs. Skins we ship are recipes (below).

## Skins we ship: recipes, not pictures

A texture skin as a PNG carries the original texture's pixels (its painting, its details), so it is the game's asset
recoloured. The repositories hold only our own data, so a skin we ship is a **recipe** applied at load to the texture the
player extracted from their own disc (`rac::skin` reads the original through the same path the texture packs dump from):

- `recolour`: per region, a hue shift, a saturation and value scale, or a target colour (`"region": "suit", "hue": 140,
  "sat": 1.1`). Regions are a mask: a small PNG of flat region numbers (0 none, 1 suit, 2 fur, ...) drawn on the UV layout
  by us. A mask is shapes, not the game's painting: it is ours and can be versioned.
- `overlay`: our own hand-painted marks (stripes, a number, a logo of ours) on transparent, placed over the original.
- `diff`: per texel the difference from the original. **For your own machine only: never publish or commit one.** It is not
  noise: measured on Anya's three (2026-12-22) the difference follows the original (correlation -0.30, -0.63 and -0.94), and
  looked at as a picture it shows the original's drawing.

`tools/skin/make_recipe.py` makes them: with `--mask` a colour matrix per region ("Recipes by region", below), else a
`diff`, checked to give back the painted PNG exactly.
Fully hand-painted textures of our own (no original pixels in them) may still be plain PNGs.

A player's own skins (their PNGs, in their `mods/` folder) are their business: loaded as PNGs, never in our repositories.

`skin.json` with a recipe:

```json
{
  "name": "Player 3",
  "game": "rac1",
  "character": "hero",
  "textures": {
    "3f2a9c...": { "mask": "body_regions.png",
                   "recolour": [ { "region": 1, "hue": 20, "sat": 1.2 }, { "region": 2, "value": 0.8 } ] }
  }
}
```

The first four (one per player) are recipes made from Anya's three, with her OK, plus the original look for player 1.

## Detail layers: higher-resolution textures without shipping the game's (Daino, 2026-12-15 13:09Z)

Daino's direction, preferred over upscaling by AI: we paint high-resolution detail layers offline, now, and version only
those; the setup makes the new texture on the player's machine:

1. the player's own original texture (the dump) resized, no editing: bilinear (or nearest) to the layers' size;
2. our layers composited over it in order, as layers of a paint program (normal, multiply, screen, overlay, add; each with
   its opacity and an optional region mask);
3. the result written to the local generated mod folder (never the repository), the original kept: a graphics option
   turns it on or off.

The rule that makes this safe to version: a layer is our own work. Painted from scratch over the UV layout (folds, seams,
stitching, fur strands, wear, a material's grain), never traced, recoloured or upscaled from the game's pixels. A layer
that is mostly transparent and adds what the 256 x 256 texture cannot hold is the expected kind.

The same recipe format carries it: `"scale"` gains `"filter": "bilinear"` and `"overlay"` becomes a list of layers
`{ "file", "blend", "opacity", "region" }`. With the region masks (Anya's UV regions turned into flat region numbers) each
part of Ratchet can also take its own material (metal, cloth, fur, rubber) in the advanced graphics' materials. Planned as
step S2b, after the split-screen test of the skins (S2); upscaling by AI stays a possible later option, run only on the
player's machine.

## Built

### Recipes by region, 2026-12-22

A recolour's `matrix` (instead of `hue`, `sat`, `value` and `colour`; giving both is refused) is 12 numbers, three rows of
four: each new channel is `r*m0 + g*m1 + b*m2 + m3` of the original's texel, channels in 0..1, the result clamped, the alpha
kept. Each number must be within -16..16. It holds what a painter does to a whole part (another colour, less contrast, one
channel turned into another), which hue, saturation and value cannot when a part has more than one colour.

```sh
python3 tools/skin/make_recipe.py --texture 0123456789abcdef --original dumped.png --painted painted.png \
  --mask regions.png --out mymod/skins/p3 --name "Player 3" --author "..." --game rac1 --slot 3
```

The mask is a picture of flat region numbers of the painted texture's size. The tool fits each region's matrix by least
squares, prints how far each region is from the painted one, and writes the mask and `skin.json`. What it writes holds no
pixel of either picture: flat shapes and 12 numbers per region. `--paint 1,2` keeps the painter's own pixels of those
regions as an overlay, for parts painted anew: only for pixels that are the painter's own work, with their OK. Draw the
mask from plain shapes: one traced from the original's shading would carry its drawing.

### S2b in the engine

Keep the numeric `scale` (1 to 8). Its sibling `filter` defaults to `nearest`. With `bilinear` we
sample at pixel centres and clamp the edges, weighting RGB by alpha to keep transparent edges clean.
The original string form of `overlay` still works. An array applies layers in order after the diff and recolour.
The base alpha survives every blend. For each channel we blend the source into the destination using
`normal` (default), `multiply`, `screen`, `overlay` or `add` (saturating), then interpolate from the destination
by the layer alpha times `opacity` (0 to 1, default 1). A layer with `region` affects only pixels with that
red byte (0 to 255) in the shared mask. Every named file contributes to the catalog stamp.

Place original artwork in the skin folder. This example uses a 128 by 64 mask and two layers of the same size.

```sh
python3 tools/skin/make_layers.py --out mymod/skins/detail --texture 0123456789abcdef \
  --size 64x32 --scale 2 --filter bilinear --mask regions.png \
  --layer weave.png:multiply:0.4:1 --layer shine.png:screen:0.2
```

The tool checks dimensions and adds a recipe to skin.json without reading game pixels. It refuses to overwrite a
texture entry. Edit that entry for later adjustments. A game adapter still needs to provide decoding, local
generation, activation and texture replacement.

### S1, 2026-12-15: the module and the recipe tool

- `src/rac/skin/skin.{h,cpp}` (`rac::skin`, opt-in: a game names `skin` in `RAC_GAME_MODULES`):
  - `parse_skin`: `skin.json` (a small JSON reader of its own: the engine has no JSON library of the games').
  - `apply`: a texture's recipe on the original, in the order picture or diff, recolour by mask, overlay; `make_diff`.
    Images are 8-bit RGBA, alpha 0..255: the game converts from and to its own (rac1's GS alpha 0..0x80 as its dump does).
  - `assign`: who wears what (the decisions above): single player, an unchosen player wears the original; multiplayer, the
    skin made for their number if free, else a random free one, else a random one, from the session's seed (every machine
    the same).
  - `Catalog`: the skins under each mod's `skins/`, the first mod first, other games' skipped, broken ones logged and
    skipped, a stamp per skin (its files' hash); `texture()` makes a skin's texture once and keeps it (thread-safe).
  - Not yet: decoding PNGs (the game's `LoadImage`), the renderers' lookup (S2), the lobby (S3).
- `tools/skin/make_recipe.py`: a painted texture and the dumped original into a diff and its `skin.json` entry, read back
  and checked exact.
- Same day, after: a recipe's `scale` (1..8): the original made that many times larger, each texel repeated, before the
  diff. Anya's skins are 512 x 512 and RAC1's Ratchet texture (the armour file's first block: 0x14000 bytes, a 256 x 256
  level and its 128 x 128 mip) is 256 x 256, so hers are recipes with `"scale": 2`; `make_recipe.py` sets it from the
  sizes.
- `tests/skin`: about 40 checks on made-up skins and textures (parse, refusals, exact diff round trip, recolour, overlay,
  assignment, the catalog's priority, skips, cache and stamp) and the tool's own tests; passed with GCC 13 (also with
  address and undefined-behaviour sanitizers) and Clang 18.

### S2, 2026-12-15: a skin per player in rac1 (not merged)

rac1 branch `claude/project-thread-qqsctj`, 463b2df7: `src/game/render/skins.{h,cpp}` and the lookup in
`mrp_moby_renderer.cpp`; `RAC1_SKIN_P<n>=<id>`, `RAC1_SKINS=0`. It pins `skin/rac1-split-views` (c7389dd), a helper branch
that is not to be merged here. Run with four players in OpenGL split screen on Veldin, single player identical; other
levels and armours, Vulkan and online not tried. A recolour without a mask also tints the buckles and the helmet light:
that waits for S2b's region masks.

### S3, 2026-12-16: the looks in the session's table

- `rac::net`: `SessionConfig::local_looks` / `LobbyConfig::local_looks`, `SessionPlayer::look`, `LobbyRow::look`,
  `Session::set_local_looks` (cosmetic: nobody's readiness changes, and it works in a running game).
- Tests: `tests/net/test_session.cpp` `test_looks`.
- RAC1's side: `src/game/render/skins.cpp` (`skins::session_frame`).

## Pseudo-Rivet, settled 2026-12-22

Its white fur is Anya's variation of the original's tint, so her drawing carries the original's detail and is not shipped.
The recipe has flat zones of the fur, its light, dark and deep stripes and the nose, a matrix for each and strokes made from
noise. It is close, not identical: about 14 of 255 off on the fur, 7 on the dark parts, 10 on the light stripes (Toasty and
Faded: 2 to 3). The three recipes are in rac1's `data/skins/`.
