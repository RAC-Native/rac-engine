# PCSX2 texture packs

Enable `texture_packs` in the game's `RAC_GAME_MODULES`. It adds a data-only source to
`rac::mods`. RAC1 feeds the same resolver from its own Mods list. Drop an existing
`textures/<serial>/replacements` tree, `<serial>/replacements` directory or `<serial>.zip`
in `mods/`. A named parent folder works too. Case is flexible. Switch on the row in
**Options > Mods** and restart. Without an explicit choice the pack stays off. An inactive
pack needs no setup, index, image decoding, hashing or GPU storage.

## Launcher selection

No artwork ships with the engine, games or launcher. The launcher can select a serial
folder, its `replacements` subfolder or a serial ZIP in place. The per-game config
folder's UTF-8 `mods.txt` carries both the absolute path and the switch in one line.

```text
pcsx2@D:\Art packs\Étoiles\SCUS-97199.zip on
```

The key starts with `pcsx2@` immediately followed by the path. Only the last space
separates the state (`on` or `off`). No quotes or escapes. Line breaks are invalid.
A selected pack starts on. Selecting another replaces that row. Removing it forgets
the row without deleting the source. Options > Mods edits this same choice. With the
game closed the launcher re-reads it on opening the page or regaining focus.
Relative paths are only for the existing `pcsx2/` entries in `mods/`. Those sort
before the external entry. If the external source is already discovered inside
`mods/`, only its launcher row is shown while selected. Unavailable drives, missing
paths and unknown or cross-title serials do not register an external mod. A different
region of the same game is allowed. No plugins or native mounts are discovered through
a launcher choice. The path must be visible to the game, including in a container.

## Runtime behaviour

* A relative path identifies a locally installed pack. Its serial must belong to this title. Different regions of
  one game can share artwork. No files are extracted from archives. The native manifest and
  build system retain ownership of folders with a `mod.json`.
* The resolver hashes original T8 indices in GS order with the full CSM1 CT32 palette. It
  checks the complete supplied range (up to four levels), then the same starting level alone.
  It never substitutes a smaller starting mip for a larger one. For each key the first
  enabled pack in folder order with a usable file wins, with DDS before PNG and path order
  inside a pack. A failed decode falls through. Failures are remembered until restart.
* The GS keeps its original pixels for readbacks, comparisons and host artwork recognition.
  Only the display copy changes. A game can still copy a rendered scene back into RAM, as Deadlocked does for the pause screen. It also supports single T8H surfaces and contained T8
  rectangles clamped on both axes with no mip chain. A new combination of indices and palette
  needs its own match. T4, direct colour, nonstandard palettes, wrapped regions, unknown
  compositions and missing mip levels are outside this implementation. HD host fonts and
  icons have no pack lookup. Explicit RAC1 texture mods win over pack files, which win over
  procedural detail. The other titles resolve their input tables before matching.
* Level renderers can group replacement images by size. Fixed-size GS, sky, particle and
  staging paths resample to the existing surface. Logical coordinates stay the game's.
  The original remains available on misses. Images are decoded on demand, synchronously,
  so a cold load can take longer. Embedded DDS levels are kept. Missing levels are filtered.
* An entry is limited to 96 MiB and 16,777,216 pixels, with at most 8,192 per axis. The decoded
  image cache retains up to 96 MiB. A GS thread also caches recent draw results (cleared at
  24 MiB or 4,096 entries). References still in use, decompression scratch, and renderer
  allocations are additional. On fixed-size paths and with no usable memory report the
  previous limits apply. Above 32 indexed names, these paths trim images to 512 on the
  longest edge, with the old progressive per-table limits for native uploads.

### Native texture arrays

Before decoding, a batch hashes the source tables and registers only matching slots. It
asks the active device for a fresh estimate at each upload. Vulkan uses local heap budget
minus usage, DX12 uses the local DXGI segment budget minus usage. Desktop OpenGL can
use NVX or Mesa renderer information with ATI texture memory. Unknown devices, mobile
and console builds keep the legacy policy. A reported zero free budget skips replacements.

The pool is the smallest of one quarter of the reported capacity, one third of the
remaining GPU budget and one tenth of available RAM (one sixteenth for shared memory).
RAC1 reserves 50% for the world, 40% for models and 10% for sky requests arriving later.
RAC3 has one combined table. The other native renderers allow half per arrangement.
These are conservative upload targets, not a reservation against allocations by other
processes. Per-table logs include distinct names, slot counts and the chosen dimensions.
Set `RAC_PACK_AUDIT=1` for individual decodes and native array choices.

Each matched slot starts at its original area, estimated at six bytes per pixel including
mips. Buy whole doublings before starting the next round. When a round cannot fit, buy
the smaller upgrades first, using the hash for ties. This protects relative detail without
guessing which objects the next camera will see. Select the largest available mip that
fits, or keep the original. No high-resolution image is pinned just to plan a level.
Untouched host artwork and fixed-size GS surfaces do not enter this competition.

The codecs and hash library are pinned by revision and archive checksum. For synthetic tests
with no game data, configure `tests/mods` with `-DRAC_PACK_TESTS=ON`, build, and run CTest.
The [census and optional trace](../tools/pcsx2/README.md) are separate developer tools.

## Technical samples

The US RAC1 DDS set is a local enlargement of dumped images. The two European
PNG sets have no confirmed author. Deadlocked used synthetic pixels. These are
compatibility and allocation tests only. They do not measure the appearance of an
artist’s pack. No files from any of the samples are distributed.

On a Radeon 890M with OpenGL, peak process VRAM for RAC1 level 0 was 135 MiB
disabled, 363 MiB before the change, 673 MiB with both native limits removed
in a test build, and 501 MiB with the adaptive budget. Of 284 distinct native
array keys, 64 reached 512 pixels on the long side instead of none. Level
preparation took 256 ms for models and 279 ms for world, versus 243 and 259 ms
with the old limits. RAC3 level 1 went from 248 to 310 MiB, reaching the same
37 choices as the uncapped test (23 at 512, 12 at 256, two at 128). Preparation
and upload took 587 ms versus 666 ms before and 111 ms disabled. Single samples
with varying cache state and system load. Allow for a visible pause during loading.
The numbers exclude any judgement about artistic quality.

## Why the live count differs

Offline the denominator is all distinct names in one pack. The disk search spans many levels,
possible starting mips and candidate windows. Live the denominator is distinct identities
seen at the GS probe during a short run. It includes transient surfaces and omits assets
rendered entirely by native code. These percentages cannot estimate each other.

The RAC1 US disc and US pack both use SCUS-97199. Of 340 single-level or region keys in the
original live sample, 201 matched. For 124 of the other 139, the same base key occurs in an
original table where appending subsequent mips produces a pack key. That gives 325 possible
matches including the direct hits. The other 15 lack that explanation. This control isolates
a mip effect even within a single region. It does not explain every RAC2 miss.

### Repeat on the updated RAC1 renderer

Two 500-frame runs with mods off on the US disc, Veldin and the title sequence, used
`RAC1_MRP=0` and `RAC1_WORLD_FAITHFUL=1`. The two traces contained **295 direct matches
among 640 distinct keys**. Of the 345 misses, 272 had a longer candidate in the original
tables with the same starting key. The 567 total is a possible count on disk, not a count
of observed replacements.

A separate probe read T8 blocks directly at kick time, taking the first use of a binding
and only complete, nonzero address ranges through MXL (at most three additional levels).
Starting at TEX0, **79 of 114** distinct bases had a single-level match. Including the
lower levels read from GS memory gave **87 of 114**. The first use of a binding can differ
from a later decode. A binding can also describe levels that the native draw skips.

Repeating the probe with **each possible starting level** and intersecting with actual
decode keys made the largest difference. Of the 640 observed keys, 360 had a complete
multi-level range beginning at those exact pixels, palette and dimensions. In that subset
69 starting keys matched individually and 355 matched through MXL, including all 69.
Thus 286 of the original 345 misses can be explained with bytes read from GS memory,
bringing the union to **581 of 640**. The 286 include all 272 offline candidates and
14 additional keys. The 59 unresolved keys comprise 57 T8 surfaces whose palettes occur
elsewhere in the pack and two CT32 surfaces. A palette alone cannot select an image.
These counts show which names
can be reproduced. A particular renderer can sample fewer mips and PCSX2 settings can
change the selected range. They are not a percentage of the scene visibly replaced.

For a separate native rendering check, a mixed-case installation of the same pack indexed
11,412 DDS names. Frame 255, frame 345 and the final frame of a 360-frame run were byte
identical with the pack absent and switched off. Switching it on changed the output. The
faithful GS path also produced a different frame 255 with the pack enabled. In this single
native comparison, world texture loading went from 10 to 268 ms and the moby load from 33
to 255 ms. Cache state, the build and concurrent work can affect these times.

### Other runtime checks

Paired headless runs used the saved Mods choices and identical scripted input on Linux.
RAC2 and RAC3 used the US games with PAL pack serials. The Deadlocked ZIP contained
generated checkerboards, with no art from a retail game or pack. The counts below are
index sizes. The frame checks compare the rendered RGB outputs.

| Title | Pack serial | Indexed names | Observation |
| --- | --- | ---: | --- |
| RAC2 | SCES-51607 | 5,345 | PNG matches including 17×17 crops. Vsyncs 2600, 2800 and 3000 changed. |
| RAC3 | SCES-52456 | 1,780 | PNG matches including 16×16 crops. Frame 1400 stayed identical. Frames 2950 and 3200 changed. |
| Deadlocked | SCUS-97465 | 4,251 | Frame 2000 stayed identical. Level 1 showed the test pattern at frames 9000 and 9400. |

These runs used the same saved choices the Mods page writes. CTest separately covers toggling
and restarting. The runs do not exercise controller navigation through each menu.

## Measurements

The [census](../tools/pcsx2/README.md) compares normalized keys, including palette and format. The main
comparison uses matching disc serials. It tries every contiguous range of stored, correctly sized levels.
The three counts below are **distinct pack keys**. Each column excludes keys already found on its left.
A lower start includes both single levels and chains beginning below level zero.

| Game and disc | Pack files | Base alone | More with chain from base | More with lower start | All full-surface candidates |
| --- | ---: | ---: | ---: | ---: | ---: |
| RAC1 SCUS-97199 | 11,412 DDS | 1,739 | 1,758 | 5,798 | **9,295 (81.45%)** |
| RAC2 SCES-51607 | 5,345 PNG | 988 | 1,101 | 2,364 | **4,453 (83.31%)** |

RAC1 includes 88 MRPTs (world, moby, flight, title and armor) plus the sky, billboard, particle and
effect records from 19 extracted levels. RAC2 includes 177 MRPTs and 27 MRPS skies from a separate
PAL export. A control on the usual US RAC2 data gave 4,452. On RAC1, comparing just MRPT files gave
9,117 for US and 8,950 for PAL 2.00. The regional controls added no different matching names.

### Where a match came from

Here the unit is **one source record**, including repeats between levels. Base, chain and lower classify
each record once, in that order. The four remaining columns explain misses. Pixels means an index
stream hash exists somewhere but the complete key fails (different CLUT, bits or region). CLUT means
only the palette is known. Neither means the pack contains neither component. Empty means no usable mip.
A shared palette can cover many unrelated images. The last column counts distinct full keys found in
each kind, including multiple mip ranges. The same key can occur in more than one kind.

| RAC1 | Records | Base | Chain | Lower | Pixels | CLUT | Neither | Empty | Keys |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Terrain | 1,690 | 819 | 31 | 92 | 3 | 17 | 728 | 0 | 3,310 |
| Ties | 2,671 | 1,199 | 228 | 350 | 5 | 18 | 871 | 0 | 5,380 |
| Shrubs | 1,032 | 598 | 72 | 87 | 1 | 4 | 270 | 0 | 2,207 |
| Mobys | 3,882 | 2,584 | 198 | 347 | 29 | 17 | 707 | 0 | 3,436 |
| Armor | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 5 |
| Billboards | 83 | 37 | 0 | 0 | 0 | 21 | 25 | 0 | 22 |
| Sky | 102 | 61 | 0 | 0 | 1 | 0 | 40 | 0 | 39 |
| Particles | 948 | 870 | 0 | 0 | 0 | 2 | 76 | 0 | 73 |
| Effects including sheets | 1,057 | 616 | 0 | 0 | 19 | 28 | 394 | 0 | 46 |

| RAC2 | Records | Base | Chain | Lower | Pixels | CLUT | Neither | Empty | Keys |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Terrain | 1,595 | 352 | 291 | 398 | 0 | 463 | 91 | 0 | 1,524 |
| Ties | 2,606 | 499 | 491 | 667 | 2 | 639 | 308 | 0 | 2,293 |
| Shrubs | 573 | 97 | 99 | 157 | 2 | 112 | 106 | 0 | 476 |
| Mobys | 4,718 | 785 | 587 | 722 | 37 | 936 | 1,489 | 162 | 1,916 |
| Armor | 35 | 0 | 0 | 0 | 0 | 7 | 28 | 0 | 0 |
| Sky | 149 | 24 | 0 | 0 | 0 | 0 | 125 | 0 | 17 |
| Particles | 2,336 | 713 | 0 | 0 | 7 | 162 | 1,454 | 0 | 38 |
| Effects including sheets | 1,984 | 384 | 0 | 0 | 5 | 54 | 1,541 | 0 | 32 |

The missing RAC2 mobys are six entries in each level with no local image. Armor PIF2 extraction keeps
only the base in RAC2. No complete armor key matched. Check the original uploads, palette changes and
extra mips before concluding that these pictures are absent from the pack. Other unknowns include
content never dumped, pack selection, animated transfers and emulator settings. Filenames cannot
distinguish these causes. A source may never be drawn. A class can also limit how many mips belong
to it (`MeshBuilder::note`). The table is a search over possible names, not an instruction to substitute
whichever one happens to match.

The pack-side remainder before looking at regions and live GS data is disjoint by type.

| Pack | T8 whole | T8 regions | T8H | CT32 whole | CT32 region |
| --- | ---: | ---: | ---: | ---: | ---: |
| RAC1 | 1,839 | 178 | 83 | 16 | 1 |
| RAC2 | 659 | 209 | 21 | 3 | 0 |

### Original interface regions

All indexed region names in these samples specify a 256×128 T8 source and a 17×17 or 25×17 window.
The three RAC1 effect sheets and six distinct PAL RAC2 sheets allow an independent check. Searching
all fully contained windows with the correct palette produced the following **additional** names.

| Original data | 17×17 | 25×17 | All contained regions | Whole plus regions |
| --- | ---: | ---: | ---: | ---: |
| RAC1 US | 160 | 9 | 169 of 178 | **9,464 of 11,412 (82.93%)** |
| RAC2 PAL | 100 | 9 | 109 of 209 | **4,562 of 5,345 (85.35%)** |
| RAC2 US control | 71 | 5 | 76 of 209 | 4,528 of 5,345 (84.71%) |

These totals describe reproducible names on disc, including possible mip ranges. A matching window
does not establish the actual origin of a draw. Some regions may cross the sheet edge or use another
palette. Check GS state at the draw instead of scanning windows during play. The separate RAC1 direct
512×448 region resembles a screen-sized copy and remains unclassified. HD text and icons are excluded
from the resolver even when an underlying sheet has a match.

### Live samples

The optional instrumentation logs single-level GS identities and T8 regions. Each cell below counts
distinct matched names over distinct names seen by that probe. Native tables bypass the GS, so a lower
count on the modern renderer is expected. These are small scripted samples, separate from the census.
Both diagnostic builds use the games' original engine pin 934b780. Only names and aggregate statistics
are needed for comparison.

| Game and sample | GS path | Modern path |
| --- | ---: | ---: |
| RAC1 US, Veldin 660 frames | 25 / 46 | 4 / 5 |
| RAC1 US, pause input 500 frames | 30 / 51 | 4 / 5 |
| RAC1 US, title and menu 500 frames | 179 / 299 | 6 / 7 |
| RAC2 US, level 1 and pause input 4,100 vsyncs | 89 / 1,713 | 90 / 923 |

Across these six RAC1 runs 201 of 340 different names matched. Four were absent from the static
comparison. No actual region hit was observed in those samples. The offline window test is useful even
when a port emits different CLAMP state or handles a draw itself.
Of 139 misses, 136 were whole T8 and three CT32. For 124 misses, an offline record at that same
starting level has a longer chain that matches. The trace cannot confirm which chain PCSX2 would use.

RAC2 used the US executable and the PAL pack. Both paths ran `rac2-boot` with `RAC2_WARP=1` and
the contents of `tools/test/pad_pause_map.txt` as `RAC2_PAD_SCRIPT`. Together they matched **90 of
1,843** distinct names. These included 72 whole T8 and 18 of 68 regions. Three whole names were
additional to the US offline result. Those three and one region were additional to the PAL result.
Of the other names, 1,689 were whole T8, 50 regions, 12 T8H and two CT32. Of the 1,689, only eight
shared a pixel hash with the pack and 1,492 were 128×128 or 64×64. Just 38 misses had a matching
longer chain in the US tables at the same starting level. The rest need further investigation.
In particular, record the effective mip selection, upload history and active CLUT on the same draws
before interpreting the much higher offline coverage as replacement coverage. Counts include transient
GS decodes and omit native draws that never need one. Neither metric measures screen area.

## Format findings

Read against PCSX2 revision `1ea747fccc0cda0cf609b26b0ece8639674e0eee`. The prototype uses the
engine's own address layout and readers and the system xxHash library. It contains no PCSX2 code.

* [Names and scanning](https://github.com/PCSX2/pcsx2/blob/1ea747fccc0cda0cf609b26b0ece8639674e0eee/pcsx2/GS/Renderers/HW/GSTextureReplacements.cpp).
  Hashes are unsigned hex without required leading zeros. Order is texture, optional palette, optional
  `rWxH` (decimal), eight hex digits of flags, separated by hyphens. Older `r<hex>` encodes signed
  16-bit min X, exclusive max X, min Y, exclusive max Y, low to high. Subtract the bounds. A zero
  extent means the corresponding axis was unrestricted. Ignore retired TCC bit 14. Bits 0–5 are PSM,
  6–9 TW and 10–13 TH (log2 dimensions). Bits 15–22, 23 and 24–31 are TA0, AEM and TA1. Keep TEXA
  bits only for non-paletted formats with a nonzero GS format class. A dump's `-mipN` suffix does not
  provide a separate replacement key.
* [Source hash](https://github.com/PCSX2/pcsx2/blob/1ea747fccc0cda0cf609b26b0ece8639674e0eee/pcsx2/GS/Renderers/HW/GSTextureCache.cpp#L9278-L9441).
  Use one unseeded XXH3-64 stream. Feed the effective base then successive selected mips, without
  headers, alignment, palette bytes or intermediary digests. The effective base can itself be a mip.
  Walk the covering block rectangle left to right then top to bottom. For each block read its 256
  bytes in GS storage order, with address computed from TBP, TBW and PSM. No gaps between blocks.
  Common full-mask blocks are CT32 8×8, T8 16×16, T4 32×16. A flat row dump, whole physical pages and
  the final RGBA buffer all generally produce different hashes.
* [Format masks](https://github.com/PCSX2/pcsx2/blob/1ea747fccc0cda0cf609b26b0ece8639674e0eee/pcsx2/GS/GSLocalMemory.cpp).
  Use expanded rows when either dimension is smaller than a block, the format mask is partial
  (including CT16, CT24 and high-byte indices), max X is positive or min Y is positive. Hash one byte
  per palette index including unpacked T4, or four bytes per direct pixel after GS expansion. Skip
  pitch padding. A Y-only crop starting at zero can still use whole blocks. In the pinned source,
  the expanded-row start adds the horizontal inset in **bytes** even for direct colour. Test this
  quirk separately for unaligned direct regions. The diagnostic only attempts T8 regions.
* [Regions](https://github.com/PCSX2/pcsx2/blob/1ea747fccc0cda0cf609b26b0ece8639674e0eee/pcsx2/GS/Renderers/HW/GSTextureCache.cpp#L9169-L9255).
  Per axis, region clamp uses inclusive endpoints when ordered and narrower than the nominal size
  or extending beyond it. Region repeat with nonzero mask spans from FIX to (MASK OR FIX) inclusive
  if narrower, or equal with nonzero FIX. For each mip shift the origin and extent separately, keeping
  active axes at least one pixel. The name encodes extents only. Origin determines bytes and UV mapping.
* [Palette](https://github.com/PCSX2/pcsx2/blob/1ea747fccc0cda0cf609b26b0ece8639674e0eee/pcsx2/GS/GSClut.cpp).
  Independently hash all 16 or 256 active expanded RGBA words in index order, little-endian, including
  unused entries. Keep GS alpha. For the common T8 CSM1 CT32 upload swap palette index bits 3 and 4
  once. A T4 palette uses its 16 selected entries. A T8 CT32 CSA offset advances groups of 16, clamping
  the group to 15. CSM2 addresses come from TEXCLUT. Respect CLD and the current CLUT contents.
  For 16-bit colours shift each five-bit channel left three, choose TA1 for the high bit and TA0
  otherwise, clearing alpha for a zero word with AEM. CT24 uses TA0 with the same black exception.
  A palette hash is part of an indexed match. A palette-free probe is insufficient to select artwork.
* [Loaders](https://github.com/PCSX2/pcsx2/blob/1ea747fccc0cda0cf609b26b0ece8639674e0eee/pcsx2/GS/Renderers/HW/GSTextureReplacementLoaders.cpp).
  PNG and DDS only, extension case-insensitive. DDS accepts DXT1, DXT2/3, DXT4/5, DX10 UNORM
  71/74/77/98 (BC1/2/3/7), plus A8R8G8B8, X8R8G8B8, A8B8G8R8, X8B8G8R8 and R8G8B8.
  Respect row pitch and embedded mip sizes including small compressed blocks. Preserve supplied
  alpha. Opaque RGB PNG gets 0x80. RAC1's native PNG mod conversion would rescale alpha again.

## Original design and future work

This section records the feasibility proposal. See **Runtime behaviour** above for the
implemented limits. In particular asynchronous uploads and device budgeting remain future work.

1. **Discovery and choices.** Add a data-only pack provider to `rac::mods`. Inspect the immediate mods
   entries and recognized wrappers. Accept `mods/textures/<serial>/replacements`, `mods/<serial>/replacements`,
   either form under a named pack folder, and `<serial>.zip` at the corresponding roots. Match components
   case-insensitively without renaming them. Scan subdirectories of replacements and archive entry
   basenames. Treat one folder or archive as one pack with a stable relative-path ID, including serial
   where a wrapper contains several. Leave native `mod.json` metadata and code checks intact. Suppress
   duplicate wrapper rows. Skip the native texture cook and its build check for this layout. A zip has no
   build directory. Never extract it to disk.
2. **Policy.** One initially off row per recognized pack using the existing Mods page, choices file and
   restart semantics. RAC1 needs the same provider in its own list. Respect safe mode and the game's
   mods-off switch. Prefer the active disc serial. Offer other verified serials of the same game as
   explicitly labelled opt-ins with exact-key matching only. This matters for US RAC2 with a PAL pack.
   Do not guess game identity from a similar serial. With no enabled pack, stop after discovery. No
   pack index, texture hashing, jobs, GPU allocation or changes to the normal hot path.
3. **Identity.** A proposed engine texture-pack module owns normalized keys, source adapters, the filename
   index and asynchronous requests. Keep two inputs, an original indexed view with mip spans, and a
   coherent GS snapshot with TEX0, TEXA, CLAMP, TEX1, MIPTBP, CLUT and selected LODs. Capture before
   palette correction, decoded content deduplication, atlas packing or mod overrides. Filter on indexed
   format and size before hashing. Compute keys once per original asset or changed GS generation. Cache
   by source, effective mip range, palette generation and crop. Never access live VRAM on a worker.
   Do not hash a renderer-generated mip. Prefer the observed draw range, then a proven same-base
   standalone key when the pack was dumped without mipmapping. Never promote a lower mip or reuse a
   pixel-only match. Ambiguous source mappings keep the original.
4. **Conflict resolution.** Exclude HD fonts, icons, host art, explicit skins and GPU feedback sources
   before lookup. For eligible originals walk active mods in the existing order, highest priority then
   ascending folder or stable pack ID. Within a mod prefer the explicit native override, then the exact
   pack key. Preserve whole-table overrides as a unit at that mod's priority. For a pack with duplicates,
   choose a valid DDS with embedded mips first, then other DDS, then PNG, then lexical path. Report
   collisions once. A failed candidate falls through to the next valid source. Apply generated detail
   layers only when no explicit artwork won. Never process replacement art as fresh input.
5. **Draw correctly.** Keep logical dimensions for UVs, wrapping, glyph bearings and GS LOD. Bind
   replacement storage separately. Plan native array groups by resolved dimensions and format before
   `MeshBuilder::arrange`, or bind a stand-alone image per changed run. Do not inflate every layer to
   the largest replacement. Update opacity, shadow masks and descriptors together at a frame boundary.
   The original remains resident until the replacement is ready. Keep original GS memory and readbacks
   unchanged. A blended or animated image can only match its exact current frame and palette. Replace
   separately identified ingredients before composition when possible. For an atlas use the matched
   region on the corresponding draw with its own UV transform. Leave unknown crops, synthetic missing
   levels, procedural surfaces, rendered reflections and video alone.
6. **Loading and memory.** Index names and archive metadata first. On this machine one Python directory
   pass took about 50 ms for the DDS pack and 26 ms for PNG. Opening every header added about 1.95 s
   and 1.14 s respectively. These are single observations, not game loading benchmarks. Both packs
   reached 4096 on the longest side. Of the 11,412 DDS files, 11,411 are BC7 and one DXT5, all reporting
   a single level. Preserve supported BC formats, read embedded mips when present, and budget for mip
   generation or a fallback decode when absent. A 4096² RGBA8 image costs 64 MiB base or 85.3 MiB
   with a complete chain. BC3/BC7 take 16/21.3 MiB and BC1 8/10.7 MiB. Twelve full RGBA chains alone
   take about 1 GiB. Never preload a whole pack.
7. **Suggested initial limits to measure.** Request visible keys first, then upcoming level assets, on
   bounded workers. Start with a GPU cache capped at the smaller of 512 MiB and a quarter of available
   device budget, a 128 MiB CPU staging cap and a soft 8 MiB upload allowance per frame. Split larger
   uploads across frames. Account for simultaneous CPU and GPU copies, mip scratch and pending frees.
   Evict least recently used unpinned images after GPU fences. Reject impossible dimensions, truncated
   streams, invalid pitch, excessive decompression, traversal and corrupt entries. Rate-limit logs and
   remember failed paths for the run. Missing files must never block play.

Further verification should compare
fixed-frame pictures with no pack, disabled pack, a matching pack and conflicting or damaged packs.
Include original and HD menus, HUD, a character, a distant object, animated effects and each GS fallback.
Measure cold and warm level loads, frame spikes, resident bytes and evictions under pressure before
choosing defaults. The game-specific source maps are in each game's `docs/pcsx2-packs.md`.
