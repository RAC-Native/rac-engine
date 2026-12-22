# The games' vector maths, one copy

Module `math` (`src/rac/math`, opt-in; needs `ps2`): the small library of hand-written routines all the game code stands on, vectors,
matrices, quaternions, angles, sines, colours, timers and memory copies, and the
helpers that move things with them. In every level of every game it is the same code at another address; here each routine is written
once, as a C++ function on the host's references, and gives the original's bits.

| header | what |
|---|---|
| `rac/math/vu.h`, `fpu.h` | VU0's arithmetic and the EE FPU's, lane by lane (`vu.h` was the collision module's `vu_math.h`) |
| `rac/math/vec.h` | vectors, matrices, quaternions, packed values, a joint's key: the same in all the games |
| `rac/math/trig.h` | angles, timers, sines and rotations |
| `rac/math/motion.h` | random numbers, curves, springs, values and angles brought to a target |
| `rac/math/mem.h` | fills and copies of EE memory, by EE address |

## What differs between the games

Two sets of VU0 programs: RAC1's and RAC2's (`Programs::First`), RAC3's and Deadlocked's (`Programs::Second`). The second has pi and
half pi one unit in the last place larger, another coefficient for x^7, and adds the sine's terms in another order, so a sine or a
rotation can differ in its last bits between them. `Trig<P>` holds what depends on them: `sin_vu`, `cos_vu`, the rotations from angles,
from a quaternion and about an axis. `vec3_lerp` and the transposes are there too, for their signs of zero and their rounding.

Besides: RAC1 wraps an angle a turn at a time (`angle_wrap_turns`), the others by the number of turns (`angle_wrap`); Deadlocked has its
own product of quaternions (`quat_mul_2`) and few of the rest as functions, most of it written out in its callers.

`Motion<kGame>` (1 to 4) is what the games changed in how things move. The same call gives another motion in another game, and a game must
name its own:

| | RAC1 | RAC2 | RAC3 | Deadlocked |
|---|---|---|---|---|
| the random seed | the C library's, 0x12f4d8 | the same, 0x133be0 | a word, 0x1d4d80, times 0x343fd | a word, 0x21dc80, times 0x3343fd |
| a random angle, a signed range | 4096 steps | the same | 32768 steps | the same |
| a spring's speed | held to the distance after the pull | before it too | the same | the same |
| at rest on the target, `seek_1d` and `yaw_seek` | brake | leave all alone | the same | the same |
| going the wrong way | braked to 0 at most | braked past 0 | the same | the same |
| `yaw_seek` takes a way round (`dir`) | no | yes | yes | yes, and answers what is left to go |
| `seek_1d` on arrival | the speed kept | the same | the same | the speed is the last step |
| the whole turn of `turn_diff` | 0x40c90fdb | 0x40c90fdc | 0x40c90fdb | 0x40c90fdb |
| square roots in them | VU0's | VU0's | the FPU's, to nearest | the same |

## How a game takes it

`math` in `RAC_GAME_MODULES` (`collision` brings it). Then

```cpp
#include <rac/math/trig.h>
namespace math = RAC_PS2_NS::math;
using Trig = math::Trig<math::Programs::Second>;  // RAC3, Deadlocked; First in RAC1, RAC2
```

- Hand-written code calls the functions as they are: `math::vec3_add(d, a, b)`. A result may be one of the operands.
- In place of a recompiled routine: the pointers are `$a0` .. in the order of the arguments (the result first, but for
  `quat_to_mat3`, `quat_to_mat4`, `quat_scale_to_mat4` and `pose_unpack`, where it is last), the floats `$f12` .., the answer in `$v0` or
  `$f0`. A second address in the table is the same routine again; the in-place ones (`vec3_add`, `vec3_sub`, `vec3_scale`) work on `$a1`.
- In the folded levels: `fold_levels.py --math <table>`, the table naming each routine by its address in the first level
  (`tools/codegen/fold_math.py`; RAC3's `tools/codegen/gen/math.txt`, 105 of them and ten of `rac/moby`). The bodies are still compared in all the levels, then
  written as calls. Left to their recompiled form there: the routines whose constant is read from the level's data (`timer_tick_f`) and
  `pose_unpack`. In RAC3 these too: `closest_on_segment`, whose hand-written caller (4060d8) goes on with the VU0 registers it leaves, and
  `solve_quadratic`, `seek_1d` and `yaw_seek`: their square root is to nearest here and in the EE's interpreter, toward zero in the
  generated code's `fpu_sqrt` (`ee_regs.h`), a unit in the last place apart.
- The thread must be in the EE's float mode (`ps2fpu::enter_ee_rounding`) and the file compiled with `-frounding-math
  -ffp-contract=off`, as all the game's code.
- The originals' side effects are gone: VU0's registers, `ACC`, `Q`, and the caller-saved registers are not written. Recompiled code that
  reads one of them after the call needs looking at first. `vec3_cross_ba` writes 0 in the fourth lane, the original what its register
  held.
- The random functions take the game's seed by reference: the word above in the game's memory, so that recompiled code goes on from it.
- `spring_step` answers nothing; RAC1's left a number in `$f0` that its port reads as an answer: look at the callers.
- Some of Deadlocked's take vectors by value in 128-bit registers (`vec3_cos_ease`, `vec4_lerp`, the random directions): not in the table.
- `frame_scale_i` and `timer_tick_f` take the game's frame scale and step as an argument (the originals read them by `$gp`).

## Where each routine is

Level 0 of RAC1, level 1 of the others; `tools/codegen/xmatch.py` or the folded levels' table gives the other levels'.

| | RAC1 | RAC2 | RAC3 | Deadlocked |
|---|---|---|---|---|
| `timer_tick i32` | 1fef68 | 2e30e0 | 40ba90 | 55d148 |
| `timer_tick i16` | 1fef98 | 2e3110 | 40bac0 | 55d180 |
| `timer_tick u16` | - | - | - | 55d1b0 |
| `timer_tick u8` | 1fefc8 | 2e3140 | 40baf0 | 55d1e0, 55d210 |
| `timer_tick_f` | - | 2e3170 | 40bb20 | 55d240 |
| `frame_scale_i` | 1fef20 | 2e3098 | 40ba48 | - |
| `highest_bit_index` | 1feff8 | 2e31b0 | - | - |
| `log2_rough` | - | - | 40bb60 | - |
| `mem_fill32` | 1ff040 | 2e31f8 | 40bba8 | 55d2a8 |
| `mem_clear128` | 1ff068 | 2e3220 | 40bbd0 | 55d2d0 |
| `mem_zero` | - | - | 40bbf8 | 55d2f8 |
| `mem_copy` | 1ff090 | 2e3248 | 40bcb8 | 55d3b8 |
| `mem_copy128` | 1ff128 | 2e32e8 | 40bd58 | 55d470 |
| `mem_copy128_down` | - | - | 40bd80 | 55d4a8 |
| `mem_or128` | 1ff150 | 2e3310 | 40bdb0 | 55d4d8 |
| `mem_equal64` | - | - | - | 55d508 |
| `bytes_sum` | 1ff7b8 | 2e3a18 | - | 55d610 |
| `clip_outcode` | 1ff1b0 | 2e3378 | - | - |
| `sqrt_f` | 1ff1e0 | 2e33a8 | - | - |
| `fpu::abs` | 1ff218 | 2e33e0 | - | - |
| `fpu::max` | 1ff220 | 2e33e8 | - | - |
| `fpu::min` | 1ff228 | 2e33f0 | - | - |
| `fpu::clamp` | 1ff240 | 2e3408 | - | - |
| `vec_clear` | 1ff260 | 2e3438 | - | - |
| `vec_set_unit_w` | - | 2e3440 | - | - |
| `vec_set_unit_z` | 1ff268 | 2e3448 | - | - |
| `vec_set_ones` | - | - | 40be58 | - |
| `vec4_abs` | - | 2e3418 | 40be48 | - |
| `vec4_max` | - | - | 40be18 | - |
| `vec4_min` | - | - | 40be30 | - |
| `vec4_add` | - | 2e3458 | - | - |
| `vec4_mul` | 1ff360 | 2e3528 | - | - |
| `vec4_scale` | 1ff330 | 2e3510 | 40bec0 | - |
| `vec3_add` | 1ff278, 1ff290 | 2e3470, 2e3488 | - | - |
| `vec3_sub` | 1ff2a8, 1ff2c0 | 2e34a0 | - | - |
| `vec3_mul` | 1ff348 | - | - | - |
| `vec3_scale` | 1ff300, 1ff318 | 2e34e0, 2e34f8 | 40be90, 40bea8 | - |
| `vec3_div` | 1ff378 | 2e3540 | 40bed8 | - |
| `vec3_lerp` | 1ff2d8 | 2e34b8 | 40be68 | - |
| `vec3_cross_ba` | 1ff3c0 | 2e3588 | 40bf20 | - |
| `vec3_dot` | 1ff398 | 2e3560 | - | - |
| `vec3_dot_fpu` | - | - | 40bef8 | - |
| `vec3_length` | 1ff3d8 | 2e35a0 | 40bf38 | - |
| `vec2_length` | 1ff408 | 2e35d0 | 40bf68 | - |
| `vec3_length2` | 1ff430 | 2e35f8 | 40bf90 | - |
| `vec3_distance` | 1ff450 | 2e3618 | 40bfb0 | - |
| `vec2_distance` | 1ff488 | 2e3650 | 40bfe8 | - |
| `vec3_distance2` | - | 2e3680 | 40c018 | - |
| `vec2_distance2` | - | - | 40c040 | - |
| `point_in_sphere` | - | 2e36a8 | 40c060 | - |
| `spheres_overlap` | 1ff4b8 | 2e36f0 | 40c0a8 | 55d570 |
| `in_front_of` | - | 2e4648 | 40d088 | 55d9c8 |
| `vec3_set_length` | 1ff500 | 2e3738 | 40c0f0 | - |
| `vec2_set_length` | 1ff550 | 2e3788 | 40c140 | - |
| `vec3_clamp_length` | 1ff598 | 2e37d0 | 40c188 | - |
| `vec2_clamp_length` | 1ff600 | 2e3840 | 40c1f8 | - |
| `vec3_reflect` | 1ff660 | 2e38a8 | 40c260 | - |
| `rgba_to_vec` | 1ff728 | 2e3970 | 40c328 | 55d5b8 |
| `vec_to_rgba` | 1ff740 | 2e3988 | 40c340 | 55d5d0 |
| `s16x4_to_vec4` | - | 2e39b0 | 40c368 | 55d5f8 |
| `vec4_to_s16x4` | 1ff768 | 2e39c8 | 40c380 | - |
| `rgba_lerp` | 200298 | 2e4600 | 40d020 | 55d980 |
| `rgba_mul` | - | - | 40d068 | - |
| `sin_vu` | 1ff800 | 2e3a60 | 40c3e0 | 55d658 |
| `cos_vu` | 1ff7e8 | 2e3a48 | 40c3c8 | 55d640 |
| `asin_f` | 1ff818 | 2e3a78 | 40c3f8 | 55d670 |
| `atan2_f` | 1ff8b0 | 2e3b10 | 40c490 | 55d708 |
| `angle_add` | 2000e8 | 2e4460 | 40cec8 | 55d828 |
| `angle_sub` | 200130 | 2e44a8 | 40cf10 | 55d870 |
| `angle_wrap_turns` | 200178 | - | - | - |
| `angle_wrap` | - | 2e44f0 | 40cf58 | 55d8b8 |
| `angle_dist` | 2001f0 | 2e4548 | 40cfb0 | 55d910 |
| `fraction` | - | 2e4580 | - | - |
| `split_int_frac` | 200228 | 2e4590 | - | - |
| `fpu::from_int` | 200240 | 2e45a8 | - | - |
| `fpu::to_int` | 200250 | 2e45b8 | - | - |
| `fmod_f` | 200260 | 2e45c8 | 40cfe8 | 55d948 |
| `mat3_identity` | - | 2e3c28 | 40c5a8 | - |
| `mat4_identity` | 1ff9e8 | 2e3c50 | 40c5d0 | - |
| `mat4_scaling` | 1ffa18 | 2e3c80 | 40c600 | - |
| `mat3_copy` | 1ffcd8 | 2e3f40 | 40c8c0 | - |
| `mat3_copy_affine` | 1ffcb8 | 2e3f20 | 40c8a0 | - |
| `mat3_transpose` | - | 2e3fb0 | 40c920 | - |
| `mat3_transpose_affine` | 1ffcf8 | 2e3f60 | 40c8e0 | - |
| `mat3_transform` | 1ff6d0 | 2e3918 | 40c2d0 | - |
| `mat4_transform` | 1ff6f8 | 2e3940 | 40c2f8 | - |
| `mat3_mul` | 1ffd88 | 2e4000 | 40c960 | - |
| `mat4_mul` | 1ffdd8 | 2e4050 | 40c9b0 | - |
| `mat4_add` | 1ffe20 | - | - | - |
| `mat4_scale` | 1ffd48 | - | - | - |
| `euler_to_mat3` | 1ffa50 | 2e3cb8 | 40c638 | - |
| `euler_to_mat4` | 1ffa70 | 2e3cd8 | 40c658 | - |
| `euler_to_mat4_fpu` | 1ffa90 | 2e3cf8 | 40c678 | - |
| `quat_mul` | 1ffe68 | 2e4098 | 40c9f8 | - |
| `quat_mul_2` | - | - | - | 55d118 |
| `quat_nlerp` | 1ffea8 | 2e40d8 | 40ca38 | - |
| `quat_from_axis_angle` | 1fff28 | 2e4160 | 40cac0 | - |
| `quat_to_mat3` | 1fffe8 | 2e4220 | 40cb80 | - |
| `quat_to_mat4` | 200060 | 2e4298 | 40cba0 | - |
| `quat_scale_to_mat4` | - | 2e4320 | 40cd88 | - |
| `quat_rotate` | - | - | 40cbc0 | - |
| `quat_rotate3` | - | - | 40cbf8 | - |
| `rotate_about` | - | - | 40cca0 | - |
| `mat_to_quat` (overlay) | 25cef0 | 314a28 | - | - |
| `quat_from_axis_sin` (overlay) | - | 3167d8 | - | - |
| `quat_rotate_product` (overlay) | 25fb78 | 316748 | - | - |
| `quat_axis_angle` (overlay) | 25d1d0 | 314d18 | - | - |
| `vec_rotate_axis` (overlay) | 25fc08 | 316820 | - | - |
| `pose_unpack` | - | 2e43b8 | 40ce20 | - |
| `pose_lerp` | - | 2e4410 | 40ce78 | - |
| `Motion::rand_mod` | 257b50 | 3104e8 | 440848 | 58ff08 |
| `Motion::rand_range` | 257b90 | 310528 | 440878 | 58ff38 |
| `Motion::rand_range_f` | 257be8 | 310580 | 4408c0 | 58ff80 |
| `Motion::rand_range_signed_f` | 257c48 | 3105e0 | 440918 | 58ffd8 |
| `Motion::rand_angle` | 257cb0 | 310648 | 440978 | 590038 |
| `Motion::rand_dir_scaled` | 257d00 | 310690 | 440b30 | - |
| `Motion::rand_sphere_point` | 257d78 | 310708 | 440a88 | - |
| `Motion::vec_from_spherical` | 262c50 | 319278 | 440cf8 | - |
| `Motion::quat_from_euler` | 259f50 | 312700 | 443fd8 | - |
| `cubic_interp` | 257e20 | 3107b0 | 442098 | 591cb8 |
| `vec3_cubic_interp` | - | 3107e8 | 4420d0 | - |
| `Motion::cos_ease` | 257e58 | 310908 | 4421e8 | 591db0 |
| `Motion::angle_cos_ease` | 257ef0 | 3109a0 | 442280 | 591e60 |
| `Motion::vec3_cos_ease` | 257f70 | 310a20 | 442300 | - |
| `Motion::angles_cos_ease` | 258050 | 310b00 | 4423d8 | 591f88 |
| `Motion::solve_quadratic` | 2595a0 | 3118f8 | 443080 | 592820 |
| `point_in_polygon` | 259740 | 311b48 | 4432c0 | 5929c0 |
| `closest_on_segment` | 1fd1c8 | 2e0278 | 4059f8 | 54e268 |
| `lerp_f` | 25b6a8 | 313758 | 444f60 | 5949d8 |
| `vec4_lerp` | 25b6b8 | 313768 | 444f70 | - |
| `angle_lerp` | 25b750 | 313800 | - | 594a10 |
| `Motion::spring_step` | 25b798 | 313848 | 445010 | 594a88 |
| `approach_f` | 25b868 | 313998 | 4450c0 | 594ae8 |
| `approach_i` | - | 3139f0 | 445110 | 594b18 |
| `Motion::spring_to` | 25b8c0 | 313a58 | 445168 | 594d28 |
| `Motion::spring_vec` | - | 313b08 | 445208 | 594dc8 |
| `Motion::seek_1d` | 25b970 | 313bf8 | 445300 | 594ff0 |
| `Motion::turn_diff` | 25bb38 | 313de8 | 4454a8 | 595188 |
| `Motion::turn_towards` | 25bc00 | 313eb0 | 445558 | 595238 |
| `Motion::spring_angle` | 25bc98 | 313f48 | 4455f0 | 5952b8 |
| `Motion::yaw_seek` | 25be00 | 3140b0 | 445758 | 595420 |
| `Motion::angle_seek_rate` | 258110 | 310bc0 | - | - |
| `rgba_pack` | 25bfe0 | 314548 | - | - |
| `swap3_by_mask` | 25c088 | 3145f0 | 445bf0 | 595a60 |
| `color_swap_channels` | 25c0e8 | 314650 | 445c50 | 595ac0 |
| `mat3_normalize_columns` | 25c170 | 3146d8 | 445cd8 | - |
| `local_offset_coord` | 25c230 | 314798 | 445d88 | - |
| `vec_damp_along` | 25c2b0 | 314818 | 445df8 | - |

Not taken: the DMA to the scratchpad and the delay loop among them, and the integer `abs` and three-way `min`, a line each.

RAC1's and RAC2's overlay helpers (2026-12-22, from RAC2's `src/game/math/vecmath.cpp`) are in their levels' code, not the library:
`mat_to_quat`, `quat_from_axis_sin`, `quat_rotate_product` (q (v, 0) q*, two products: not `quat_rotate`'s routine), and `Trig<P>::quat_axis_angle`
and `vec_rotate_axis`. RAC1's addresses are those its `ovl_24_25` names, in level 0, not checked against its image here.

## How it is checked

`tests/math` calls every function on values it makes up (zeros of both signs, whole numbers, any exponent, angles at and past the ends,
results over operands) and compares the results' hash with the one recorded when the same calls matched the originals:

```sh
cmake -S tests/math -B <build> && cmake --build <build> && ctest --test-dir <build>
<build>/math_test 3 <image> <its EE address, hex> 20000 7   # against the game's own code and data, VU0 programs included
```

The second form runs each original in the EE interpreter on the same memory and compares every buffer and the answer, bit by bit.
2026-12-16: at least 30,000 calls a routine in each game, none differs. Not compared: operands with exponent 255, where the interpreter does
not follow the console, counts the originals run away on, and the fourth lane of `vec3_cross_ba`. No game has run on it yet.
2026-12-22, RAC2 (its core and level 1's overlay as one image from 0x100000, made from the disc by its `tools/recomp/images.py`): 131
functions, 30,000 calls each, none differs; and RAC2's own `src/game/math/vecmath.cpp`, 32 functions, a million calls each, the same bits as
these but for operands with exponent 255.
