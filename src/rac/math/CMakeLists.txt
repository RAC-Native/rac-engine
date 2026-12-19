# src/rac/math: the four games' vector maths, one copy (docs/shared-math.md):
#   rac/math/vu.h, fpu.h  VU0's and the EE FPU's arithmetic, lane by lane
#   rac/math/vec.h        vectors, matrices, quaternions, colours, a joint's key: the same in all the games
#   rac/math/trig.h       angles, sines and rotations: RAC1's and RAC2's programs, RAC3's and Deadlocked's
#   rac/math/motion.h     random numbers, curves, springs, values and angles brought to a target: each game's rules
#   rac/math/mem.h        the copies and fills of EE memory
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): only a game that names it, or collision, gets it.
rac_engine_add_module(math SOURCES trig.cpp motion.cpp DEPS rac::ps2)
