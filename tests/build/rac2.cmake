# rac2-native-game's description for the modules it takes first (io, then platform with the fibers; read at polish 9883cd7).
# Its coroutine and thread list, compared with polish 9883cd7: the hand-written switch on POSIX (RAC_KNOB_COROUTINE 1,
# platform_posix.cpp:36-119), the fiber resumed from the thread that started it on Windows (RAC_KNOB_COROUTINE_WIN32 0,
# platform_win32.cpp:64-85) and a snapshot of the threads at each sample (RAC_KNOB_WIN32_THREAD_LIST 0, platform_win32.cpp:382).
set(RAC_GAME_ID 2)
set(RAC_GAME_NAME rac2)
set(RAC_GAME_APP_NAME rac2-native)
set(RAC_GAME_ENV_PREFIX RAC2_)
set(RAC_GAME_NAMESPACE rac2)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_REQUIRED_OPTIONS -frounding-math -ffp-contract=off -fno-strict-aliasing)
if(NOT DEFINED RAC_GAME_MODULES)
    set(RAC_GAME_MODULES io platform)
endif()
set(RAC_KNOB_COROUTINE 1)
set(RAC_KNOB_COROUTINE_WIN32 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_KNOB_FIBERS 1)
set(RAC_KNOB_THREAD_NAMES 1)
# ps2 (A5, ps2_fpu.h): the FZ on AArch64
set(RAC_KNOB_FPU_ARM_FZ 1)
