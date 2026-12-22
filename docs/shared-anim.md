# The joints' poses, one copy

Module `anim` (`src/rac/anim`, opt-in; needs `ps2` and `math`): what the games' moby pass does for every animated moby before it skins the
vertices, from an animation job to the joints' matrices. RAC1's, RAC2's and RAC3's routine is the same but for a few idle instructions;
here it is one host function, with the original's bits.

| | RAC1 | RAC2 | RAC3 | Deadlocked |
|---|---|---|---|---|
| `pose_joints` | 250fe0 | 309128 | 439e00 | - |
| `bind_pose` | - | - | - | 589b60 |
| their caller, the loop on the records | 2558e0 | 30da50 | 43e998 | 58e3a0 |

(Level 0 of RAC1, level 1 of the others.)

`pose_joints(job, out)` blends the two keyframes (or takes the one), lays the blend channels and the layers over them, puts each joint
under its parent and multiplies by the bind matrices. `pose.h` has the job's fields. Deadlocked makes its poses earlier, in the mobys'
update, and its moby pass only multiplies them by the bind matrices, kept by columns there: `bind_pose`.

## How a game takes it

`anim` in `RAC_GAME_MODULES`. In place of the recompiled (or hand-ported) routine:

```cpp
#include <rac/anim/pose.h>
auto* out = reinterpret_cast<RAC_PS2_NS::math::Mat4*>(ee_ram_ptr(0x70000000));  // where the skinning reads them
RAC_PS2_NS::anim::pose_joints(a0, out);        // RAC1, RAC2, RAC3
RAC_PS2_NS::anim::bind_pose(a0, a1, a2, out);  // Deadlocked
```

A renderer that skins on the GPU can give its own buffer as `out` and leave the scratchpad alone.

- The thread must be in the EE's float mode (`ps2fpu::enter_ee_rounding`), the file compiled with `-frounding-math -ffp-contract=off`.
- Gone with the original: the joints' working records and lists in the scratchpad and in the work buffer (`$a1`), the bind matrices at the
  scratchpad's 0x1c00 and the keyframes at 0x2000, the transfers' registers, VU0's registers and flags. In all four
  games the skinning starts by loading its record over 0x1c00 and 0x2000, and no read of the pose's leftovers was found in it, by
  reading its code; the first run in a game should compare the skinned vertices. A hook between the two may read them.
- At most 112 joints, as many as the scratchpad had room for. A parent must come before its children, as in the games' data.
- The originals lose some joints' own scales when the second keyframe names only some of those the first names (`Chain` in `pose.cpp`).
  It is kept: the result is the original's.

## How it is checked

`tests/anim` makes up jobs (up to 80 joints, one or two keyframes, channels, layers, bad floats among the numbers) and compares the
matrices' hash with the one recorded when the same jobs matched the originals:

```sh
cmake -S tests/anim -B <build> && cmake --build <build> && ctest --test-dir <build>
<build>/pose_test 3 <image> <its EE address, hex> 20000 7   # against the game's own code
<build>/pose_test speed                                    # microseconds a pose
```

2026-12-16: at least 20,000 jobs in each game, every matrix the same as the original's. A pose of 40 joints with two keyframes takes 1.5 to
3 microseconds on a Ryzen AI 9 HX 470 with other work running. 

RAC3 runs on it since 2026-12-17 (its `src/perf/pose.h`): on 11 levels 543,382 poses of the running game with the same matrices, the behaviour
traces and the pictures as before; 0.4 to 0.7 microseconds a pose (13 to 22 joints) against 3 to 5.3 of its hand port.

RAC2 runs on it since 2026-12-22 (its `src/game/ovl/moby_joints.cpp`, `moby_pose`, out = the scratchpad): 587,607 poses of four tours side by
side with its hand port, every matrix the same; with its skinning on, the chains the skinning writes as before (no read of the pose's
leftovers: only VU0's working quadwords differ), the behaviour traces and the pictures the same.
