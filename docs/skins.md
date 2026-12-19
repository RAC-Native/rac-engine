# Skins: one engine system for all four games

Status, 2026-12-17: S1 is built and merged here; S2 is built on rac1's `claude/project-thread-qqsctj` (463b2df7, from
`local/split-screen`), not merged; S2b step A (engine compositing, general detail-layer tools, first game data files) is
built on `agy/detail-layers-ratchet`; S2b step B (per-region materials in the engine tools and RAC1's MRP moby renderer,
OpenGL and Vulkan) is built on `agy/region-materials`; S3 is built in `rac::net`. Daino's answers are in "Decided".

**Ownership**: S2 and its merge into rac1's split screen stay with the branches that wrote them. S3 touches the network
code and S4 the native renderer: neither merges without review. Step B's data contract is ready for the native
renderer (`rac::scene`), which is not touched in step B.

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

- `character` is a name the game gives (`hero`, later `clank`, `qwark`, multiplayer characters): the game maps it to its
  model(s), so a skin does not name a game's internal class numbers.
- `game` may be a list, or `"*"` for a tint-only skin.
- `slot_default`: optional, the player number this skin is put on when the player has chosen none (Anya's three: 2, 3, 4).
- A skin's identity online is its id and the hash of its files (`stamp`), as the mods' stamps in `modding.md`.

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
| S2b | detail layers, 3D and 2D textures: bilinear resize, layer list with blend modes and opacity, general mask/material/recipe tools, game data files, and per-region materials (steps A to D below) | rac-engine, games | exact compositing tests on made-up textures; a run with the option on and off |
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
- `diff` (only for skins we did not make): per texel the difference from the original, which is noise without it. Used to
  turn a painter's full PNG into something shareable without shipping the picture.

The cooker gets `tools/skin/make_recipe.py <original.png> <painted.png>`: it fits a recolour per region if a mask is given,
else writes a `diff`, and checks that applying the recipe to the original gives back the painted PNG (a tolerance of 1/255).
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

### S2b roadmap (general detail layers and per-region materials)

The detail-layer system is general across all four games and every model or 2D texture. Adding a model means adding a
data file (and optionally hand-painted PNG layers), never new generator code:

| Step | What |
|---|---|
| A (built) | General UV-polygon mask rasteriser, named procedural material library, and recipe builder in `tools/skin/` (`detail_mask.py`, `detail_materials.py`, `detail_recipe.py`), with synthetic tests in `tests/skin/test_detail_layers.py`; game repositories keep only JSON data files and their thin compositor wrapper. |
| B (built in RAC1 MRP; native contract ready) | Per-region shader profiles (`"shader"` block + named-material defaults) and standalone region-mask + `materials.json` bundle emitter in `tools/skin/`, consumed by RAC1's current MRP moby renderer (OpenGL and Vulkan) under an explicit `Material regions` option (off by default, originals byte-identical). |
| C | Additional characters, weapons, enemies, and props authored as data files only, proving steps A and B need no per-model code. |
| D | Generation triggered from each game's setup, 2D textures, and adapters for the remaining games. |

### General detail-layer tools (`tools/skin/detail_*.py`)

Three model-agnostic Python scripts (`numpy` and `Pillow`) generate region masks, procedural layers, and `skin.json`
from JSON data files without reading any game pixels:

- `tools/skin/detail_mask.py`: rasterises normalised `[0, 1]` UV shapes (`"polygon"` with optional smooth centripetal
  Catmull-Rom curves via `"smooth": true`, `"ellipse"` with `center`/`radius` or `radii`/`angle_deg`, and `"rect"` with
  optional `corner_radius`) into flat RGBA masks (`R = G = B = region_id`, `A = 255`), applies background-only mipmap
  padding (`pad_uv`) that never overwrites neighbouring islands, computes interior distance fields for smooth edge
  feathering, and packs the compact 2-channel `LA` auxiliary map (`aux/<hash>.png`: height and soft region-border flag).
- `tools/skin/detail_features.py`: analytic signed-distance rasteriser for hand-placed UV vector features (`seam`,
  `groove`, `crease`, `panel_edge`, `bezel`, `strap_edge`, `rivet`, `bolt`, `screw`, `louver`, `vent`, `stitch`, `fold`).
  Outputs a signed height field into `aux/<hash>.png` so edges catch light in the shader, plus optional thin recess/rim
  shading overlays that leave plain surfaces completely transparent.
- `tools/skin/detail_materials.py`: registered library of named material generators (including `polished_metal`, which
  adds zero colour grain so smooth metal stays 100 % original upscaled colour) with strict parameter validation and
  deterministic seeds. Unknown material names, unknown parameters, or out-of-range values fail immediately with a clear
  error.
- `tools/skin/detail_recipe.py`: reads one or more `--spec <file.json>` data files, validates and builds all masks,
  auxiliary maps, vector drawn features, procedural layers, explicit UV `seam_lines`, and optional hand-painted PNG
  `hand_layers`, then calls `make_layers.py` to emit `skin.json`.

#### Data file format

```json
{
  "name": "Example Model Detail Layers",
  "game": "mygame",
  "character": "hero",
  "materials": {
    "soft_fur": { "generator": "fur", "params": { "strand_length": 14.0, "opacity": 0.25 } },
    "worn_leather": { "generator": "leather", "params": { "grain_size": 4.8, "opacity": 0.24 } },
    "smooth_eye": { "generator": "none" }
  },
  "textures": {
    "0123456789abcdef": {
      "label": "body",
      "base_size": [256, 256],
      "scale": 4,
      "filter": "bilinear",
      "pad_uv": 0.005,
      "regions": [
        { "id": 1, "name": "fur", "material": "soft_fur" },
        { "id": 2, "name": "leather", "material": "worn_leather" },
        { "id": 3, "name": "eye", "material": "smooth_eye" }
      ],
      "shapes": [
        {
          "name": "head",
          "region": "fur",
          "params": { "flow_deg": 95.0, "strength": 0.5, "edge_fade_px": 14.0 },
          "polygon": [[0.10, 0.10], [0.45, 0.10], [0.45, 0.45], [0.10, 0.45]]
        }
      ],
      "seam_lines": [
        { "region": "leather", "points": [[0.50, 0.20], [0.80, 0.20]], "params": { "dark_opacity": 0.26 } }
      ],
      "hand_layers": [
        { "file": "custom_emblem.png", "blend": "normal", "opacity": 0.85, "region": "leather", "order": "after" }
      ]
    }
  }
}
```

- Region `0` (`"none"`) is reserved for unmapped background. Every declared region gets a unique integer ID `1..255`,
  a human-readable `name`, a `material` (from `materials` or directly from the built-in generator registry), and
  optional region-level `params`.
- Each shape names a `region` (by name or ID), a UV `polygon` (`>= 3` `[u, v]` points), and optional per-shape
  `material` or `params` overrides.
- `seam_lines` places stitched or grooved (`"groove_only": true`) polylines only where real seams belong (cuffs,
  straps, plank joints) rather than outlining every polygon contour.
- `hand_layers` accepts original hand-painted PNG overlays (resolved relative to the JSON file's folder, checked against
  the target scaled dimensions, placed `"before"` or `"after"` procedural layers, with optional region masking).

#### Material library (`detail_materials.py`)

| Generator | Surface | Key parameters (all optional, validated) |
|---|---|---|
| `none` | Untouched smooth matte region (e.g. mouth); reserves region ID in mask for renderer materials | none |
| `gloss` | Untouched smooth glossy dielectric surface (e.g. eyes, lenses); no texture overlay, sharp glossy shader defaults | none |
| `polished_metal` | Untouched smooth polished/chromed metal; zero colour grain, relies on polished-metal shader and drawn features | `flow_deg` |
| `fur` | Short, fine directional hair strands with low large-scale contrast and smooth edge fade | `flow_deg`, `strength`, `strand_length`, `strand_width`, `warp_amp`, `macro_weight`, `contrast`, `opacity`, `edge_fade_px`, `fade_shape_edges` |
| `leather` | Isotropic jittered Voronoi organic micro-pebble grain, low contrast, opt-in contour seams | `flow_deg`, `strength`, `grain_size`, `macro_variation`, `contrast`, `opacity`, `edge_fade_px`, `contour_seams`, `seam_*` |
| `cloth` | Diagonal twill/canvas weave with organic slub, soft drape folds, opt-in contour seams | `flow_deg`, `strength`, `weave_period`, `fold_weight`, `contrast`, `opacity`, `edge_fade_px`, `contour_seams`, `seam_*` |
| `metal` | Directional brushed sheen with optional faint interior micro-scratches (no boundary outlines) | `flow_deg`, `strength`, `brush_length`, `brush_width`, `contrast`, `opacity`, `scratches`, `scratch_opacity`, `edge_fade_px` |
| `rubber` | Matte isotropic Voronoi rubber grain with optional moulded tread ribs | `flow_deg`, `strength`, `grain_size`, `contrast`, `opacity`, `tread_period`, `tread_opacity`, `edge_fade_px` |
| `pad` | Ultra-subtle organic micro-grain for soft matte pads | `strength`, `grain_size`, `contrast`, `opacity`, `edge_fade_px` |
| `wood` | Directional fibrous wood grain with gentle organic ring distortion | `flow_deg`, `strength`, `grain_length`, `grain_width`, `ring_warp`, `contrast`, `opacity`, `edge_fade_px` |

#### Adding a new model (data only)

1. Plot the model's UV wireframe from its mesh asset and verify the layout in game with a numbered UV grid texture mod
   (never trace or segment the original texture's pixels).
2. Write a JSON data file in the game repository (e.g. `data/detail_layers/<model>.json`) naming the texture hash(es),
   `base_size`, `regions`, UV `shapes`, optional `seam_lines`, and optional `hand_layers`.
3. Run `tools/skin/detail_recipe.py --spec <file.json> --out <recipe_dir>` (or the game's thin build wrapper) to produce
   the local mod from the player's own texture dump. No engine or game code changes are required.

### Step B: Per-region materials (built in RAC1 MRP; native contract ready)

Today a texture can take at most one material across its whole UV sheet (`Glow::material` in the native renderer's
`src/rac/scene/shaders/material.glsl`, and `material moby <class> tex <n> <type>` in the MRP renderers'
`mrp_materials_glsl.inc`). Characters and props pack fur, leather, cloth, metal buckles, and glossy eyes onto a single
texture, so per-texture tagging cannot shade them differently. Step B reuses the flat region mask already rasterised
from each model's JSON data file.

#### Data contract (built in `tools/skin/`, shared by both renderers)

Each material declaration or region entry in a model's JSON data file may carry an optional `"shader"` block. Omitted
fields inherit strictly validated defaults from the named material's generator (`DEFAULT_SHADER_PROFILES` in
`tools/skin/detail_materials.py`), merged in order `generator default -> material.shader -> region.shader`:

```json
{
  "id": 1, "name": "fur", "material": "fur",
  "shader": { "roughness": 0.88, "specular": 0.03, "f0": 0.02, "metallic": 0.0, "rim_sheen": 0.48, "rim_power": 2.6, "env_strength": 0.0, "normal_strength": 0.0 }
}
```

| Material | Default look | Key defaults (`roughness`, `specular`, `metallic`, `rim_sheen`, `env_strength`, `normal_strength`, `aniso_strength`, `height_strength`) |
|---|---|---|
| `fur` | Short directional fur micro-relief in `aux.r`, soft diffuse shading with strong outline rim sheen | `0.86, 0.10 (f0 0.025), 0.0, 0.92 (power 2.0), 0.0, 0.0, 0.0, 0.65` |
| `leather` | Clear satin dielectric highlight + subtle Voronoi pebble micro-relief + crisp stitched feature relief | `0.36, 1.45 (f0 0.065), 0.0, 0.0, 0.72, 0.04, 0.0, 1.10` |
| `cloth` | Soft matte woven fabric with twill/drape micro-relief and gentle rim wrap | `0.96, 0.02 (f0 0.02), 0.0, 0.28 (power 2.6), 0.0, 0.0, 0.0, 0.90` |
| `metal` | Brushed metallic specular with anisotropic sheen along brush flow (flat `aux.r` on plain areas) | `0.28, 1.45, 0.92, 0.0, 1.30, 0.02, 0.45, 1.00` |
| `polished_metal` | Smooth mirror-like chromed metal with sliding runtime sky/ground reflection bands (zero colour grain, flat `aux.r`) | `0.16, 1.60, 0.96, 0.0, 1.45, 0.0, 0.0, 1.00` |
| `gloss` | Sharp glossy dielectric catchlight + upper-sky sheen (eyes, lenses; flat `aux.r`) | `0.08, 1.85 (f0 0.085), 0.0, 0.0, 1.15, 0.0, 0.0, 0.85` |
| `rubber` | Semi-matte vulcanised rubber with subtle stipple/tread micro-relief | `0.58, 0.55 (f0 0.048), 0.0, 0.0, 0.22, 0.04, 0.0, 1.00` |
| `pad` | Soft matte pad (flat `aux.r`) | `0.86, 0.08, 0.0, 0.0, 0.0, 0.0, 0.0, 0.65` |
| `wood` | Dry matte-satin timber with directional fibrous grain micro-relief | `0.78, 0.24, 0.0, 0.0, 0.06, 0.06, 0.0, 1.00` |
| `painted_metal` | Satin enamel / powder-coated metal contrasting cleanly with bare `polished_metal` / `metal` (flat `aux.r`) | `0.36, 1.35 (f0 0.065), 0.32, 0.0, 0.68, 0.02, 0.0, 1.05` |
| `hide` | Organic dual-scale mottled hide / scaled skin with subtle biological sheen and micro-relief | `0.52, 0.65 (f0 0.045), 0.0, 0.18 (power 2.8), 0.22, 0.06, 0.0, 0.95` |
| `none` | Untouched neutral diffuse (flat `aux.r`) | `0.90, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.60` |

An optional shader preset JSON (`--shader-preset <file.json>` in `detail_recipe.py`) can override any subset of the
per-generator shader defaults cleanly in data (`generator default -> preset -> material.shader -> region.shader`); when
omitted, the default profile values above remain untouched.

#### Authoring helper (`tools/skin/detail_uv_helper.py`, Step C)

To author region polygons for new models without touching game texture pixels, `tools/skin/detail_uv_helper.py` takes a
plain JSON list of UV triangles per texture (exported by each game's thin geometry extractor) and provides:

- **UV-island grouping & starter polygons** (`find_uv_islands`, `--print-starters`): groups connected UV triangles into
  islands and prints simplified convex-hull starter polygons as an authoring aid (committed specs hold simplified
  hand-written shapes, not copies of the mesh).
- **Wireframe plots** (`--out-plots <dir>`): renders dark-grid UV wireframe plots with labelled island bounds and
  optional overlay of an existing spec's shapes.
- **Coverage & overlap check** (`--check-spec <spec.json>`, `--strict`): lists any pairwise interior-overlapping shapes
  and any UV triangles left uncovered (grouped by island).

`tools/skin/detail_recipe.py` emits a standalone materials bundle via `build_materials_bundle()` (or `--materials-out` /
`--materials-only`, which requires no texture dump and contains zero game pixels):

- `materials.json` (`version: 1`, `max_entries: 256`, per-texture hash mapping to relative mask path, dimensions, and
  resolved per-region shader parameters). Fails clearly if total region slots across all specs exceed `256`.
- `masks/<hash>.png`: single-channel 8-bit greyscale (`L`) PNGs storing flat region IDs (`0..255`), rasterised at the
  detail layers' scale by default (configurable via `--mask-scale`, e.g. `1` or `4`) with background-only `pad_uv`
  dilation and no mipmaps.
- `aux/<hash>.png` (optional): compact 2-channel `LA` PNG (uploaded as `RG8_UNORM` on the GPU, halving VRAM while keeping
  full height/border sharpness) carrying signed height (`L` / GPU `R`, `128` = flat) and a soft region-border interior
  flag (`A` / GPU `G`, `255` deep inside a region, `0` within 2 texels of a boundary between different regions). Vector
  `features` always take priority in `L`; on plain areas, `generate_material_micro_height()` populates deterministic,
  band-limited, edge-feathered micro-relief for `fur`, `leather`, `cloth`, `rubber`, `wood`, and `hide`, while
  `polished_metal`, `metal`, `painted_metal`, `gloss`, `none`, and `pad` remain 100 % flat (`128`). Polygon `bezel` /
  `panel_edge` / `strap_edge` features accept `"closed": false` for open borders along mirrored UV seams.

On the GPU, every region entry packs into three `vec4` values (48 bytes, `std430`, `vec4 uRegMat[768]`, 12 KB):

- `p0`: `(roughness, specular, metallic, rim_sheen)`
- `p1`: `(rim_power, env_strength, normal_strength, f0)`
- `p2`: `(unused, unused, aniso_strength, height_strength)` (all continuous so parameters blend smoothly across soft region borders)

#### Built in RAC1's current MRP moby renderer (`mrp_moby_renderer.cpp` + `mrp_materials_glsl.inc`)

- `src/game/render/region_materials.{h,cpp}` merges `materials/materials.json` and `detail/materials/materials.json`
  across active mods in priority order without reading game textures, so region masks work even when detail textures are
  off (`detail_layers 0`, `--materials-only`).
- Gated behind Enhanced graphics, Surface Detail on, and **Options > Display > Material regions** (`material_regions 0|1`,
  off by default, `RAC1_MATERIAL_REGIONS=0|1`). Textures explicitly replaced by an ordinary user texture pack
  (`mods/<pack>/textures/<hash>.png`) skip region masks so custom repaints with different layouts are not mis-shaded.
- Resource bindings (checked against OpenGL minimum limits, `tools/gen_vk_shaders.py`, `gen_metal_shaders.py` 16-sampler /
  27-buffer stage limits, and `gen_d3d12_shaders.py`):
  - **OpenGL**: `uRegMask` (`sampler2DArray`, `R8` nearest, 1 mip) on unit `1`; `RacRegMatTable` (`std430`, `vec4 uRegMat[512]`,
    8 KB, 256 entries) on SSBO binding `4` (keeping lighting Set 1 / high units untouched and staying under the GL 8-SSBO
    minimum).
  - **Vulkan** (and Metal/D3D12 shaders generated from it): `uRegMask` at `set = 0, binding = 5`, `RacRegMatTable` at
    `set = 0, binding = 6` (`#ifdef SH_MOBY` only; `kMrpMobySplitFs` uses 10 samplers <= 16 Metal limit and 4 buffers < 27).
- `vCmd.w` packs: bits `0..7` existing emissive/material slot (unchanged), bits `8..15` `mask_layer + 1` (`0` = none),
  bits `16..23` `table_base`, bits `24..31` `max_region_id`. CPU upload enforces the 256-entry and 255-layer caps with an
  explicit error log, and the shader bounds-checks `rid != 0u && rid <= max_id && idx < 256u` so it never reads past the
  table.
- Smooth skinned world-space normals (`vShNorm`, Vulkan `location = 5`) are passed from the moby vertex shader so fur
  rims, leather highlights, and eye catchlights curve cleanly across low-polygon meshes without faceted triangle edges.
  Regions with `normal_strength > 0` perturb the normal using four symmetric texture-space luminance taps sampled from
  the model's own texture array (`uTex`, respecting wrap mode, array layer, and replaced-texture dimensions) at the
  isotropic mip level derived from explicit UV gradients taken outside any branch, spaced by at least one mip-texel and
  one pixel and faded with distance. Specular anti-aliasing widens roughness (`rough_aa = sqrt(rough^2 + aa_var)`) from
  both geometric normal curvature (`dFdx/dFdy` of the smooth normal) and micro-bump / sub-pixel grain variance, feeding
  the same widened roughness to both direct specular and environment reflection.
- **Precedence with level light files**: editor preview (`uEmis[s].w > 0`) always wins; for pixels with `rid > 0`,
  per-region shading replaces a coarse whole-texture `material moby` line while `sh_glow` preserves any `emissive`/`glow`
  on `uEmis[s]`; unmasked pixels (`rid == 0`) fall back to the level light file (`sh_emissive` + `sh_material`).
- **Mask scale (`1x` vs `4x`) and measured cost (AMD Radeon 890M, OpenGL)**:
  - Comparing `1x` (`256 x 256 R8`, `0.25 MB` for 4 masks) against `4x` (`1024 x 1024 R8`, `4.00 MB` for 4 masks + `8 KB`
    SSBO) in a `2560 x 1440` sunlit close-up showed visible `1x` stair-stepping along curved interior polygon borders (up
    to `24/255` on the cheek/nose contour and `14/255` on the glove cuff seam). Defaulting to `4x` (matching the layers'
    scale, overridable via `--mask-scale`) removes those steps for `4.00 MB` VRAM (`0.7 %` of the 561 MB GL footprint).
  - Measured GPU time (`RAC1_PROFILER_DUMP=120`, Radeon 890M, `render_scale 150`): `Mobys (MRP)` averaged `0.514 -> 0.569 ms`
    (`+0.055 ms`) at `1920 x 1080` normal distance (`0.306 -> 0.364 ms`, `+0.058 ms` turning camera), and `1.154 -> 1.303 ms`
    (`+0.149 ms`; total GPU busy `11.75 -> 11.94 ms`) in an extreme `2560 x 1440` close-up where the hero fills ~30 % of
    the frame.
  - With `material_regions 0`, frames are byte-identical to both no-mod and pre-change builds in OpenGL and Vulkan (1 player);
    with `material_regions 1`, OpenGL and Vulkan match (`mean 0.05-0.06 / 255`, `p99 = 1 / 255`) with zero new Vulkan
    validation errors.

#### Built in Step C (2026-12-17): UV-island helper, new general materials, and optional shader presets

- `tools/skin/detail_uv_helper.py`: UV-island grouper (convex `"hull"` or non-convex `"contour"` via `--outline-mode`),
  starter-polygon printer, wireframe plotter, spec coverage/overlap validator (evaluating expanded smooth/ellipse/rect
  shapes and distinguishing intentional nested sub-regions from partial overlaps via `--allow-nested`), and an optional
  local-only side-by-side texture/mask alignment inspector (`--dump-dir` + `--out-inspect`; never reads or embeds game
  pixels in any repository).
- `tools/skin/detail_materials.py`: added general `painted_metal` (satin enamel / powder-coat micro-finish clearly
  distinguishable from bare brushed `metal` under light) and `hide` (dual-scale Voronoi + mottle organic hide/scales)
  generators with validated shader defaults, plus `validate_shader_preset()` for optional preset files.
- `tools/skin/detail_recipe.py`: added `--shader-preset <file.json>` (defaults untouched when omitted).
- `tests/skin/test_detail_layers.py`: added synthetic tests covering UV-island grouping, starter polygons, wireframe
  plots, overlap/uncovered checks, `painted_metal`, `hide`, and `--shader-preset`.

#### Native renderer contract (`rac::scene::ObjectRenderer`, ready for a later step)

The same `materials.json`, `masks/<hash>.png` (`R8_UNORM`, nearest, 1 mip), and 32-byte `std430` `(p0, p1)` table layout
are ready for `rac::scene::ObjectRenderer` (`world.frag` + `material.glsl`) when Step B is brought into the native
renderer: `Glow::material = kRegionMask` carries `mask_layer` and `table_base`, and `made_of_region(...)` evaluates the
same 8 parameters against `highlights()`, `sky_seen()`, and smooth vertex normals.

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

## Open

- Anya's OK to turn her three into recipes and ship them (asked on rac1 #202).
