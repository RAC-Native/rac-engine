# What a game drops for the engine's copy

The same code in two games is one file here, and the games drop theirs. A row is done in a game when its own file is gone (looked at on
2026-12-17: RAC1 `dev`, RAC2 `wip/native-world`, RAC3 `wip/shared-code`, Deadlocked `native/engine`; RAC2 again on 2026-12-22, its `dev`).

| the game's files | here | RAC1 | RAC2 | RAC3 | Deadlocked |
|---|---|---|---|---|---|
| the levels' generated code | `tools/codegen/fold_levels.py`, `fold_images.py` ([codegen.md](codegen.md)) | - | taken | taken | taken |
| `tools/codegen/` vu2cpp, vu2cpp_fast, vu_timing, r5900dis, gen_common | `tools/codegen` | dropped ([below](#rac1-the-vu-generators)) | dropped | dropped | dropped |
| `tools/codegen/` mips2cpp, regflow | `tools/codegen` | - | an older one, for its hand ports only | dropped | dropped |
| `runtime/` the EE's and the VUs' interpreters, the ports' building blocks, XGKICK, UNPACK, the SIF, the GS's registers | ps2 groups `ee_interp vu_interp xgkick vif_unpack sif gs_state=rac3` | dropped | dropped ([below](#rac2-what-was-left-of-the-ps2s-hardware)) | dropped | dropped |
| `tools/codegen/` vu_micro, gen_world_vu, gen_mkall | `vu_micro.py`, `vu_sets.py`, `mkall_units.py` | its own | - | dropped | dropped |
| `tools/setup*.py`, `win_dlls.py`, `tools/windows/toolchain.ps1` | `tools/rac_setup` ([setup.md](setup.md)) | to take | to take | to take | taken |
| `tools/xmatch/xmatch.py` | `tools/codegen/xmatch.py` | - | dropped | dropped | to take |
| `src/game/dispatch`, `dispatch_observe.h`, `port_stubs.h`, `lib/orig_regs.h` | ps2 group `dispatch` ([a5.md](a5.md)) | its own | - | dropped | dropped |
| `src/game/loader/loader.cpp` | ps2 group `boot_loader` | - | - | dropped | dropped |
| `src/game/lib/ee_regs.h`, `common.h` but for `GP` | `rac/ps2/ee_regs.h`, `ee_common.h` | its own | - | dropped | dropped |
| `src/game/lib/libmc.cpp`, `libpad.cpp` | ps2 groups `memcard`, `padlib` | its own | - | dropped | dropped |
| `src/mrp/` world_mrp, mrp_world_check, world_assets | ps2 group `world` | - | - | dropped | dropped |
| `src/formats/` wad_lz, mrp_textures, level_core, world_mrp | module `formats` (world_mrp is `world_asset`; the game keeps `read_level_core`, its disc's layout, as Deadlocked's) | its own | dropped but `mrp_textures` (another layout of the file) | dropped | dropped |
| the disc's ISO 9660 tree, SYSTEM.CNF | `rac/io/iso9660.h` ([native-engine.md](native-engine.md), N8) | `src/setup/iso_extract.cpp`'s, to drop | dropped (2026-12-22: `formats/iso9660.h` gives RAC2's names to the engine's) | its setup's Python only | `runtime/kernel/disc.cpp`'s boot file, to drop |
| `src/host/host_input` | module `input` ([a5.md](a5.md), "The host's controls") | dropped | `controls`, not taken | dropped | - |
| the collision queries (segment, sphere, capsule, mobys in a sphere, the hero's mesh) | module `collision` ([shared-collision.md](shared-collision.md)) | its hand port to drop | dropped | taken | the recompiled ones to drop |
| the poses of the mobys' joints | module `anim` ([shared-anim.md](shared-anim.md)) | `ovl/moby_joints` pose, to drop | dropped (2026-12-22) | taken | the recompiled one to drop |
| the mobys in the grid, groups and sets; a moby's matrix and place | module `moby` ([shared-moby.md](shared-moby.md)) | in `ovl/ovl_24_25`, `moby_classes`, `weapon_fx`, to drop | dropped (its hand ports, `place`, `place_kept`, `grid_move`, are the engine's; the others were never ported: its generated code) | taken in the levels, but for `retire_children` | the recompiled ones to drop |
| the vector maths (vectors, matrices, quaternions, angles, copies), random numbers, curves, springs, seeks | module `math` ([shared-math.md](shared-math.md)) | `math/vecmath`, part of `lib/libvu0`, to drop | `math/vecmath.cpp` dropped (2026-12-22: `vecmath.h` gives RAC2's names to the engine's); `vu0_helpers` stays (it keeps the VU0's state) | taken in the levels (`fold_math.py`) and the front end (its `boot_math.py`) | the recompiled ones to drop |
| the scalable face, the PlayStation buttons and their filter | module `glyphs` ([glyphs.md](glyphs.md)) | `icons/playstation`, the filter, to drop (its face is Oozla) | the same | `fonts/`, `icons/`, `src/host/ui_assets.h`, to drop | taken (pull request open) |
| repeated files of the levels | `rac::content` asset pack ([modding.md](modding.md)), the setups' tool `rac-pack` | to take | to take | being taken | to take |

How a game takes a row: the engine's file in, its own out, in one commit that changes nothing else; then the game's own check (byte for
byte on its tours where it has them). The generators' folder must be in what `generate_all.py` takes its fingerprint of.

## RAC2: what was left of the PS2's hardware

RAC2 kept its own copies because its VUs count cycles: an instruction waits for the lanes it reads, and Q and the flags land by that
count. That is now a variant here (2026-12-17). In its `CMakeLists.txt`:

```cmake
set(RAC_GAME_PS2_GROUPS ee_memory ee_interp vu_interp xgkick vif_unpack sif gs_state=rac3)
set(RAC_KNOB_EE_INTERP 1)
set(RAC_KNOB_VU_INTERP 1)
set(RAC_KNOB_VU_FMAC_STALLS 1)  # (the cycle count: rac/ps2/vu_stall.h)
set(RAC_KNOB_VU_SSE2NEON 1)     # (ARM: its ports use more of SSE2 than the engine's twins have)
set(RAC_KNOB_SIF_FULL 2)        # (an IOP server the host has none of answers zeros)
```

Ten headers become one include each, `ee/ee_interpreter vu/vu_interpreter vu/vu_stall vu/vu_native vu/vu_native_fast vu/vu_xgkick
vu/vif_unpack sif/sif_rpc iop/iop_ram gs/gs_state` (`#include <rac/ps2/<name>.h>`), and the seven `.cpp` beside them go, 3,300 lines.
`vu/vu_prof.h` stays: its cycle counter is not here.

And one line after the `add_subdirectory(engine)` block, or `rac::gs_gpu`, `rac2_render` and `rac2_native_world` stop at `RAC_PS2_NS is not
set` (the renderer's hook, `rac_gs_gpu_mrp.h`, includes `tie_mrp.h`, which is made of `vun::`):

```cmake
target_link_libraries(rac_gs_gpu PUBLIC rac::ps2)
```

The generators: `vu2cpp.py`, `vu2cpp_fast.py`, `r5900dis.py` go; `gen_vu.py` puts `engine/tools/codegen` on its path and sets
`vu2cpp.CYCLES = True` before it makes anything; `recomp.py` imports the same two (for an
OPMSUB into vf0 its output has `macw(...)` where it had `const uint32_t r1 = macw(...)`, `r1` read by nobody).

`src/formats/wad_lz` goes, and of `level_core` all but `read_level_core` (it fills `index`, `gs_ram`, `data` and calls
`parse_level_core`): the engine keeps a palette as stored, so its users read it with `palette_colour`. `runtime/mrp/world_assets.h` declares
`rac2::formats::Texture` ahead, now `rac::formats::Texture`, and its sizes have 32 bits: `texture_assets.cpp` casts what it gives `std::max`
to int, as `gs_core.cpp` does. `mrp_textures` is another layout of
the same file: the setup would have to make the files again.

How it was checked: `tests/ps2_rac2`, 40,000 random VU programs and as many EE ones, the same at every step as RAC2's own sources
(`-DRAC2_SOURCES=<its tree>`), with gcc; the recorded results with gcc and clang. In a copy of RAC2, the units of `runtime/` that use these
(the VUs' runs, the replica, the sound's server, the tie port) compile to the same machine code before and after; `rc_oracle.cpp` differs, the
interpreter's class having one member more. So do 11 generated VU programs and six hand
ports, because `fin` takes its mask as a value here (`fin_m`) and as a template's argument there: with RAC2's form put back, the six ports
and the one program tried are the same again. Every unit of the copy compiles, but for five that need shaders the copy had not built. The 21
files `gen_vu.py` makes from its captured programs: byte for byte. The levels of two of its discs (54) and their 27,623 textures: the same. The game was not run.

## RAC1: the VU generators

Done on its `dev` (rac1 pull request 218, `64496456`, 2026-12-17): `vu2cpp.py`, `vu2cpp_fast.py`, `r5900dis.py` and `gen_common.py` went,
with `host_input.cpp`; `vu_micro.py` (its ELF) stays. Its `tools/codegen/engine_tools.py` imports the engine's. Of its 22 generated files
20 are the same from both discs. `moby_vu1.cpp` and its fast form gain one line each, at the near plane's clipper: an instruction there
waits two cycles for its operand, and without the wait a vertex cut at the near plane takes the perspective division of the vertex
before it (`vu_timing.py`; RAC3's and Deadlocked's have it). It runs only in RAC1's faithful renderer and its setup's model export: 208
pictures on six levels and the 3,413 exported files came out the same with and without it.

## The files that stay, as they become

These ran in folders apart, beside the games' own (2026-12-16; [codegen.md](codegen.md)). `HERE` is the game's `tools/codegen`.

`gen_world_vu.py`: its tables as they are, and after them (`includes` is RAC3's; Deadlocked has none, and `tail=VU1_TAIL`):

```python
sys.path[:0] = [HERE, os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]
import vu_sets

W = vu_sets.Sets(HERE, 'rac3', 'RAC3_', SETS, VU0_SETS, WHAT, includes='#include <runtime/vu/vu_bubble.h>\n')
files, vu0_set = W.files, W.vu0_set

if __name__ == '__main__':
    W.main()
```

`gen_mkall.py` in RAC3 (in Deadlocked the same without `Levels`: `setup(HERE)`, `main(HERE)`):

```python
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]
import level_unit  # noqa: E402
import mkall_units  # noqa: E402


class Levels:
    """The levels and the front end read back, made from level 1's unit and the boot module's (level_unit.py)."""

    @staticmethod
    def names():
        return ['level%d' % n for n in level_unit.LEVELS] + ['front2']

    @staticmethod
    def load(name):
        return level_unit.spec_front2() if name == 'front2' else level_unit.spec(int(name[5:])) if name.startswith('level') else None

    @staticmethod
    def files_of(name):
        return [level_unit.FRONT2] if name == 'front2' else ['src/game/level/%s.cpp' % name] if name.startswith('level') else None

    @staticmethod
    def skeleton(name, run, gen):
        front = name == 'front2'
        return (level_unit.SKELETON_FRONT2 if front else level_unit.SKELETON) % {'n': 0 if front else int(name[5:]), 'entry': int(run['callbacks'][0], 16), 'gen': gen}


mkall_units.setup(HERE, Levels)
units, files_of, load = mkall_units.units, mkall_units.files_of, mkall_units.load

if __name__ == '__main__':
    mkall_units.main(HERE, Levels)
```

`tools/xmatch/xmatch.py` in Deadlocked (RAC2 and RAC3 keep their `load_rac2` / `load_rac3` and their known pairs as `spot` and `spot_data`):

```python
class Side(xmatch.GameSide):
    name, root = 'Deadlocked', ROOT

    def load(self, args):
        lvl, main = image.image('level1'), image.image('main')
        spaces = {}
        for sn, img, (lo, hi), reach in (('core', lvl, lvl.code[0], ['core']), ('lvl1', lvl, lvl.code[1], ['lvl1', 'core']),
                                         ('boot', main, main.code[1], ['boot', 'core'])):
            spaces[sn] = xmatch.Space(3, sn, lo, xmatch.words_of(img.data[lo - img.base:hi - img.base]), img.gp, reach)
            spaces[sn].starts.update(a for a in range(lo, hi, 4) if img.is_function_start(a))
        xmatch.add_jal_starts(spaces)
        return spaces, {}


if __name__ == '__main__':
    xmatch.run(Side())
```

`src/game/dispatch.h`, `port_stubs.h` and `lib/orig_regs.h` become one include each (the generated units and the ports name them), and
one unit defines the game's constant. RAC3's:

```cpp
const DispatchGame kDispatchGame{0, GP,
    [](int o) -> const char* { return o == 0 ? "the boot module" : o == kFrontAgain ? "the front end read back" : nullptr; },
    lv_overlay_changed,  // (and the folded levels' fold_select)
    [](uint32_t a) { return dispatch_overlay() > 1 ? lv_addr(a) : a; },
    [](int o) { return o > 1 && lv_here(); }};
```

Deadlocked's: `{-2, GP, <"the boot module" for -2, else nullptr>, <fold_select>, nullptr, nullptr}`.
