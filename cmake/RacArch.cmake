# cmake/RacArch.cmake - the CPU a game is built for, the same switch for every game (RAC3's RAC3_ARCH, rac3 docs/perf.md, made common).
#
# The game includes this file and calls rac_engine_arch() next to its own add_compile_options, before add_subdirectory(engine), so
# the option reaches the game's units and the engine's alike (the engine adds no options of its own: DESIGN.md section 4):
#
#   include(engine/cmake/RacArch.cmake)      # (the submodule's, or RAC_ENGINE_DIR's)
#   rac_engine_arch()                     # the cache variable RAC_ARCH
#   rac_engine_arch(CACHE_VAR RAC3_ARCH)  # or a name of the game's own (RAC3 keeps the one its players already pass)
#
# The cache variable is -march's value (x86-64-v3 for AVX2 machines, native for this one); empty, the default, adds nothing: the
# compiler's own target, every object as before. The float rules the games' exactness rests on (-frounding-math -ffp-contract=off)
# hold at any -march (no contraction, the rounding mode respected), so the game's state is the same; the binary then runs only on
# CPUs with that instruction set. GCC and Clang only (MSVC: /arch is another switch, refused here).
#
# It sets RAC_ENGINE_ARCH in the caller's scope; rac_engine_check_game() then checks that -march=<value> is among the options the
# engine inherits (add_subdirectory(engine) after the call).
function(rac_engine_arch)
    cmake_parse_arguments(A "" "CACHE_VAR" "" ${ARGN})
    if(NOT A_CACHE_VAR)
        set(A_CACHE_VAR RAC_ARCH)
    endif()
    set(${A_CACHE_VAR} "" CACHE STRING "-march for every unit, the game's and the engine's (empty: the compiler's default)")
    set(_arch "${${A_CACHE_VAR}}")
    if(NOT _arch STREQUAL "")
        if(MSVC)
            message(FATAL_ERROR "rac-engine: ${A_CACHE_VAR}='${_arch}' is -march's value (GCC, Clang); MSVC is not covered.")
        endif()
        if(NOT _arch MATCHES "^[A-Za-z0-9_.+-]+$")
            message(FATAL_ERROR "rac-engine: ${A_CACHE_VAR}='${_arch}' is not a -march value.")
        endif()
        add_compile_options(-march=${_arch})
        message(STATUS "rac-engine: built for -march=${_arch} (${A_CACHE_VAR})")
    endif()
    set(RAC_ENGINE_ARCH "${_arch}" PARENT_SCOPE)
endfunction()
