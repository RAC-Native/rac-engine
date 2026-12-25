# src/rac/platform: the host's operating system behind one interface (stage A1, docs/DESIGN.md section 7; docs/inventory.md
# "platform"): rac/platform/platform.h, platform_posix.cpp (Linux, macOS) or platform_win32.cpp; namespace rac::platform.
# The PS5 (homebrew, ps5-payload-sdk's toolchain: __PROSPERO__): platform_posix.cpp and the hand-written switch, so
# RAC_KNOB_COROUTINE 1; tools/ps5/setup-sdk.sh, tests/ps5.
# The Wii U (CMAKE_SYSTEM_NAME CafeOS): platform_wiiu.cpp and coroutine_ppc.S, from rac1-native-game port/wiiu.
# The union of rac1's (native/1.0 c49b96ba) and rac3's (508d412) platform, each divergence a knob the game sets
# (docs/DESIGN.md section 3; there is no default, a missing knob is an error):
#   RAC_KNOB_COROUTINE          0 rac3's: ucontext on POSIX, the fiber resumed from the thread that started it on Windows;
#                               1 rac1's: the hand-written switch on x86-64 / AArch64 (coroutine_*.S, ctx_switch.h; ucontext
#                               elsewhere, and on Linux <PREFIX>COROUTINE=ucontext to compare), ThreadSanitizer's fiber
#                               notes, the fiber resumed from any thread on Windows. With 1, RAC_PLATFORM_FORCE_UCONTEXT=ON
#                               compiles only the ucontext switch (rac1's RAC1_UCONTEXT)
#   RAC_KNOB_WIN32_THREAD_LIST  0 rac3's: the process's threads listed by a system snapshot at each sample (process_threads);
#                               1 rac1's: the snapshot kept, taken again on a thread of its own at most every 5 s
# and, optional:
#   RAC_KNOB_COROUTINE_WIN32    Windows' coroutine form apart from POSIX's (unset: RAC_KNOB_COROUTINE's): 0 the fiber resumed
#                               from the thread that started it, 1 from any thread. rac2: COROUTINE 1 (the hand-written
#                               switch on POSIX), COROUTINE_WIN32 0 (polish 9883cd7's platform_win32.cpp:64-85)
# (unset: 0, as before):
#   RAC_KNOB_THREAD_NAMES       1 rac2's thread names: cut to 15 characters on Linux, the thread's description on Windows,
#                               macOS's threads listed through Mach (process_threads). 0: rac1's and rac3's
#   RAC_KNOB_FIBERS             1 the fibers of platform.h (fiber_host, fiber_create, fiber_switch, fiber_destroy: rac2's
#                               kernel's EE threads), fiber_posix.cpp or fiber_win32.cpp; on POSIX the hand-written switch is
#                               assembled for them whatever RAC_KNOB_COROUTINE is. 0: none of them
#   RAC_KNOB_AFFINITY_SPARE     1 the sets Fs / F1s (the fast cores but one, left to the system) and <PREFIX>PERF_AFFINITY=2,
#                               =1's map on them (Linux). 0: none of it compiled
# The folders' name is the description's RAC_GAME_APP_NAME, the environment's prefix its RAC_GAME_ENV_PREFIX (RAC_ENV):
# PYTHON (Windows), PERF_AFFINITY, PERF_AFFINITY_MAP, AFFINITY_REPORT, AFFINITY_SYSFS (Linux), COROUTINE (knob 1).
# The Windows program's manifest and resource file name the program: they stay in each game.
foreach(_k RAC_KNOB_COROUTINE RAC_KNOB_WIN32_THREAD_LIST)
    if(NOT DEFINED ${_k} OR NOT "${${_k}}" MATCHES "^[01]$")
        message(FATAL_ERROR "rac-engine: platform needs ${_k} (0 or 1, the game's current behaviour: src/rac/platform/CMakeLists.txt).")
    endif()
endforeach()
if(DEFINED RAC_KNOB_COROUTINE_WIN32 AND NOT "${RAC_KNOB_COROUTINE_WIN32}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_COROUTINE_WIN32 is '${RAC_KNOB_COROUTINE_WIN32}' (0 or 1: src/rac/platform/CMakeLists.txt).")
endif()
if(DEFINED RAC_KNOB_THREAD_NAMES AND NOT "${RAC_KNOB_THREAD_NAMES}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_THREAD_NAMES is '${RAC_KNOB_THREAD_NAMES}' (0 or 1: src/rac/platform/CMakeLists.txt).")
endif()
if(DEFINED RAC_KNOB_AFFINITY_SPARE AND NOT "${RAC_KNOB_AFFINITY_SPARE}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_AFFINITY_SPARE is '${RAC_KNOB_AFFINITY_SPARE}' (0 or 1: src/rac/platform/CMakeLists.txt).")
endif()
if(DEFINED RAC_KNOB_FIBERS AND NOT "${RAC_KNOB_FIBERS}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_FIBERS is '${RAC_KNOB_FIBERS}' (0 or 1: src/rac/platform/CMakeLists.txt).")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "CafeOS")
    # The Wii U (devkitPro's WiiU.cmake toolchain, wut): platform_wiiu.cpp, the hand-written switch on 32-bit PowerPC
    # (coroutine_ppc.S) whatever RAC_KNOB_COROUTINE is (newlib has no ucontext); no fibers yet (RAC_KNOB_FIBERS 1 refused).
    if(RAC_KNOB_FIBERS)
        message(FATAL_ERROR "rac-engine: RAC_KNOB_FIBERS 1 has no Wii U form yet (src/rac/platform/CMakeLists.txt).")
    endif()
    enable_language(ASM)
    rac_engine_add_module(platform SOURCES platform_wiiu.cpp coroutine_ppc.S PRIVATE_DEPS rac::core)
elseif(WIN32)
    set(_rac_platform_sources platform_win32.cpp)
    if(RAC_KNOB_FIBERS)
        list(APPEND _rac_platform_sources fiber_win32.cpp)
    endif()
    rac_engine_add_module(platform SOURCES ${_rac_platform_sources} PRIVATE_DEPS rac::core DEPS winmm psapi)  # (timeBeginPeriod; GetProcessMemoryInfo)
else()
    set(_rac_platform_sources platform_posix.cpp)
    if(RAC_KNOB_COROUTINE EQUAL 1 OR RAC_KNOB_FIBERS)
        # (each .S assembles to nothing on another architecture)
        enable_language(ASM)
        list(APPEND _rac_platform_sources coroutine_x86_64.S coroutine_aarch64.S)
    endif()
    if(RAC_KNOB_FIBERS)
        list(APPEND _rac_platform_sources fiber_posix.cpp)
    endif()
    rac_engine_add_module(platform SOURCES ${_rac_platform_sources} PRIVATE_DEPS rac::core)
    set(RAC_PLATFORM_FORCE_UCONTEXT OFF CACHE BOOL "RAC_KNOB_COROUTINE 1: the coroutine switches with ucontext, not the hand-written switch (to compare)")
    if(RAC_KNOB_COROUTINE EQUAL 1 AND RAC_PLATFORM_FORCE_UCONTEXT)
        target_compile_definitions(rac_platform PRIVATE RAC_CTX_FORCE_UCONTEXT)
    endif()
endif()
