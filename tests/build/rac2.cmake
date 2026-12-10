# rac2-native-game's description for the modules it takes first (io, then platform with the fibers; read at polish 9883cd7).
# Its coroutine and thread list are not yet compared with the knobs' two forms: RAC_KNOB_COROUTINE 1 (the hand-written switch on
# POSIX, as its own) and RAC_KNOB_WIN32_THREAD_LIST 0 are this file's first reading, which rac2's own tests confirm or change.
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
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_KNOB_FIBERS 1)
