# Modding, content and tools: design (first draft, 2026-12-10)

This page designs how the engine loads content that is not the disc's: mods, levels of our own, content of another game,
code in mods, the SDK a modder writes against, and the editor. It is a design, not a plan of record: nothing here changes
what a game runs until a step of section 11 lands with its proof. Like the rest of the engine, every step is an option whose
unset value is each game's current behaviour (DESIGN.md section 5, rule 2).

Inputs (read only):

- rac1-native-game `native/1.0` `39677a71` (and `main` `cb99b233`: its SDK, examples and mod docs are the same files):
  `docs/mods.md`, `docs/sdk.md`, `docs/custom-levels.md`, `docs/open-engine.md`, `sdk/rac1_mod.h` (`RAC1_MOD_ABI 19`),
  `sdk/rac1_mod.cmake`, `runtime/kernel/mods.{h,cpp}`, `src/setup/level_compose.cpp`, `src/game/enhance/mod_code.cpp`,
  `examples/night-arena/`, `bundled-mods/night-arena/`;
- rac1's native plan, `rac1-scratch/native/DESIGN.md` section 5 (the SDK) and stage 10;
- rac2 polish `9883cd7`, rac3 `wip/a4`, Deadlocked `8fb60ae`: their disc layers (`runtime/kernel/disc.cpp`), none has mods;
- this repository's DESIGN.md (sections 3, 11.5, 12), camera.md, a5.md, compat.md.

## 1. Goals and the acceptance bar

The user's goals (2026-12-09 and 2026-12-10): one engine for the four games, a possible collection of all four, content
crossing between games, mods, an SDK, scripting, a level editor ("RAC Editor"), a fan-made fifth game, and (new on
2026-12-10) online play ([online.md](online.md)).

Three rules from the user frame everything below:

1. **Daino's Arena is the test level** (2026-12-10). The engine, the SDK and the editor are measured on it: if the engine
   loads it, the SDK runs its plugin, and the editor opens, changes and saves it, the rest follows. The second bar is
   **editing the original levels**.
2. **No regression from rac1's SDK** (2026-12-10). What rac1's mods can do today (section 2) stays possible on the engine,
   then grows. The current SDK is a first version and will be improved, but never by taking something away.
3. **Everything documented, no stray commits**: each step has its branch, its proof, and its row in compat.md.

What the Arena already proves today: it is one of rac1's nine tours, `08_mod_night_arena` (1800 frames, `RAC1_MODS=1`,
`RAC1_MOD_CODE=1`, `RAC1_GOTO=night-arena@60`, `RAC1_MOD_TEST=arena_rail`), and rac1's gate w76 on the engine
(rac1 `9ac87129` on the engine's `rac1-a2` `4d203c4`, whose code `engine-1.0` holds) passed it byte-identical 19 times, in every
mode the gate runs it in (`rac1-scratch/native/orch/w0/gate_w76.log`, 2026-12-10 05:29).
So **the Arena runs on the engine now**. What would break it is later: rac1's native stage 10 removes the PS2 memory image the
plugin reads (section 3).

## 2. What exists today (rac1 only)

rac2, rac3 and Deadlocked have no mods. All four read their data through the same shape of disc layer
(`runtime/kernel/disc.cpp`: `assets/iso/`, `assets/dumps/`, `assets/disc/`, `assets/generated/`), with hard-coded `assets/`
paths; rac1 alone has `io/asset_paths` (one root: `RAC1_ASSETS`, `assets.txt` next to the program, or `assets`).

rac1's mod system, the baseline:

| piece | what it does | where |
|---|---|---|
| the mods folder | `mods/<folder>/` next to `assets/`; `.` and `_` folders are not mods (`_dump/`) | `runtime/kernel/mods.cpp` |
| the manifest | `mod.json`: `name`, `author`, `version`, `description`, `priority`; `kind: "level"` with `level.id`, `level.format` (1..3), `level.base` (0, 3, 4, 16) | `mods.cpp` |
| load order | priority high to low, then folder name; the first wins; `[mods] conflict:` logged | `mods.cpp` |
| choice | Options > Mods, `mods.txt` in the config folder (`on`, `off`, `on-code`); a change applies at the next start; "Mods on: N" on the title, main and pause menus | `mods_menu.cpp` |
| disc files | `mods/<m>/disc/<layout path>` read instead of the disc's file, **same size only** (sectors), per disc region | `disc.cpp` (`mods_disc_file`) |
| textures | `mods/<m>/textures/<hash>.png`, FNV-1a 64 over the decoded RGBA, any size; the dump (`RAC1_TEX_DUMP`, `mods/_dump/textures/index.txt`) | `src/game/render/texture_mods.cpp` |
| level mods | a new level on a host slot (19..34): `level/level.txt` + OBJ collision and meshes + PNG + WAV/OGG/VAG; **composed by the setup with the player's disc** into `assets/generated/mods/<m>/` (composer version 9, an inputs stamp: an old build is "needs setup") | `src/setup/level_compose.cpp` (4088 lines), `level_slots.cpp` |
| level.txt | about 40 line kinds: hero, ship, base, spawn pools, `import <level>:<class>`, paths, sessions and checkpoints (format 3), sections and portals, game worlds as sections, hero modes, bosses, rails and rails files, items, own classes, objects, sounds, triggers, music and music tracks, sky, colours, offsets, pictures and banners | `docs/mods.md` "Level mods" |
| the asset pool | classes of other planets, made from the player's disc (`data/pool/names.txt`), imported with what they spawn | `src/game/enhance/pool.cpp`, `docs/open-engine.md` |
| code | a native plugin, C or C++, **built from source on the player's machine** by the setup (`sdk/rac1_mod.cmake`, the game's float flags); off until turned on and confirmed; `prebuilt/` allowed | `src/setup/mod_plugins.cpp`, `mod_code.cpp` |
| the SDK | `rac1_mod.h`, ABI 19: `rac1_api` (128 services) and `rac1_mod` (19 callbacks), both append-only and size-prefixed, `RAC1_API_HAS`; structs carry their size | `sdk/` |
| saves | a plugin's bytes in `save<N>.pc` under its folder's name, kept when the mod is off | `advanced.cpp` |
| bundled mods | `bundled-mods/<m>/` installed into `mods/` by the setup, replaced only when untouched (`.bundled-mod` hash), `bundle.json` for files kept elsewhere | `tools/bundled_mods.py` |
| tests | headless runs are vanilla unless `RAC1_MODS=1` (code also `RAC1_MOD_CODE=1`); `RAC1_MODS_DIR`, `RAC1_MODS_FILE`; with no mod on the game is byte for byte the original | `mods.cpp` |

The SDK's surface, by group (ABI where it came): the log and files (1); **raw memory** (1: `ram` read inline through
`rac1_lw` / `lh` / `lb` / `lwf`, `sw` / `sh` / `sb` / `swf`, `ov`, `ee_alloc`, `replaying`); mobys by uid and their links
(1); collision lines (1), rays and near queries (2); the hero (1, 2, 12, 18); sound and music (1, 2, 19); HUD (1, 4, 14);
camera (1, 11); pad (1, 4); random (1); `call_port` (1); the level's own classes and objects (2); hits and damage (2);
triggers (2); the base level's objects (3, 5); the vendor, lights (4); weapons (5); imports of other planets' classes (6, 8);
paths and groups (8); sessions and checkpoints (9); sections (10, 17); rails, set pieces, fades, camera takes, hazards (11);
bosses (13); saving (15); the hoverboard (16). The callbacks: level start / end, frame, hud, camera, object update, new game,
save / load, test, shutdown (1); trigger (2); respawn, session save / load (9); section leave / enter (10); rail (11);
boss (13).

**What the Arena uses** (`arena_plugin.c`, 5223 lines): almost every group above, plus raw reads and writes on 74 of its lines (160 calls). They touch the
moby's position `+0x10..0x18`, state `+0x20`, flags `+0x34`, pvars pointer `+0x78`, class `+0xa6`, a pvar word `+0x104`
(Gadgetron's weapon), and through `ov()` the text list, the text count, the item table, plus fixed words (the game's
language, gold items). rac1's native plan (section 5.1) lists the same set.

## 3. The SDK baseline: ABI 19 stays working

**Rule: an ABI 1..19 plugin, built against today's `rac1_mod.h`, runs on every later rac1 built on the engine, with the
same results.** This is the user's no-regression rule written as a contract. It has two halves:

- **The services and callbacks**: 128 + 19 entries, in their table order, forever (they are already append-only). The
  engine's SDK (section 6) implements them for rac1 as a *profile*: `rac1_api` becomes a table the engine fills from its
  own services, plus the rac1-only ones (Veldin's base levels, the vendor, Kalebo III's enemies) from rac1's code.
- **The raw memory** (`ram`, `rac1_l*`, `s*`, `ov`, `ee_alloc`). Inline reads are compiled into the plugin: they read
  `a->ram + addr` with no call into the game. While rac1 keeps its EE memory image (until its stage 10), this works as
  today. After stage 10 there is no image to read.

**A conflict, decided.** rac1's native plan (`rac1-scratch/native/DESIGN.md` 5.2 and decision 4) takes the opposite road: a
clean break, "ABI 18" with typed, offset-free services, no shim, old plugins refused. It predates two facts: ABI 18 and 19
have since been used (Giant Clank's energy, music tracks), and the user's rule of 2026-12-10. Proposed instead:

1. **Typed services first, as an addition** (ABI 20 of `rac1_api`, the next free number; not "18"): rac1's 5.2 list
   (`moby_get_pos`, `moby_class`, `moby_pvar_read`, `item_name`, `level_text`, ...) appended to the table. Nothing removed.
   The Arena and `examples/` move to them, one service at a time, each move proved by tour 08 byte-identical.
2. **The raw surface kept, then shimmed.** Until stage 10: as today. At stage 10, `ram` points at a **legacy view**: a
   32 MB buffer the game refreshes, before each callback, with the words section 2's audit found (the moby fields of
   the mobys handed to the plugin, the fixed words, the `ov()` tables), and whose writes through `s*` are mapped back to
   the native fields. Unknown addresses read 0 and are logged once (`[mods] <folder>: raw read 0x...`). The shim is
   bounded by the audit: what plugins read is listed, nothing else is promised.
3. **A raw-free plugin is marked** (`mod.json` `"raw_memory": false`, checked at build time by not defining
   `RAC1_RAW_MEMORY` in the header): only those run on other games and on the collection (section 8). The raw surface is
   rac1's, by nature: the offsets differ in every game (the class at `+0xa6` in rac1, `+0xaa` in rac3).

Decided (section 12): the shim (2), not rac1's clean break, because it is what the rule asks,
it costs a bounded table, and no binary plugin of a third party exists yet to measure it on, so the Arena is its test
(rac1's plan also names an `examples/custom-level`, not in `native/1.0`'s tree).

## 4. Layers

```
 L5 tools       rac-sdk (headers, cmake, the cooker CLI), rac-editor
 L4 code        native plugins (C ABI, per game profile)  |  sandboxed scripts (later, section 5)
 L3 registry    ids <game>:<level>:<what>, classes, levels, slots, sounds, textures; who gave each
 L2 cooking     sources (level source, OBJ / glTF, PNG, WAV / OGG) -> per-game builds, made on the player's machine
 L1 packages    mods/<folder>/mod.json (rac1's manifest, a superset), the player's choices, load order
 L0 content fs  rac::content: the mounts (disc, generated, each mod), the layers, the override policies, provenance
```

Each layer is an engine module or a set of contracts; each game supplies what is its own through the description
(DESIGN.md section 3): its disc layout, its formats' cookers, its class tables.

### L0: the content file system (`rac::content`)

What rac1's `mods_disc_file` and `mods_files` do, made general:

- **Mounts**, in order: the base (`assets/` through the game's root: rac1's `asset_paths` rules moved in), then each active
  mod, highest priority first. A lookup of a relative path (`disc/levels/level03/data.wad`, `textures/3f2a...png`) returns
  the winner and who gave it; `list(sub)` returns every name under a folder with its winner (rac1's `mods_files`).
- **Policies per subtree**, given by the game: `replace` (any file), `same_size` (rac1's disc files: the sectors), `deny` (a mod may not give it: the program, the oracle's data). A file a
  policy refuses is not used and is logged, as rac1 does.
- **Conflicts** logged at each lookup, in rac1's words (below).
- **Vanilla by default**: a headless run mounts nothing but the base unless `<PREFIX>MODS=1` (`RAC_ENV("MODS")`, so rac1
  keeps `RAC1_MODS`, `RAC1_MODS_DIR`, `RAC1_MODS_FILE`), so every game's goldens stay what they are.
- No per-frame lookups: paths are resolved where a file is opened (rac1's rule for `asset_path`).
- **The same as rac1's** (`runtime/kernel/mods.cpp` at `39677a71`), since M1's engine side: the order, the fall-through (a
  mod's disc file of the wrong size is skipped and the next mod's tried, then the disc's), the disc index made once, the
  textures' list in rac1's order, and the log lines word for word on the same streams (`[mods] conflict: <path> from <a>
  (priority p) over <b> (priority q)`, `[mods] <path>: <mod>'s file is N bytes, the disc's M: not used (...)`, `[mods] disc
  file <path> from <mod>`). `tests/content` holds rac1's four functions copied as they are and compares them with the module
  on 200 random sets of mods: the same files and the same lines. Name parsing stays the caller's (rac1's textures read an
  upper-case hash too: `texture_mods.cpp` parses the names `list()` gives); there is no `keyed` policy.

### L1: packages

`mod.json` stays rac1's object; every field is optional, so every rac1 manifest is a valid package. Added fields:

| field | what |
|---|---|
| `game` | the game the mod is for (`rac1` .. `dl`); missing: the game that reads it (every rac1 mod today) |
| `games` | a mod for several games (a texture pack per game, a cross-game level): the parts per game under `<game>/` |
| `requires` | other mods by folder and version range; a missing one: "Needs <mod>" in the Mods menu |
| `sdk` | the SDK profile and ABI its code was built for (rac1's `rac1_mod_abi()` keeps working as the answer for rac1) |
| `raw_memory` | section 3 |

The player's choice stays `mods.txt` per game (its config folder is the game's), and the confirmation for code stays.

### L2: cooking (the composer, generalised)

rac1's rule, which every game keeps: **a mod ships only its own work; anything made from the disc is made on the player's
machine** (the setup composes the level from the player's disc; the asset pool is made from it). Hence:

- **Sources** are what a modder edits: `level.txt` (rac1's, versioned by `level.format`), OBJ, PNG, WAV / OGG / VAG. Added
  later: glTF (models with a rig, the MRP's next step in rac1's "not supported yet"), and a structured level source
  (section 7) that `level.txt` converts to without loss.
- **Cookers** turn sources plus the player's disc into a build under `assets/generated/mods/<folder>/`, with a stamp of
  the inputs and the cooker's version (rac1's `kLevelComposerVersion` and `mods_level_inputs_stamp`). One cooker per game
  for what is game-shaped (a level's WAD, the class tables): rac1's composer is the first, moved behind an interface
  (`rac_game/content/cook_level.h`); the format-neutral parts (OBJ / PNG / audio decoding, the stamps, the build cache, the
  log) become engine code.
- The cooker runs as the setup does today (`<game> --setup --level-mods`), and from the editor (section 7).

**The converters, first form (2026-12-10)**: the format-neutral part of L2, in `tools/cook/` (Python alone, so the setup,
the editor and a modder's machine can all run them; a game's `Cooker` (`rac/content/cook.h`) calls them as steps):

- `textures.py`: MRPT (rac1's texture asset, which rac3's setup also writes for its levels) to one indexed PNG per texture
  and back. The PNG's palette is in index order (the GS's CSM1 order undone) and its alpha 0..255 (the GS's 0..0x80); the
  palette words as stored and the smaller mips ride in chunks of their own with a checksum of what the picture shows, so
  an unchanged picture gives the file back byte for byte, and an edited one (indexed, or RGB / RGBA of 256 colours at most:
  a paint program's save) gives its pixels, its palette from its colours, its mips made from it by taking every other
  pixel. An entry that is not a picture of its size (rac1's armor files' 0 x 0 ones) is kept as its bytes.
- `models.py`: glTF 2.0 (`.gltf`, `.glb`) to the OBJ + .mtl + PNG files the mods' levels use, and OBJ back to glTF (one
  file: the buffer and the textures inside). glTF's +Y up is the games' +Z up (a glTF (x, y, z) is the game's (x, -z, y)),
  its v runs down; every node's transform is applied (normals by the inverse transpose, the winding kept under a
  mirroring scale); triangles only (an OBJ's polygons as fans; its line elements, rails, stay OBJ).
- `png.py`: PNG written and read with zlib alone (indexed, grey, RGB, RGBA; 1..8-bit palettes; not interlaced).
- Not yet: rigs and animation in glTF (the MRP's moby meshes are the next source, through their exporter), sounds,
  a quantizer for pictures of more than 256 colours (refused, with the message saying so), the games' own model formats
  out to glTF (rac3's world asset, the mobys' `.mrpm`).

### L3: the registry

Every piece of content gets a stable id `<game>:<level>:<kind>:<name or number>` (`rac1:kalebo:class:1445`,
`rac3:veldin:class:...`, `mod:night-arena:sound:gong`). rac1's `import <level>:<class>` reads as `<this game>:<level>:<class>`,
so every level.txt stays valid. The registry records who gave each id (the disc, the pool, a mod), which is what the
editor's browser, a conflict line and a crash report show.

### L4: code

The plugin model stays rac1's (section 2): a C ABI, a table of services and one of callbacks, both append-only and
size-prefixed, the game's float flags, built from source by the setup, off until confirmed. What changes is where the table
comes from: the engine's SDK (`rac_mod.h`) holds the **common** services (log, files, entities by handle, hero by player
index, collision queries, sound, HUD, input by player, random, saving, sessions, sections), and each game adds a **profile
table** of its own (rac1's Veldin, vendor, Kalebo III services). rac1's `rac1_api` becomes the union, in its existing
order, so a rac1 plugin sees no change (section 3).

## 5. Scripting

| option | for | against |
|---|---|---|
| **native C plugins** (today) | exists, fast, the Arena is one; full C / C++ | needs a compiler on the player's machine (none on Android or a console), runs with the player's rights (hence the confirmation), not deterministic across compilers and platforms (floats, `-frounding-math`), so not safe for replays or online |
| **WebAssembly modules** | sandboxed (no confirmation needed for safety, only for taste), one binary for every platform incl. Android, deterministic if floats are kept to what wasm defines, any source language (C, C++, Rust, Zig), the same C ABI shape exposed as imports | an interpreter or JIT to embed (wasm3 or WAMR: small, MIT / Apache, interpreters run on every platform), slower than native for heavy code, a second build path in the SDK |
| **Lua / Luau** | quick to write, hot reload, a familiar choice for level scripting | a second API surface to keep in step, Lua's floats are doubles (the game's are PS2 singles), weaker determinism, one more language for the editor |

Recommendation: **keep native C as the reference and add WebAssembly behind the same tables** (the same services, the same
callbacks; a module's imports are the table's names). A mod can ship one or the other; the Arena stays native C until the
WebAssembly host proves it with tour 08's twin (the same plugin compiled to wasm, the trace byte-identical). Lua only if the
editor's level logic needs a lighter tool later. Wasm is what makes code in mods possible on Android and in online play
(section 9), the two places native plugins cannot go.

### The WebAssembly host (`rac::script`, M7)

`src/rac/script/wasm_host.{h,cpp}`, an opt-in module like `rac::content` (built only for a game that names `script` in
`RAC_GAME_MODULES`). The interpreter is **wasm3** v0.5.0 (MIT): small, plain C, runs everywhere an interpreter must (no
JIT, so Android and consoles too). The game makes the target `m3` before the engine, as it makes `glad` and `glfw`;
`tests/script` shows how (FetchContent, pinned to the commit). wasm3 is in minimal maintenance; WAMR (Apache 2.0) is the
replacement if it stops building, and the header hides which one is used.

- **The same source.** A mod is written for `rac1_mod.h` and nothing else: `sdk/wasm/build.sh mod.wasm mod.c...` compiles it
  beside `sdk/wasm/rac1_wasm.c`, which fills the mod's `rac1_api` with the module's imports (module `"rac1"`, the services'
  names) and exports the callbacks `rac1_mod_main` set. `sdk/wasm/libc/` is the little of the C library a mod uses (strings,
  `snprintf`, `sscanf`, `qsort`, `malloc`, the maths: what wasm has no instruction for is the game's own C library, so a
  sine is the native plugin's). Any clang that targets wasm32 will do.
- **The game's side** is `sdk/wasm/host/rac1_wasm_bridge.{h,cpp}`: it takes the table the game gives every plugin and gives
  back a filled `rac1_mod`, so to the game a wasm mod is one more native plugin.
- **Both sides are written from the header** by `tools/sdk/wasm_bindings.py` (`--check`: they are what the header gives now;
  a new service of the header is picked up by running it again). Of ABI 20's 158 services 147 are generated, 3 are by hand
  (`class_define`, `object_state`, `music_track_now`) and 8 are left out by design (below).
- **The game gives the services** as `HostFn` (module, name, wasm3 signature, a function taking a `Call`). A `Call` reads
  the arguments, sets the result, and turns a pointer into the mod's memory into bytes only after checking them:
  `bytes(n, len)` and `str(n)` are null when any byte is outside the mod's memory (a string must end inside it). A service
  that gets null calls `trap()`: the mod's call fails with that message, the game goes on. The mod never sees the game's
  memory, only its own.
- **Types checked**: the host calls an export only when its arguments and result are i32 (wasm3 reads and writes them by
  the export's own types; an i64 would overrun the host's 32-bit slot), and nothing runs after a load that failed.
- **Refused at load, not later**: bytes that are no module, and an import the game does not give (the module is compiled
  when it loads, so a missing service is named then, not at its first call in the middle of a level).
- **Deterministic**: an interpreter, no host clock, no threads, nothing but the services. With the same services' answers
  the same calls give the same results on every machine (the test runs a mod twice and compares). Floats are wasm's IEEE
  singles; a NaN's bits are the one thing wasm leaves open, so a value that must match across machines should not depend
  on them.
- **What it does not give, by design**: `ov`, `sw`, `sh`, `sb`, `swf`, `ee_alloc`, `call_port` and `mod_path`, and `ram` is
  NULL: the game's raw memory and the files. A mod that calls one is stopped and the log names it. That stays the native
  plugins' legacy view (section 3); a wasm mod uses the typed services of ABI 20 (M3).
- **What it does not protect**: the machine and the program are safe from the mod (only its own memory, at most 64 MB), the
  game's *state* is not. The services that take a game object's address (`moby_moved`, `moby_remove` ...) trust it as they
  trust a native plugin's: a wrong one can break the level being played.
- **A budget per call** (`rac/script/wasm_meter.{h,cpp}`): wasm3 has no fuel counter, only a hook before each function call.
  At load every loop's head gets a call of an empty function added at the module's end (no index moves), so the hook counts
  calls and loop turns; past `kSteps` (100 million) the call fails with "it ran too long" and the mod is stopped. The count
  is the module's, not the clock's: the same on every machine, as online play needs. Not a bound on time: one step may be a
  service's work or a copy of the whole memory; a plain endless loop held the game 0.9 s here before it was stopped. A module
  with an instruction the interpreter lacks (SIMD, threads) is refused at load with its number.
- **A safety net, not part of the contract**: the hook also stops a mod whose calls nest past 512 KB of the thread's own
  stack. Where that falls depends on the compiler, its options and the system, so two machines may stop a runaway
  recursion at different depths. Open for online play (a depth counted in calls would do).
- **In RAC1**: `tests/build/rac1/m14-wasm.patch`. A mod gives `plugin/prebuilt/rac1_mod.wasm` with no `CMakeLists.txt`; the
  setup copies it into the build and `mod_code.cpp` loads it through the bridge as one more plugin. The typed Arena compiled
  so, its source unchanged, plays its 39 test modes byte-identical to the native one, every log line the same
  (`arena_acceptance.py wasm`). wasm3 is
  optional in the patch: its release's commit, its sources checked against their SHA-256; with no network, another wasm3 or
  `RAC1_WASM_MODS=OFF` the game builds without it and refuses such a mod by name. Run on Linux (GCC). For Windows (clang,
  MinGW-w64) `tests/script` passes under Wine and all of RAC1's sources compile; the game itself was not linked or run there.
- **What it costs**: the whole of a plugin's time in a frame, services included, the Arena on a busy desktop (load 11):

  | mode | native: mean, 99th percentile | wasm: mean, 99th percentile |
  |---|---|---|
  | `arena` | 0.12 ms, 2.1 ms | 0.40 ms, 10.1 ms |
  | `arena_ch3k` | 0.12 ms, 1.6 ms | 0.68 ms, 14.7 ms |
  | `arena_ch18k` | 0.38 ms, 1.4 ms | 0.63 ms, 2.1 ms |

  The average is small, the peaks are not: every 30th frame takes 1 to 2 ms native and 9 to 22 ms interpreted, more than a
  whole frame at 60 a second. The Arena's search of its whole floor for the enemies' paths (`nav_field`, a Dijkstra) is what
  its code does at that pace (read, not profiled); a search like it run alone is 7 to 11 times slower than native, with or
  without the step count (about 20% of it at most) and whatever wasm3's compiler options. So a wasm mod should spread a long computation over frames, and the Arena stays a native plugin until its search is spread
  or is a service of the engine's.

## 6. The SDK and the tools: layout

```
rac-engine/
  sdk/
    rac_mod.h               the common C ABI (handles, player and view indices, no addresses); size-prefixed, append-only
    rac_mod.cmake           a plugin with the game's float rules (rac1_mod.cmake generalised; RAC_SDK_GAME picks the profile)
    profiles/rac1_mod.h     rac1's ABI 19 header, moved, with its raw surface (section 3); rac2_mod.h ... as games join
    wasm/                   the same header for a mod compiled to wasm: build.sh, its C library, the game's bridge (section 5)
  src/rac/content/          L0, L1, L3 (module rac::content)
  src/rac/mods/             L4: plugin loading, the tables, the callbacks' dispatch (module rac::mods, after the facades)
  tools/cook/               L2's format-neutral converters (textures.py, models.py, png.py), the level sources
                            (level_source.py, rac3_gameplay.py) and the world readers (rac3_world.py); later rac-cook
  tools/editor/             rac-editor (section 7): level_model.py, gameplay_model.py, viewport.py, rac_editor.py
```

Each game keeps `sdk/` as a thin folder that includes the engine's (rac1's `docs/sdk.md` and `examples/` stay its own, and
`${RAC1_SDK}` keeps pointing at a folder that has `rac1_mod.cmake`), so no mod's CMakeLists.txt changes.

## 7. The editor

**Shape: a separate program, `rac-editor`, that drives a game program in an edit mode over a local socket**, rather than an
editor compiled into each game:

- the game already renders the level, runs its code and owns its formats; the editor never re-implements them. The game in
  edit mode (`--edit <mod>`) loads the level, stops the simulation on request, draws selection and gizmos as debug overlays,
  and answers queries (what is under the cursor, a moby's fields, the collision) through the same services the SDK has;
- the editor holds the **level source** (a structured form of `level.txt`, JSON beside the OBJ / glTF files), the asset
  browser (the registry, L3), the property panels, undo, and the cook button; after a change it writes the source, runs the
  cooker for what changed, and tells the game to reload the level (rac1's sessions already reload a level without a restart:
  the soft reset and `section_reset` are the starting point);
- one editor for the four games: what is game-shaped arrives from the game program (its class list, its property
  schemas), so the editor has no `if game ==`;
- Dear ImGui for the panels at first (already a dependency of rac1 and rac3), in its own window; a later Qt or web UI does
  not change the protocol.

**Editing the original levels** uses the same path: an **extractor** writes a level of the disc as level source (meshes,
collision, the placed mobys with their settings, paths, volumes, cameras) into a new mod, and the cooker writes back only
what changed, as an override of that level (a mod's `disc/` file of the same size, or a level slot replacing the original's
when sizes change). The player's own disc is never written, and the extracted files stay on the player's machine (they are
the disc's content: never shipped). It needs the stage B facades (`lvd::`, collision, `MobyView`) on the read side, and a
"same size" or "slot" writer per format on the write side.

**Its first form (M5, 2026-12-10)**: `tools/editor/level_model.py`, the model, and `tools/editor/rac_editor.py`, a Tk view of
the level from above. The model reads the level source (M4's `level_source.py`), finds the lines that place something
through a schema of where each kind keeps its position (`moby`, `object`, `hero`, `ship`, `checkpoint`, `entry`,
`trigger`, `rail`, `path` for rac1's level.txt), and edits them in place: a number not edited keeps its spelling, an
edited one is written in its shortest form, and nothing else in the file moves. A kind the schema does not know is edited
as text. The game's own view (edit mode) replaces the map later; the model stays.

**The viewport, its first form (2026-12-10)**: `tools/editor/viewport.py`. A *scene* is what the map shows: the world's
shapes (for a RAC3 level, read from the player's disc by `tools/cook/rac3_world.py`: its terrain's chunks, the tfrags'
bounding spheres, in the units the mobys' positions use; each tie and shrub at its place) and the entities' markers, taken
from the editor's model, so an edit moves its marker. Two views draw the same scene: `render()` into pixels and a PNG with
Python alone (a headless preview: tests, a machine without a GPU, a picture in the docs), and `rac_editor.py --iso <disc>`
on its canvas, live, the ground shaded by height under the entities. Not drawn yet: the meshes (they are the world asset
rac3's setup exports, drawn by the game; section 7's edit mode through `rac::vk` is where they appear) and the ties' and
shrubs' extent (their classes' spheres give radii 2 to 10 times the terrain's chunks: their units or a scale are not
understood, so they are dots until a check against the meshes settles them). A level.txt's ground is its own collision
OBJ (main's `collision <file>`, with its `up` and `scale`; its `offset` moves the OBJ and level.txt alike, so the picture
leaves it out of both): on Daino's Arena, 2,262 triangles, and all 77 markers of its main part on them; its sections are
worlds elsewhere, outside the view. A base level's own ground (a level.txt on a disc level) is not read yet.

**The Arena as the first test**: open `mods/night-arena` (its level.txt converted to level source and back with no change:
the cooker's output byte-identical), move an object, cook, reload, see it moved; then tour 08 on the unchanged mod stays
byte-identical. Then Veldin extracted and re-cooked unchanged with a byte-identical build.

## 8. Content across games and the collection

Three levels of crossing, in order of cost:

1. **Assets across games** (meshes, textures, sounds, collision): a level of one game uses a model or a sound of another.
   The cooker converts them into the host-drawn classes rac1's level mods already have (`class <name> <model.obj>`). Needs
   both discs set up on the machine, and the registry's `<game>:` ids. No game code crosses. **Possible in per-game
   binaries.**
2. **Behaviour across games** (an enemy of rac3 in a rac1 level, with its AI): the class's code must run in the host game.
   Today that code is each game's generated or ported code, with its own memory layout. It becomes possible when the class
   runs above the facades (stage D's shared moby system, DESIGN.md section 7): a rac3 class ported against `MobyView` /
   `HeroView` runs on rac1's facades. Until then: no.
3. **The collection** (one program, four games): DESIGN.md section 11.5, still open. Its prerequisites: a real `rac::ps2`
   namespace per game (DESIGN.md 12.7, today a macro seam), the games' own symbols in their namespaces (they mostly are:
   `rac1::`, `rac3::`), the description chosen at run time where it is a compile-time header today, one renderer contract
   (12.2). A launcher that starts the right per-game program gives the user a collection without any of that; this page
   recommends that first, and one program only if level 2 is wanted inside one session.

A fan-made fifth game is a mod set of `kind: "game"` (later): its own levels, its classes from any game's registry, its code
in plugins, run on one game's program as base (rac1's level mods already run on a chosen base level).

### 8.1 RAC3's level source (the first step across games)

rac1's mods place things in a text file (level.txt, rac1's own format); RAC3 has none. What one of its levels places
is in the level's **gameplay file** on the disc: the LEVEL header's file at +0x20, WAD LZ packed (rac3-native-game
`docs/reversing/level_load.md` sections 2 and 4; `languages.md` section 5 has its first words). The engine's tools now
read it and write it back, so an editor and a cooker can work on RAC3's levels as on rac1's:

- `tools/cook/rac3_gameplay.py`: the file read from the player's disc (read only, by sector, as the game does: the TOC
  at sector 1001, the level table at TOC + 0x7400), unpacked (WAD LZ, rac3's decoder line for line), and turned into a
  document `rac-gameplay-source` (JSON): the head's 40 words, then the file in regions. The three instance blocks are
  decoded into records with named fields (the class, the position, the rotation or matrix, the uid, ...); every word
  without a name is kept as `"+0xNN": "hex"`, every other block as its bytes. `to-bin` writes the file back, unpacked or
  packed (`--wad`: `wad_compress`, below).
- The WAD LZ stream, as the games' decoder reads it (RAC1 0x24d8d0, RAC3 0x800160: the same routine): the codes come
  through the scratchpad in 0x2000-byte halves; a half ends with the end code `12 00 00` and padding, and no code
  straddles two; a literal code right after literals traps. `wad_decompress` is that decoder step by step (it refuses
  what the game would trap on) and `wad_compress` is rac1's encoder (`src/formats/wad_encode.cpp` at `39677a71`), both
  ported as they are: the encoder's output is byte-identical to rac1's own on all 19 RAC1 levels and on 60 random
  inputs, and both decoders agree. (Until 2026-12-10 the packer cut the stream in 4 KB blocks and could follow literals
  with literals: lenient readers took it, the game does not. Section 8.2.)
- The layouts, found on the NTSC-U disc and checked on all its 51 levels (`survey`): head words 0x30 / 0x34 the tie
  class list and instances (0x60 bytes each), 0x3c / 0x40 the shrubs' (0x70), 0x48 / 0x4c the mobys' (0x88: the class at
  +0x28, the position at +0x40, the rotation at +0x4c, the pvar index at +0x68 ...); each instance block a 16-byte head
  (the count first), the records, then the padding to 16 bytes. Every record's class is in its kind's list, every
  position finite and under 100,000 units (`survey` checks no more than that). On level 1: 735 mobys, 1,960 ties, 1,894 shrubs.
- `tools/editor/gameplay_model.py`: the editor's model on that document, with level_model's interface (entities,
  points, move, the record's text as JSON, save); `level_model.open_model()` picks it for a gameplay source, so
  `rac_editor.py` opens a RAC3 level as it opens a level.txt.
- **Proved**: every level of the disc through the document and back gives the disc's unpacked file byte for byte, and
  the stored WAD LZ stream and our packer's (`wad_compress`) unpack to it through the game's decoder, and the packer's is smaller than the disc's on every level, 10 to 12% (`check`: 51 of 51); a moby, a tie and a shrub moved change their position's
  bytes and nothing else, and moved back give the disc's file (level 1 and level 28, the one with the most shrubs); a
  drag in the Tk editor on level 1 changed the one moby's x and nothing else; a record removed moves the blocks after it
  and the head's offsets with them, and put back gives the file back (`tests/cook/test_rac3_gameplay.py`, on a file made
  in the test).
- **Not proved yet**: the game reading an edited file. M8's engine side is done and its RAC3 patch is ready (section 11,
  M8): an edited level goes back as the disc's own sectors, packed and in place (`rac3_gameplay.py sectors`, the cook
  step `rac3-gameplay`; a file that packs larger is refused, and so is one larger unpacked than the disc's unless asked for
  (`--larger-unpacked`: where the game unpacks it is not traced yet): the load sizes its buffer from the LEVEL header's count,
  `align4k(count * 0x800)` below 0x1f0c000, and what lies below the primary file there is not known, so a larger count is
  not tried). Read through the overlay the way the patch has the game read it, it unpacks to the edited file
  (`tests/content/test_m8.py`); the game itself has not read it yet. Whether other blocks hold offsets
  into the file (they would need moving with an added record) is open: only the head's are moved. A field named here
  from its place and its values (the names follow rac1's moby placement and the Going Commando tools') is a guess until
  the game's code that reads it is read; the bytes are kept either way.
- **rac1's gameplay file** in the same document (`"game": "rac1"`; `LAYOUTS` in `rac3_gameplay.py`): 36 head words,
  the moby instances the block of word 17, 0x78-byte records with the fields of rac1's `MobyPlacement`
  (`src/formats/level_gameplay.h`) and the load's (`level_load.cpp`: the spawn rule at +0x08, the uid at +0x0c); the ties
  (word 13, 0xe0 bytes: the class, the draw distance, the matrix and position, then 0x80 bytes of static lighting) and the
  shrubs (word 15, 0x70 bytes: the class, the draw distance, the matrix and position, the colour) as the load reads them.
  All 19 levels of the NTSC-U disc through the document and back byte-identical, and packed by `wad_compress` 6 to 10% smaller than the disc's. `rac1-to-json` writes
  a level's document; `rac1-disc-file` writes an edited one as a mod's disc files (`rac1_collision.rac1_mod_files`):
  `disc/levels/levelNN/gameplay_ntsc.bin`, packed and padded to the disc file's size (rac1 takes a mod's disc file only
  at the original's size), its PAL twin `gameplay_pal.bin`, and `data.wad` when a tie with collision was moved or copied
  (each disc tie found in the document by its occlusion id, and on Gemlik Base and Quartu, where a few ids repeat, by its
  class and order). On any of the 19 levels:

  ```
  python3 tools/cook/rac3_gameplay.py rac1-to-json <rac1 assets> 12 hoven.json
  # edit hoven.json (the editor, gameplay_model.py move, rac1_add_moby / rac1_add_static / rac1_remove_moby)
  python3 tools/cook/rac3_gameplay.py rac1-disc-file <rac1 assets> hoven.json <mods>/my-hoven
  ```

  The editor's window does the same with buttons (`rac_editor.py --rac1`, a guide in [editor.md](editor.md)).
  `arena_acceptance.py levels` runs it on every level: the document through the editor's model and back
  byte-identical, the mod's files unedited the disc's (no data.wad); then a still moby moved 1 along x, a tie with
  collision raised 0.25 with its faces and a copy of a shrub 1 above it, all 19 levels in one mod, and a run of the
  game into each level (the disc's and the mod's): the moby at its new place, the tie only at its new place, the
  shrub's copy and its original, in the game's memory. `rac1_add_moby` adds a moby
  as rac1's composer places one (`level_compose.cpp` `place_mobys`): a copy of a record of the level appended after the
  others (the moby links and groups name records by their place, so appending moves none of them), a uid of its own,
  the spawn rule cleared but "gone once destroyed", no group; its pvars copied into an entry of their own, the words that
  name another moby none, its pvar pointers and shared pvar pointers given to the new entry too.
- **Next**, toward section 8's level 1: the same reader for rac2's gameplay file (Going Commando: the layout RAC3 keeps
  almost field for field), the class lists turned into the registry's `rac3:<level>:moby:<class>` ids, and the cooker
  that writes a mod's edited gameplay file through `Cooker` (section 4, L2) once RAC3 loads mods.

### 8.2 The editor's acceptance on rac1 (2026-12-10)

`tools/checks/arena_acceptance.py editor` takes a level through the engine's editor to the game and back out of its
behaviour trace, on rac1 `39677a71` with M1's patch, built on this engine, in a scratch tree with private assets (the
gate's worktree untouched):

| level | the edit | the cook | in the game |
|---|---|---|---|
| the Arena (`mods/night-arena`) | `level_model.py`: one moby (class 500) moved 2 units in x; one line of `level.txt` changed | rac1's own setup, `--setup --level-mod night-arena`: of the build's files only `gameplay.bin` changes (and the records) | tour 08: at frame 729 the moby is at (190, 163.5, 104), none at (188, 163.5, 104) where the baseline has it; the frame's other 15 objects where the baseline has them |
| Veldin (level 0, original) | its gameplay file from the disc as a `rac1` document, `gameplay_model.py`: one moby (class 1060) moved 2 units in x; 1 byte of the unpacked file changed | `rac1_disc_file`: packed (390,075 bytes), padded to the disc file's 430,080, the mod's `disc/levels/level00/gameplay_ntsc.bin` | tour 01 with mods on: the log says `disc file levels/level00/gameplay_ntsc.bin from editor-veldin`; at frame 0 the moby at x 142.92, none at 140.92; the other 307 objects where the baseline has them |
| Veldin, a moby added | `rac1_add_moby`: a copy of that class 1060 moby 3 units away (record 296, uid 298, its pvars, with a shared pvar pointer, copied to entry 258); the file 1,113,280 -> 1,113,440 bytes | the same | at frame 0 the new moby where it was put, the one it copies still in place, the other 308 objects as the baseline's; the new one in every frame of the level that lists objects (346 of 346) |
| Veldin, a tie and a shrub | `gameplay_model.py`: a tie (class 2260, a platform) and a shrub (class 467, a plant) in the camera's view at frame 550 raised 4 units; 6 bytes changed | the same | the game's memory at frame 550 (`RAC1_RAMDUMP`): both positions the new ones, the old ones nowhere; the screenshot at frame 550 shows both raised; the trace byte-identical to the baseline's (they change no behaviour) |
| Veldin, a moby removed | `rac1_remove_moby`: record 185 (class 1060, uid 100, in moby group 3); the 110 records after it one place down, the 4 links and 132 group entries renamed; the file 1,113,280 -> 1,113,168 bytes | the same | uid 100 in no frame of 560, every other object where the baseline has it in every frame; the game's memory at frame 550: its 22 moby groups and 4 moby links name, by uid, the mobys the disc's file names (the same removal without the renaming: a link and a group name the wrong moby) |
| Veldin, a tie and a shrub added | `rac1_add_static`: a copy of the platform (tie class 2260) 4 units above it and of the plant (shrub class 467) 3 units above it, each after its class's last record | the same | the game's memory at frame 550: 1,115 ties and 1,698 shrubs (one more each), both copies and both originals; the screenshot at frame 550 shows the floating platform; the trace byte-identical to the baseline's |
| Veldin, a tie with its collision | the landing pad Ratchet starts on (tie class 2260) raised 0.5 in the gameplay file, and its 31 collision faces (20 quads) with it: `rac1_collision.move_tie_collision` | the gameplay file as above, and `data.wad` (`rac1_collision.edit_data_wad`): the collision block laid out again in its own room, the asset data packed again by rac1's packer (8.9 MB where the disc's is 9.5), the file the disc's 13,438,976 bytes | both files used (the log); Ratchet 0.5 higher (31.427 -> 31.927), x and y unchanged, in all 232 frames the baseline has him on the pad; the same edit without `data.wad` plays byte-identical to the baseline (the row above): the height is the collision's |

Limits found on the way, each with what it means:

- **The packer wrote streams the game rejects** (fixed here). The first Veldin run crashed at the level's load
  (`Pointer resolution out of bounds: 0x10000000`): `wad_compress` cut the stream in 4 KB blocks, and the games' decoder
  reads 8 KB halves (section 8.1). It is now rac1's encoder, ported and checked byte for byte. **This touches M8**: the
  sectors `rac3-gameplay` cooked before this change would not have loaded in RAC3 (the same decoder); none had been
  loaded in the game. M8's `test_m8.py` passes again with the new packer; an edited level seen in RAC3 is still RAC3's
  thread's to do.
- **rac1's setup reads `mods/` and `data/` from its working folder.** `RAC1_MODS_DIR` is honoured only in a headless
  run or with the debug tools (rac1 `docs/mods.md`, "RAC1_TEX_DUMP and RAC1_MODS_DIR need the debug tools"): the start-up
  gate (`src/host/orig_main.cpp`, `debug_tools_gate_args`) removes every testing variable before anything reads it, and
  `--setup` is neither. **Lifted** by `tests/build/rac1/setup-mods-dir.patch` (rac1 `39677a71`; its thread applies it):
  the gate keeps `RAC1_MODS_DIR` when the arguments hold `--setup` / `-s`, the game in a window still drops it, and
  rac1's mods.md and env-vars.md say so. With it, the setup run from the game's folder with `RAC1_MODS_DIR` composes the
  edited folder to the same `gameplay.bin` (`arena_acceptance.py editor --setup-mods-dir`); with it applied the tours
  layer is still byte-identical (vanilla unchanged). Without it, the check runs the setup from a folder holding `mods/`
  and a link to `data/`.
- **`run_tours.py` gives `RAC1_MODS_DIR` to the mod tours only**: an original level's tour with a mod needs it given
  (the check does).
- **An original level is edited through its gameplay file only**: mobys, ties and shrubs have named fields, every
  other block is kept as bytes. The file goes back as a disc file of the original's size: an edit must pack within it
  (rac1's levels leave 6 to 10%: about 4,000 bytes packed on Veldin; an added moby costs 0x78 bytes and its pvars, a
  few hundred unpacked). It may grow unpacked by 0x10000 bytes at most, the budget rac1's composer allows its levels
  over their base file. The PAL file (`gameplay_pal.bin`, on the same disc: the game reads it in its 50 Hz mode, `level_load.cpp` with
  0x15ed80 set) is written too (`rac1_pal_disc_file`): the two differ only in the pvar data (block 22, values tuned for
  50 Hz: Veldin 48 bytes, Veldin's finale 318), so the PAL document is the edited one with the PAL bytes wherever the edit left
  the NTSC-U bytes as they were, and in a moby added as a copy, its original's PAL bytes (`rac1_pal_doc`). Checked
  statically on all 19 levels (the `editor` layer: each unedited document gives its PAL file byte-identical; with a
  moby copied and one removed, the PAL bytes everywhere but the edit's). rac1's port runs 60 Hz only (its 50 Hz mode is
  not ported), so no game run reads it yet.
- **Adding** (lifted for mobys): a moby is added as a copy of one of the level's own (its class must be placed in the
  level already: its model is in the level's data file), with its pvars copied as they are (where it stands, its state,
  its settings: a copy, not a fresh object of that class). Each moby costs the game 0x100 bytes of its level memory and
  its pvars: how much room there is past the original's is not traced (one added: fine; the composer keeps its levels
  within their base's count).
- **Adding ties and shrubs** (`rac1_add_static`): a copy of one of the level's own (its class's model is in the level's
  data file), at a new place, put right after the last instance of its class (the load counts a class's instances from
  its first one on: a class seen again later would start a new run). A tie's copy keeps its occlusion id: with a count
  different from the file's, the load looks each tie's occlusion and LOD masks up by that id (`level_load.cpp`, block
  35), so the copy is shown where its original is (Veldin's 1,114 ties have 1,114 different ids: every original keeps its own masks). The copy keeps its original's static lighting (baked for the
  original's place). Its collision is copied with `copy_tie_collision` (the original's faces placed by the copy's
  matrix; the original keeps its own): a copy of the landing pad 0.5 above it holds Ratchet 0.5 higher (its faces do
  not fit the block's room, so the block moves to the end, below).
- **Removing** a moby (`rac1_remove_moby`): the game names mobys by their place in the moby block (the load's map,
  `level_load.cpp` 0x1ac780, is by record) and by their uid only for the save's "destroyed" table and the level's code.
  The record is taken out, the uids kept, and every word naming a moby by its place renamed: the moby links' pvar words
  (block 20) and the moby groups (block 18) name the same mobys at their new places, and the removed one as the load
  names a moby that does not spawn (a destroyed one): a link -1, a group without it (a group left empty: none). Its pvars
  stay in their table, as a destroyed moby's do. The level's code that waits for a removed moby (a mission's target, a
  door's switch) behaves as when it was destroyed before the level loaded; which mobys the code needs is not traced.
- **A tie's collision** is baked into the level's collision (`data.wad`'s collision block, rac1's
  `src/formats/level_collision.cpp`): a tie's faces are the faces whose points all lie on its class's points (the most
  detailed LOD's, `level_mesh.cpp` `decode_tie`) where its matrix places them. `tools/cook/rac1_collision.py` takes
  them out and puts them back where the tie's new matrix places them (in every cell they reach, the composer's rule,
  `build_collision`; quads kept). Not every tie has collision (Veldin's class 2111 has none); shrubs have none of their
  own (`move_tie_collision` is for ties). **Room**: the edited block is first laid out again in its own place, leaving out
  only what the game never reads (unused points, a face listed twice in a cell, an empty
  hero list's padding; a quad listed again in another rotation is another pair of triangles and is kept): on Veldin that leaves 176 bytes, and a moved tie's faces cost 0 to 320 bytes (the original
  lists a face in fewer cells than it reaches: the rule it used is not known, so the moved ones are listed in every
  cell they reach). The pad raised 0.5 fits there. A block that does not fit goes to the
  end of the asset data (64-aligned, the index's +0x14 pointing at it, its old place zeroed): the game finds the
  collision by that offset alone (`level_setup.cpp` `level_collision_set(s4 + *(s3 + 0x14))`, rac1's
  `collision_span` ends a last block at the unpacked size) and lays its other memory (texture remaps, armor, the
  gameplay heap, the mobys) after the asset data's end. The asset data may then grow by the level's **memory room**
  (`growth_room`): the distance from where its moby array ends to where Quartu's (level 15, the fullest) ends, less
  64 KB, measured from the game's log (`[orig] level N started: ..., mobys X..Y`): on Veldin 7.0 MB; Quartu 0, Blarg
  (6) 0 KB, Rilgar (5) 24 KB, Gemlik Base (13) 181 KB, Kerwan (3) 244 KB; the rest 0.25 to 4 MB. The packed asset data
  must still fit the file's part (rac1's packer leaves room: on Veldin 650 KB). Veldin's block moved to the end with
  nothing changed plays tour 01 byte-identical, the game's mobys 798,528 bytes further (the `editor` layer's
  control). (A move of the pad by more than 0.5 is not seen in tour 01: Ratchet starts on it, and below 31.23 another
  surface holds him.) All 19 levels' collision through the cells and back give the same faces within their
  room (`python3 tools/cook/rac1_collision.py <assets>`); the bytes are laid out again only when edited. Veldin's whole
  block laid out again with nothing moved plays tour 01 byte-identical to the baseline (the `editor` layer's control).
- **The Arena's coordinates are the mod's**: `level.txt` is edited in its own frame, the setup adds its `offset`
  (176 188 104). The editor shows and moves what the file says.
- **The edit is through the editor's model, headless**: the Tk view's drag is the same call (`tests/editor`), not driven
  here. The trace's check is the level's first frame: later frames differ from the baseline by design (an object moved).

## 9. Online play and mods

Online play has its own design, [online.md](online.md) (2026-12-10; DESIGN.md 12.5 and 12.9 point to it): `rac::net`, a
session layer with input synchronisation on the deterministic simulation first (online.md model 1), the games' own messages
(model 2), authoritative replication for new modes after stage D (model 3). Its section 4 lists what the contracts must take
now. This section says what those items mean for mods and the SDK; it adds no requirement of its own.

| online.md section 4 | what it means for mods and the SDK |
|---|---|
| 1. `PlayerId`, `ViewId` and the pad slot are three indices (`kMaxPlayers`, `kMaxViews`: RAC3 4 views) | the SDK's common table takes a `PlayerId` where rac1's names the hero, the bolts, the health, the items, the pad (`hero()`, `pad_held()` ...) and a `ViewId` where it names the camera or the HUD (`camera_set`, `hud_text`); rac1's profile keeps its index-free entries as player 0 / view 0 |
| 2. input is a record per player per frame | a plugin reads input only through that record (`pad_held` / `pad_pressed` / `input_hold` become reads of player 0's record in rac1's profile); a plugin never reads devices |
| 3. the sim is deterministic by contract | mod code that runs in the sim (callbacks `frame`, `object_update`, the objects' `update`, `trigger`, `rail`, `boss`, `respawn`) keeps to it: no wall clock, no host randomness (`random()` already is the mod's own seeded sequence), no threads. Native plugins are built from source with the game's float flags, so the same build on the same platform computes the same; across platforms that is to prove with a tour's RAM hash, and WebAssembly (section 5) is the form that is deterministic by construction. A mod declares where its code runs (`mod.json` `"code_runs": "sim"` or `"present"`); an online session takes only mods whose sim code every peer has, byte for byte (the mods' stamps compared at the lobby) |
| 4. sim and presentation are separate steps | rac1's SDK already splits them: `hud` may run twice and writes nothing, and no other callback runs while the renderer replays (`replaying()`). The common table keeps that split: presentation callbacks (`hud`, `camera`'s drawing part) may be skipped or repeated, sim callbacks never |
| 5. state save and restore | a plugin's state joins the snapshot through the callbacks it already has (`save` / `load`, `session_save` / `session_load`); for rollback a plugin with sim code also gives `snapshot` / `restore` callbacks (appended, so older plugins are refused by an online session, not broken). The legacy raw view (section 3) is refreshed from the sim state, so it needs no state of its own |
| 6. entities have stable identities (stage D) | the same handles as section 10 item 1: generational, the same on every peer |
| 7. nothing of the game names a network | nothing of a mod does either: a plugin sees players, never peers or sockets (a mode's rules see `PlayerId`s, local or remote alike) |

## 10. Contracts that must change early

Ordered by when the work that would freeze them happens. Each is a decision cheaper now than as an API break later.

| # | contract | why now | where |
|---|---|---|---|
| 1 | **Entity handles, no addresses**: the SDK's common table names mobys, the hero and level objects by generational handles; fields by typed services (position, rotation, scale, state, flags, colour, class id, pvars by offset within the moby's own pvars) | the Arena's 160 raw accesses are rac1 offsets; rac3's differ; stage B / D facades (`MobyView`, `HeroView`) are about to be written and must offer what the SDK needs | facade, sdk |
| 2 | **`PlayerId` and `ViewId`** (two indices, online.md section 4 item 1) in every facade and service that names the hero, the pad, the camera or the HUD | split screen (DESIGN.md 12.3: RAC3 has 4 views) and online (section 9) | facade (camera C2), sdk |
| 3 | **Content through one file system**: every game's disc layer and generated-data reads go through `rac::content` (paths relative to mounts), never `"assets/..."` literals | four games open files by literal today; a mod, a second disc or a collection needs the lookup in one place | content, each game's `disc.cpp` (an A5-era file: its union should take the mount lookup) |
| 4 | **Stable content ids** `<game>:<level>:<kind>:<id>` in the registry, the save format and the SDK's string arguments | rac1's saves already key level mods by `level.id`; cross-game imports need the game in the id | content, saves |
| 5 | **The cooker interface** (sources + the player's disc -> build, with a stamp) | rac1's composer is game code today; the editor and other games need to call one interface | tools/cook, `rac_game/content/` |
| 6 | **SDK profiles**: a common table plus per-game tables, `rac1_api` the union in its current order | the no-regression rule (3) and code on other games | sdk |
| 7 | **Mod code in the simulation keeps online.md's determinism rules** (a mod declares where its code runs; sim callbacks apart from presentation ones; `snapshot` / `restore` for rollback) | online (section 9); replays and traces | sdk, mods |
| 8 | **Edit mode in the host** (a debug socket, stop / step / reload a level, overlays) | the editor's only way into a game without re-implementing it | each game's host, later an engine module |
| 9 | **The description chosen at run time** where it is a compile-time header (only for the collection, level 3 of section 8) | the facades' `requires` checks are written now; keep their header the one place a description is read (camera.md says the same) | facade |

## 11. Steps and their proofs

Each step is a branch on the engine (and, where a game changes, a branch there), merged into `engine-1.0`'s successor
after the gates of the games that take it. rac1's proof for anything that touches mods is its gate with **tour 08 (the Arena)
byte-identical**; rac3's is every engine object byte-identical while it does not take the step.

| step | what | proof |
|---|---|---|
| M0 (this branch) | this page; `rac::content`'s resolver as an opt-in module (no game builds it unless it names it) and its test | rac1's and rac3's `tests/build` descriptions: every engine object byte-identical to `engine-1.0`'s; `tools/checks/game_names.py`; the resolver's test |
| M1 | rac1 moves `mods_disc_file` / `mods_files` onto `rac::content`. Engine side done: the module made rac1's in behaviour and words; rac1's side ready as `tests/build/rac1/m1-content.patch` (its `mods.cpp` at `39677a71`; plus `content` in its `RAC_GAME_MODULES` and `$<LINK_ONLY:rac::content>` for the target that compiles `mods.cpp`, the header reached by its place in the submodule as `platform.h` is). `asset_paths` later, with M8 | `tests/content` against rac1's own functions; **the acceptance path run** (`tools/checks/arena_acceptance.py tours`, 2026-12-10): rac1 `39677a71` with the patch, built on this engine (`8c0493d`) in a scratch tree, against the golden traces recorded on rac1's 0.x (main's behaviour): tours 08 (the Arena) and 07 byte-identical with their `[mods]` lines the baseline's; tour 08 again with a mod holding the disc's own `levels/level16/data.wad` (used: "disc file ... from ..."), a file of the wrong size (refused) and a texture: byte-identical; tour 00 with `RAC1_MODS=0` byte-identical. Then rac1's own gate when its thread applies the patch |
| M2 | SDK profiles. Engine side done: `sdk/profiles/rac1_mod.{h,cmake}` (rac1's, unchanged), `rac1_mod.baseline` (appendix A as a list) and `tools/checks/sdk_baseline.py`; rac1's `sdk/` forwards later, by its thread. The common `sdk/rac_mod.h` waits for the facades (section 10, item 1) | every entry of appendix A at its position (`sdk_baseline.py`, which fails on a renamed entry); the Arena's plugin built with the engine's profile byte-identical to the one built with rac1's `sdk/`; `tools/checks/arena_acceptance.py static` does both and checks the profile byte-identical to a game's `sdk/` (rac1 `main` and `39677a71`: identical; the installed Arena's plugin, `mods/night-arena/plugin`: 147,864 bytes either way); tour 08 when rac1 forwards |
| M3 | ABI 20: the typed services (rac1's plan 5.2) appended; the Arena moved to them. Done (2026-12-11, section 13.1): 30 services in `sdk/profiles/rac1_mod.h`, ABI 19's header frozen in `sdk/profiles/abi19/`; rac1's side as `tests/build/rac1/m3-typed.patch` (its `sdk/` and `mod_code.cpp`), the Arena's as `tests/build/rac1/m3-arena.patch` (`examples/night-arena/plugin/arena_plugin.c`) | `parity` both ways, 42 of 42 each: the Arena as released, built with ABI 19's header, on the ABI 20 game; the typed Arena on the ABI 20 game against the released one on the pinned engine: byte-identical traces and the same plugin lines |
| M4 | the level source and the cooker interface. Done on the engine's side: `tools/cook/level_source.py` (level.txt <-> a structured document: entries, blocks, comments kept, arguments as their text; a line it cannot rebuild kept whole), the form the editor stores; `rac/content/cook.h` (the `Cooker` interface a game's cooker implements, `inputs_stamp` / `files_stamp` (rac1's stamps bit for bit), `build_check` in rac1's words, the record's reading left to the game). rac1's composer and plugin builder behind `Cooker`: done (2026-12-11, section 13.2) as `tests/build/rac1/m4-cooker.patch` (on top of M3's) | the Arena's level.txt (rac1 `39677a71`, 214 lines) through JSON and back byte-identical, no line kept whole; `tests/cook/test_level_source.py`; `tests/content` `cook`: 50 random mods' stamps equal to rac1's own code's, the checks' words; **the installed Arena's real build records** (`assets/generated/mods/night-arena/build.json` `5cd7b796e6d9d76f`, `plugin/plugin.json` `21d5b412d55077e5`) equal to the engine's stamps of `mods/night-arena`; the Arena's build through the interface byte-identical to rac1's own setup's (98 files), and `parity` on that game |
| M5 | `rac-editor`. First form done: `tools/editor/level_model.py` (the level's entities on the level source: kinds and where their positions are from a schema, rac1's level.txt the first; move, edit a line, add, remove, save; an edit changes its own line only) and `tools/editor/rac_editor.py` (Tk: the level from above, select, drag, edit the line, save). The viewport's first form: `tools/editor/viewport.py` (a scene: the world's shapes and the markers; a PNG with Python alone; the same on the editor's canvas, RAC3's ground under the entities with `--iso`). Next: the game in edit mode drawing the level (section 7), the ties' extent, undo, the cook button through `Cooker` | `tests/editor/test_level_model.py` on a level of its own and on the Arena's level.txt (91 entities): saved with no edit byte-identical; each entity moved changes its own line only and moved back gives the same values; a line added and removed gives the file back; the Tk view driven by a script (a drag of one unit, save): the one line changed; `tests/editor/test_viewport.py` (the same pixels twice, every marker at its pixel in its colour, a move moves its marker and nothing far from it; with the disc, RAC3 level 1's 802 terrain chunks drawn and every tie and shrub placed); the Tk view on RAC3 level 1 with its ground, a drag: one moby's x changed; **a moved object seen in the game** (rac1, section 8.2: the Arena through `level.txt` and rac1's setup, Veldin through its gameplay file as a mod's disc file; `arena_acceptance.py editor`); RAC3's when it loads mods |
| M6 | the extractor on one original level (Veldin), re-cooked unchanged. First part done: its gameplay file (section 8.1, rac1's document with its mobys, ties and shrubs; section 8.2, a moby moved, a moby added, a tie and a shrub moved, each seen in the game; a tie's collision moved with it, `data.wad` written, Ratchet standing on it; a moby removed, its links and groups renamed; a tie and a shrub added; a tie added with its collision, the collision block moved to the asset data's end within the level's memory room; the PAL file written too). Next: all 19 levels | the gameplay file through the document byte-identical (19 of 19 levels), packed byte-identical to rac1's own encoder's; then the whole level's build byte-identical to the disc's |
| M4b | the asset converters (L2). First form done: `tools/cook/textures.py` (MRPT <-> PNG), `models.py` (glTF <-> OBJ), `png.py`. The converters as `Cooker`s: `rac/content/cook_tools.{h,cpp}` (`ToolCooker("textures"|"models", <tools dir>)`) runs `tools/cook/rac_cook.py <step> <mod> <build>` through `rac::platform::run_quiet` and writes its own record, `<build>/<step>.json` (`{"cooker", "version", "inputs"}`), which `check()` reads through `build_check()`: a mod's `textures/<name>/` (a folder `textures.py export` made) cooks to `textures/<name>.mrpt` (`<name>` a path: the one the game looks the table up by, as `mrp/world/level1/textures_tie`), its `models/**.gltf\|*.glb` to `models/<name>.obj`; a game's own step by its name (`rac3-gameplay`), the request's `data_root` its last argument. No game calls it yet (rac1's setup after M1/M3, rac3's after M8). Next: rigs, sounds, the games' model formats out to glTF | every MRPT file of both games' generated assets through PNG and back byte-identical (rac3 341 files, rac1 94: 35,742 textures); `tests/cook/test_assets.py` (an edited PNG's texture takes the edit and nothing else changes; 256 colours and the size enforced; an OBJ through glTF with the same triangles; a turned and a mirrored glTF node to the expected triangles); the Arena's 24 OBJ models through glTF and back (positions exact, UVs within 5e-7, materials the same); three of them imported by Blender (the same triangle counts) and Blender's own export of them brought back to OBJ with the same triangles and winding; `tests/content` `cook_tools` (an exported MRPT cooked back byte-identical, a glTF to its OBJ, the records checked: a changed source, a damaged record, another version, a refused file leaving no record, a missing tools folder) |
| M7 | the WebAssembly host (the same tables), the Arena compiled to wasm. Done on the engine's side: `rac::script` (opt-in, on the game's `m3`), `sdk/wasm` (150 of ABI 20's 158 services and every callback, from the mod's unchanged source; section 5), a budget per call; rac1's loader as `tests/build/rac1/m14-wasm.patch`. Next: RAC1 takes the patch; the paths' search as a service of the engine's (section 5, what it costs) | `tests/script`: a mod in C compiled to wasm32 run by a stand-in game for 120 frames twice, the same log; its services reach the game; a pointer past its memory, a string with no end, its own trap, a missing export, a wrong argument count, an export taking or giving an i64 all refused with the game going on (a mutation that lets an unterminated string through fails it); an import nobody gives refused at load; no game's engine objects change. `bridge`: every service called by a mod, what the game got compared with what the mod passed and back (also with NULLs); every callback; spawns inside spawns while the memory moves; bad pointers, left-out and missing services stop the mod alone; the C library's texts, numbers and maths equal to the machine's, in both rounding modes; a generated binding with one number changed fails it. `arena_acceptance.py wasm`: the Arena's 39 test modes, native against wasm, byte-identical on the same game; a mod that traps, passes a bad pointer, calls a left-out service or never ends is stopped alone, the trace the same as without its fault |
| M8 | rac3 takes `rac::content` (its first mods: textures, disc files). Engine side done: `rac/content/sector_overlay.{h,cpp}` (`SectorOverlay`: a mod build's `sectors/<first sector>.bin` copied over the disc's read, built once, `apply()` const for any thread; in place only, an overlap with an earlier mod refused and logged; each patch taken only when its `.orig` stamp, FNV-1a 64 of the sectors it replaces, matches the player's disc: a patch made from another disc, another region's, is refused), `RAC_GAME_OPT_IN` (a game on all the modules that takes opt-in ones too), the cook step `rac3-gameplay` (`tools/cook/rac_cook.py`: a mod's `gameplay/*.json` to its level's sectors; to `ToolCooker` a `ToolStep{"rac3-gameplay", "gameplay", 1}`, its inputs the mod's `gameplay/`). rac3's side ready as `tests/build/rac3/m8-content.patch` (on `native/1.0` `56bb808`; applies to `wip/a4` too): `runtime/kernel/mods.{h,cpp}` (the builds in `assets/generated/mods/<mod>/` by name, `RAC3_MODS=0` none, `RAC3_MODS_DIR`), `disc_read` through the overlay (`disc_read_image`: the image alone, which the patches are checked against), the world's and the mobys' texture tables through `ContentFs` (`textures/mrp/...`), `set(RAC_GAME_OPT_IN content)`. It needs an engine with `content` (this branch). **RAC3's side complete (2026-12-11)**: `tests/build/rac3/m8-rac3.patch`, one patch on rac3 `wip/a5-forms` `acdd3f4` with the engine at `integ/rac3-m8` (the A5 groups and `content`): the M8 patch above, plus `rac3-modcook` (`src/setup/mod_cook.cpp`: each `mods/<mod>/` cooked by `ToolCooker`'s `textures` and `rac3-gameplay` steps into `assets/generated/mods/<mod>/`, a usable build not cooked again, a step's part emptied before it runs, a build whose mod folder is gone removed), `./setup.sh --mods` (and a full setup's last step), rac3 `docs/mods.md` (the player's guide), `/mods/` ignored. Proved in a scratch tree on the iGPU: a mod raising six of level 1's mobys by 3 units, cooked by `./setup.sh --mods` (a second run: up to date), the reference pad script to frame 3500 (level 1): the six mobys at their edited places in EE RAM and not at the disc's (with `RAC3_MODS=0`: the disc's, not the edited); with an empty mods folder RAM and the picture byte-identical to `RAC3_MODS=0` | `tests/content` (`sector_overlay`: patches' order, refusals, reads across their edges); `tests/content/test_m8.py` with the disc: a level with a moby moved, cooked by `ToolCooker`, read through the overlay unpacks to the edited file (one byte changed; another level and no mod give the disc's); a wrong `.orig` stamp is refused and the disc's read; the source edited makes the build old (`check`); a file larger unpacked than the disc's refused unless asked for; a texture table exported, cooked and looked up as the patch does is the mod's, byte-identical; the patched units (`mods.cpp`, `disc.cpp`, both renderers) compiled in a copy of `native/1.0` against this engine without a warning of theirs. Then rac3's gate (vanilla unchanged: with no mod built nothing is looked up) and an edited level seen in the game |
| M9 | RAC3's level source (section 8.1): its gameplay file as a document and back, the editor on it. First form done: `tools/cook/rac3_gameplay.py`, `tools/editor/gameplay_model.py`. Next: rac2's, the registry's ids, the cooker through `Cooker` after M8 | every level of the disc byte-identical through the document (51 of 51) and through the stored WAD LZ stream and the packed one; moves change their own bytes only (`tests/editor/test_gameplay_model.py` on levels 1 and 28; the Tk editor driven on level 1); `tests/cook/test_rac3_gameplay.py`; then an edited level seen in RAC3 |
| K1-K4 | the look (lights, materials, emissive surfaces, the sky) as mod layers and in the editor, Graphics: Enhanced only: `docs/editor.md`, "The look" (Daino's ask, 2026-12-11; after M8 and E2) | there |
| later | the shim of section 3 when rac1 reaches its stage 10; cross-game assets (section 8, level 1); the SDK's part of online (section 9) with `rac::net` | as each designs |

## 12. Decisions (2026-12-10)

Taken on 2026-12-10 under the user's rules (no regression from rac1's SDK; full autonomy on the engine's branches), each easy
to revisit before its step lands:

1. **The raw memory after rac1's stage 10: the legacy view** (section 3), as the no-regression rule asks. rac1's native plan
   (`rac1-scratch/native/DESIGN.md` 5.2, decision 4: a clean break) is to follow it: raw-address plugins such as the Arena keep
   working. rac1's typed services come as ABI 20, an addition.
2. **Scripting: native C plus WebAssembly** behind the same tables (section 5); Lua not planned.
3. **The editor: a separate program driving the game** in an edit mode (section 7).
4. **The collection: a launcher over per-game programs first** (section 8); one program only if behaviour across games is
   wanted inside one session.
5. **Online: [online.md](online.md)** owns it; section 9 here maps its contract items onto mods and the SDK.

## 13. SDK parity with rac1's first SDK (2026-12-10)

The rule (section 1): what rac1's mod system allowed at ABI 19 must still be allowed, the same, on the engine. This section
lists every feature of that system and how far the engine's path is proven to carry it. rac1 `main` (`cb99b233`, the
released SDK) was read only, from its git objects; nothing of its worktrees was built or written.

**main against the game the engine is checked on.** Every engine-side proof runs on rac1 `39677a71` (`native/1.0`, 261
commits past main). Between the two: `sdk/`, `docs/mods.md`, `docs/sdk.md` and `docs/custom-levels.md` are identical; of the
mod system's code only three files changed, none dropping a feature: `runtime/kernel/mods.cpp` and `src/setup/level_compose.cpp`
find the generated and disc folders through `io::asset_path` / `disc_files_dir()` instead of a fixed `assets/`, and
`advanced.cpp` / `mod_code.cpp` moved the plugins' and level mods' save items into `save_system`'s item list (written the
same way, `level_slots_pc_items`, `mod_code_pc_items`) and flush the game's state objects before a plugin reads memory and
journal it after a plugin writes. Every test switch (`RAC1_MODS`, `RAC1_MOD_CODE`, `RAC1_MODS_DIR`, `RAC1_MODS_FILE`,
`RAC1_TEX_DUMP`, `RAC1_MOD_TEST`) and `prebuilt/` exist in both. So proofs on `39677a71` speak for main's features.

**How each is proven**, three tiers, named as they are:

- **(a) run, the same:** the feature runs on the engine and its behaviour trace is byte-identical (against main's golden
  traces in `tours`; against the same game built with the engine it pins in `parity`).
- **(b) layout:** the entry is at its place in the engine's profile (`sdk_baseline.py`) and a plugin built with it is
  byte-identical; not run.
- **(c) rac1's own code:** the feature is rac1's code running on top of the engine, unchanged by it, and shown not broken by
  the runs above. It is not the engine's yet: it moves behind the engine's interfaces in the step named.

**The parity layer** (`tools/checks/arena_acceptance.py parity`) closes the gap between (b) and (a). The same rac1 source
(`39677a71` + M1 + `setup-mods-dir.patch`) built twice: with the engine it pins (`433a3094`) and with this branch's. The
Arena's plugin and `tools/checks/sdk_probe` (a code mod calling, harmlessly, each of the 39 services and 6 callbacks the
Arena does not use, logging each result) are built once with the engine's profile (`sdk/profiles`) and given to both games
as `prebuilt/`: the only difference between the two runs of a mode is the engine. Then every Arena test mode (39: the hub,
the lava, the towers, the bombs, the rails, the course, the escape, the mines, the texts, the 20 challenges with an enemy
taken away every 1.5 s, ...) and the probe on Veldin, each trace compared byte for byte and every plugin log line compared.
**Run on 2026-12-11** (rac1 `39677a71` + M1 + the setup patch; reference engine `433a3094`, this branch at the commit that
adds the layer; scratch trees, private assets): **42 of 42 passed.** Both games took the two prebuilt plugins byte for byte;
the 39 Arena modes (4,200 frames each, about 2,700 of play: the challenges reach their second wave with enemies killed,
the escape and the course their second phase, "Pioggia di fuoco" 12 bombs landed) and the probe on Veldin gave
byte-identical traces and the same plugin lines (the probe's 81 in each Arena run). An earlier form of the probe set a
checkpoint at the origin in the Arena's session and made Ratchet respawn there, which stopped the game on both engines
alike: the probe now sets the current checkpoint again as it is, and the layer reports a stopped game (`NOTE`) and
compares the cut trace byte for byte.

| feature (rac1 main, `docs/mods.md` / `docs/sdk.md`) | who does it on the engine | proof | tier |
|---|---|---|---|
| the mods folder, `.`/`_` skipped | `rac::content` (M1) | `tours`: tours 07/08 `[mods]` lines main's | (a) |
| `mod.json`: name, author, version, description, priority, `kind: "level"` | rac1 `mods.cpp`, lookups through `rac::content` | `tours`, `parity` (the probe's own manifest read and listed) | (a) |
| load order, conflicts | `rac::content` (M1) | `tests/content` against rac1's own functions; `tours` | (a) |
| on / off / on-code, `mods.txt`, Options > Mods, "Mods on: N" | rac1 `mods_menu.cpp` | the runs above (`RAC1_MODS`, `RAC1_MOD_CODE`); the menu itself not run | (c), M3 era |
| disc files (same size, per region) | `rac::content` (M1); the editor's cook writes them (sections 8.1, 8.2) | `tours`: the disc's own `data.wad` as a mod's used, a wrong size refused; `editor`/`levels`: 19 levels' cooked files read | (a) |
| textures by hash, `RAC1_TEX_DUMP` | rac1 `texture_mods.cpp`, files through `rac::content` | `tours` (a texture mod present: trace the same); the dump not run | (a) lookup, (c) dump |
| level mods: `level/level.txt` composed by the setup | rac1 `level_compose.cpp`; its stamps are the engine's `Cooker` stamps bit for bit (M4) | `tours` 07/08; `editor` (an edited Arena composed and played); `parity` | (c), M4 |
| level.txt's line kinds (about 40 in main's reference) | the editor reads and writes all of them (`level_source.py`: no line kept whole; `level_model.py`: positions of moby, object, hero, ship, checkpoint, entry, trigger, rail, path) | the Arena's level.txt byte-identical through both; the rest edited as text | (a) as data |
| sessions, sections, game worlds, hero modes, bosses, rails, base levels, imports (the open engine) | rac1's code | the Arena uses each: `parity` runs them (`arena_fuga`: the escape, Batalia's rail, Umbris's boss; `arena_go`: a world section; `arena_rail`, `arena_course`) | (c) behaviour, (a) through the SDK |
| the asset pool (`data/pool`) | rac1 `pool.cpp` | used by the Arena's imports in the runs above | (c) |
| code: plugins built from source by the setup | rac1 `mod_plugins.cpp` with `RAC1_SDK` | `static`: the Arena built with the engine's profile byte-identical | (b) build, (c) builder |
| code: `prebuilt/` | rac1 `mod_plugins.cpp` | `parity`: both plugins given as prebuilt, taken as they are | (a) |
| ABI 19 services, 128 | the profile (M2); rac1 `mod_code.cpp` gives the table | `sdk_baseline.py` every entry at its place; `parity`: 89 called by the Arena's modes, the other 39 by the probe | (a) |
| ABI 19 callbacks, 19 | the same | `parity`: 13 set by the Arena, the other 6 by the probe (`camera` counted; `object_update`, `trigger`, `session_save`, `session_load`, `shutdown` set: called where the level has their event) | (a) set and called where the run reaches them |
| the raw memory (`ram`, `sw`..., `ov`, `ee_alloc`) | the same; after rac1's stage 10 the legacy view (section 3) | the Arena's 134 raw reads and 41 writes in every mode, `parity` | (a) today |
| saves: a plugin's bytes in `save<N>.pc` | rac1 `save_system` (card form: `save<N>.pc` as main) | not run here: no mode saves and loads; main's saves read by `39677a71` is rac1's thread's gate | (c), open |
| bundled mods (`bundled-mods/`, `.bundled-mod`) | rac1 `tools/bundled_mods.py` | not run here (the Arena is installed from `examples/` in the test tree) | (c) |
| headless vanilla unless `RAC1_MODS=1` | rac1 | `tours`: tour 00 with `RAC1_MODS=0` byte-identical | (a) |
| WebAssembly plugins (not in main) | `rac::script`, `sdk/wasm` (M7) | 150 of ABI 20's 158 services; the other 8 (raw memory, files) left out by design | new, not a regression |

**Daino's Arena through the new path.** In `parity`'s engine run the Arena is the engine's from end to end as far as the
engine reaches today: its plugin built with the engine's profile (`sdk/profiles`), found and loaded through `rac::content`
(M1), on rac1 built with this branch's engine; every one of its 39 test modes plays the same as on the engine rac1 pins.
What it still lacks to be the engine's mod entirely, none of it a regression (each runs, as rac1's code):

| missing | why it matters | step |
|---|---|---|
| typed services | the Arena read the game's memory at fixed places (134 reads, 41 writes; through `ov()` the text list, the item table): it would break on a game whose memory is laid out otherwise, and on rac1 after its stage 10 without the legacy view | done: M3, section 13.1 (3 reads left, in one debug log line) |
| its level composed and its plugin built through the engine | `level.txt` to the level's files is rac1's composer (4,088 lines), the plugin rac1's builder | done: M4, section 13.2 (both behind `Cooker`; the composer's own code stays rac1's: it is rac1's formats) |
| wasm | the Arena as a portable plugin: its typed source, unchanged, compiled to wasm | done: M7, its 39 test modes byte-identical to the native plugin's (section 5) |
| another game | its levels are RAC1's (Kalebo III as base, Quartu, Batalia, Rilgar, Umbris as worlds) | cross-game assets (section 8, level 1) |
| the editor drawing it in the game | the editor shows its collision from above; editing inside the running game is section 7's edit mode | planned: `docs/editor.md`, "The in-game edit mode" (E1 to E6) |

**What is left, and where:**

1. The menu, the bundled mods, the texture dump and the saves run as rac1's code: proven only not broken. They move behind
   `rac::content` and `Cooker` in rac1's thread's steps (M1 applied, then M4's composer and plugin builder behind `Cooker`).
2. A save made on main loaded by `39677a71` with mods on: rac1's gate, not this branch's.
3. The probe calls services with harmless arguments (a missing name, handle 0): it proves the same answers on both
   engines, not every path inside each service. The Arena's modes carry the real paths of the 89 it uses.
4. The editor positions 9 line kinds; `death_height` and `offset` are edited as text (no position on the map yet).

### 13.1 M3: the typed services (ABI 20, 2026-12-11)

The Arena read and wrote rac1's memory at fixed places: 134 reads and 41 writes (`ram()`, `lw`/`lh`/`lb`/`lf`,
`sw`/`sb`/`swf`, `ov()` for the text list and the item table). ABI 20 appends 30 services after `music_track_now`, so a
plugin of ABI 19 sees its table unchanged (`sdk_baseline.py`: 131 api and 21 mod entries, every one of ABI 19 at its
place). Each service does what the raw access did and nothing more: the same words read, the same writes through the
journaled `api_sw`/`api_sb`/`api_swf` in the same order (a position set per axis, `RAC1_AXIS_X|Y|Z`, so a plugin that
set one axis still writes one word), a read of an address outside memory 0 as before.

| group | services | rac1's memory behind it |
|---|---|---|
| mobys | `moby_pos`, `moby_set_pos(m, p, axes)`, `moby_yaw`, `moby_set_yaw`, `moby_state` / `moby_set_state`, `moby_flags` (`RAC1_MOBY_HIDDEN`), `moby_class`, `moby_uid`, `moby_has_pvars`, `moby_pvar`, `moby_pvarf`, `moby_set_pvar`, `moby_set_pvarf` | the moby's fields (+0x10 position, +0x20 state, +0x34 flags, +0x48 yaw, +0x78 pvars, +0xa6 class, +0xb2 uid) |
| hero | `hero_state`, `hero_item`, `hero_set_health` | the hero's state word, the item held, the health |
| items | `item_owned`, `item_set_owned`, `item_gold`, `item_text_id(item, gold)` | the owned and gold tables, the item table's text ids |
| texts | `game_language`, `text_count`, `text_at`, `text_find` | the language word, the level's text list (through `ov()`) |
| level | `level_current`, `grind_rail_count` / `grind_rail`, `level_path_count` / `level_path` | the level number, the grind rails and the paths of the level's data |

`RAC1_MOD_DECLARE_ABI_MIN(n)` lets a plugin built with the new header say the oldest ABI it runs on: the game refuses
a plugin whose ABI is above its own, so the typed Arena declares 19, checks `RAC1_API_HAS(api, level_path)` once, and
keeps its raw code as the fallback on an ABI 19 game (the released one). The Arena keeps 3 raw reads, in one debug log
line (`+0x74`, the whole `+0x34` word, `+0x38`): they print, they decide nothing.

**Proof** (rac1 `39677a71` + M1 + the setup patch + `m3-typed.patch`, built with this branch; the reference the same
rac1 without M3 on its pinned engine `433a3094`; Daino's latest Arena, the release's, 5,223 lines; each game's own
setup composing the level, the plugins given prebuilt):

- the Arena as released, built with ABI 19's frozen header (`sdk/profiles/abi19`), on the ABI 20 game: **42 of 42**,
  byte-identical traces and the same plugin lines: nothing a plugin of ABI 19 sees changed;
- the typed Arena on the ABI 20 game against the released Arena on the reference: **42 of 42**: the 39 modes, the
  probe on Veldin and in each Arena run, byte-identical traces, the same plugin lines.

The probe printed the game's ABI number, which differs by design between the two games; it now says whether the ABI is
19 or later.

### 13.2 M4: rac1's composer and plugin builder behind `Cooker` (2026-12-11)

`tests/build/rac1/m4-cooker.patch` (applies after `m3-typed.patch`):

- `src/setup/mod_cookers.{h,cpp}`: `level_cooker()` ("level", version `kLevelComposerVersion`, inputs `mod.json` and
  `level/`, outputs `data.wad` and `gameplay.bin`) and `plugin_cooker()` ("plugin", version `RAC1_MOD_ABI`, inputs
  `plugin/`, output the library), each a `rac::content::Cooker` whose `cook` runs rac1's own composer or builder;
- `compose_level_mod` and `build_mod_plugin`, the setup's entries (`--level-mods`, `--level-mod`, `--mod-plugin(s)`),
  check the build and call the cooker; the composing and the building themselves are `compose_level_build` and
  `build_plugin_now`, rac1's code as it was;
- `mods_level_inputs_stamp`, `mods_plugin_inputs_stamp`, `mods_level_build_check` and `mods_plugin_build_check` are
  the engine's `inputs_stamp` and `build_check` (the game's own copy of the stamp code goes); the records' JSON is
  still read by rac1 (`build_record`), as `cook.h` leaves it to the game;
- `rac1_setup` links `$<LINK_ONLY:rac::content>`.

**Proof**: the Arena and the probe through the cookers into private assets: the first setup composes and builds, the
second says "up to date" for each, a touched `level.txt` composes again; then the whole build (98 files: `data.wad`,
`gameplay.bin`, the host meshes, the MRP world, `build.json`, `plugin.json`, ...; the logs left out) byte-identical to
the one rac1's own setup made in the M3 run. Then `parity` on this game (the typed Arena against the released one on the reference): **42 of 42**.

## Appendix A: rac1's SDK at ABI 19, the baseline

From `sdk/rac1_mod.h` at rac1 `native/1.0` `39677a71` (`main` `cb99b233` has the same file). Section 3's rule keeps every entry
below, at its position, in rac1's profile; M2's proof checks them one by one. What each does: rac1's `docs/sdk.md`.

| # | ABI | services of `rac1_api`, in table order |
|---|---|---|
| 1..30 | 1 | `log`, `mod_path`, `ov`, `sw`, `sh`, `sb`, `swf`, `ee_alloc`, `replaying`, `moby_by_uid`, `moby_spawn`, `moby_remove`, `moby_moved`, `moby_link`, `moby_set_link`, `collide_line`, `hero`, `hero_place`, `bolts`, `bolts_add`, `health`, `sound`, `music`, `smoke`, `hud_text`, `camera_position`, `pad_held`, `pad_pressed`, `random`, `call_port` |
| 31..58 | 2 | `class_define`, `class_find`, `object_spawn`, `object_remove`, `object_moby`, `object_of_moby`, `object_class`, `object_state`, `object_param`, `object_named`, `object_place`, `object_show`, `object_solid`, `object_count`, `object_at`, `collide_ray`, `objects_near`, `mobys_near`, `hero_damage`, `hit_send`, `hit_take`, `sfx_find`, `sfx_play`, `sfx_stop`, `sfx_active`, `trigger_find`, `trigger_inside`, `frame_count` |
| 59..61 | 3 | `base_spawn`, `base_moby`, `base_free` |
| 62..68 | 4 | `vendor_open`, `input_hold`, `hud_rect`, `hud_text_ex`, `hud_text_width`, `base_hunt`, `light_add` |
| 69..74 | 5 | `base_option`, `base_handle`, `weapons_owned`, `weapon_equip`, `weapon_allow`, `ammo_fill` |
| 75..78 | 6 | `import_class`, `import_spawn`, `import_load`, `import_release` |
| 79..94 | 11 (in ABI 7's room) | `rail_find`, `hero_rail`, `rail_point`, `rail_enable`, `hero_rail_attach`, `rail_speed`, `item_visit`, `fade`, `camera_set`, `camera_release`, `hazard_add`, `hazard_set`, `object_follow_path`, `object_path_at`, `rail_info`, `fade_active` |
| 95..100 | 8 | `path_find`, `path_create`, `object_bind_path`, `object_bind`, `group_create`, `object_slots` |
| 101..105 | 9 | `session_on`, `checkpoint_set`, `checkpoint_at`, `checkpoint_get`, `respawn_policy` |
| 106..111 | 10 | `section_load`, `section_ready`, `section_enter`, `section_unload`, `section_current`, `section_policy` |
| 112..115 | 12 | `hero_build`, `hero_build_now`, `hero_mode`, `hero_mode_now` |
| 116..117 | 13 | `boss_set`, `boss_beaten` |
| 118..118 | 14 | `hud_width` |
| 119..120 | 15 | `game_save`, `game_saving` |
| 121..124 | 16 | `board_rule`, `board_return`, `board_fall`, `board_touching` |
| 125..125 | 17 | `section_reset` |
| 126..126 | 18 | `hero_energy` |
| 127..128 | 19 | `music_track`, `music_track_now` |

Callbacks of `rac1_mod`, in table order (19): `level_start`, `level_end`, `frame`, `hud`, `camera`, `object_update`, `new_game`, `save`, `load`, `test`, `shutdown`, `trigger`, `respawn`, `session_save`, `session_load`, `section_leave`, `section_enter`, `rail`, `boss`.

Data members besides the tables: `rac1_api`'s `abi`, `size`, `ram` (no size of the memory: the inline reads `rac1_lw` .. `rac1_lwf` copy from `ram + addr` unchecked); `rac1_mod`'s `size`, `user`.
