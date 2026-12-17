# What a game drops for the engine's copy

The same code in two games is one file here, and the games drop theirs (2026-12-16). A row is done in a game when its own file is gone.

| the game's files | here | RAC1 | RAC2 | RAC3 | Deadlocked |
|---|---|---|---|---|---|
| the levels' generated code | `tools/codegen/fold_levels.py`, `fold_images.py` ([codegen.md](codegen.md)) | - | to take | to take | taken |
| `tools/codegen/` mips2cpp, regflow, vu2cpp, vu2cpp_fast, vu_timing, r5900dis, gen_common | `tools/codegen` | older, its own | older, its own | to drop | dropped |
| `tools/codegen/` vu_micro, gen_world_vu, gen_mkall | `vu_micro.py`, `vu_sets.py`, `mkall_units.py` | its own | - | to drop | to drop |
| `tools/xmatch/xmatch.py` | `tools/codegen/xmatch.py` | - | to drop | to drop | to take |
| `src/game/dispatch`, `dispatch_observe.h`, `port_stubs.h`, `lib/orig_regs.h` | ps2 group `dispatch` ([a5.md](a5.md)) | its own | - | to drop | to drop |
| `src/game/loader/loader.cpp` | ps2 group `boot_loader` | - | - | to drop | to drop |
| `src/game/lib/ee_regs.h`, `common.h` but for `GP` | `rac/ps2/ee_regs.h`, `ee_common.h` | its own | - | to drop | to drop |
| `src/game/lib/libmc.cpp`, `libpad.cpp` | ps2 groups `memcard`, `padlib` | its own | - | to drop | to drop |
| `src/mrp/` world_mrp, mrp_world_check, world_assets | ps2 group `world` | - | - | to drop | to drop |
| `src/formats/` wad_lz, mrp_textures, level_core, world_mrp | module `formats` (world_mrp is `world_asset`; the game keeps `read_level_core`, its disc's layout, as Deadlocked's) | its own | to compare | to drop | dropped |
| `src/host/host_input` | module `input` ([a5.md](a5.md), "The host's controls") | to drop | `controls`, not taken | to drop | - |
| the collision queries (segment, sphere, capsule, mobys in a sphere, the hero's mesh) | module `collision` ([shared-collision.md](shared-collision.md)) | its hand port to drop | its hand ports to drop | the recompiled ones to drop | the recompiled ones to drop |
| the poses of the mobys' joints | module `anim` ([shared-anim.md](shared-anim.md)) | `ovl/moby_joints` pose, to drop | `ovl/moby_joints` pose, to drop | the recompiled one to drop | the recompiled one to drop |
| the mobys in the grid, groups and sets; a moby's matrix and place | module `moby` ([shared-moby.md](shared-moby.md)) | in `ovl/ovl_24_25`, `moby_classes`, `weapon_fx`, to drop | to drop | the recompiled ones to drop | the recompiled ones to drop |
| the vector maths (vectors, matrices, quaternions, angles, copies), random numbers, curves, springs, seeks | module `math` ([shared-math.md](shared-math.md)) | `math/vecmath`, part of `lib/libvu0`, to drop | `math/vecmath*`, `vu0_helpers`, to drop | the recompiled ones to drop | the recompiled ones to drop |
| repeated files of the levels | `rac::content` asset pack ([modding.md](modding.md)) | to take | to take | to take | to take |

How a game takes a row: the engine's file in, its own out, in one commit that changes nothing else; then the game's own check (byte for
byte on its tours where it has them). The generators' folder must be in what `generate_all.py` takes its fingerprint of.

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
