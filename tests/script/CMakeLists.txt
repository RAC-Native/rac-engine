# tests/script: rac::script's host (docs/modding.md, section 5) on a mod compiled to WebAssembly from plugin.c, with a stand-in
# game description:
#   cmake -S tests/script -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# wasm3 is fetched at v0.5.0 (FETCHCONTENT_SOURCE_DIR_WASM3=<a clone> to use one already here). The mod needs a clang that
# targets wasm32 (WASM_CC, default clang); without one the test is not added.
cmake_minimum_required(VERSION 3.24)
project(rac-engine-script-test LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(wasm3 GIT_REPOSITORY https://github.com/wasm3/wasm3.git
                     GIT_TAG 6b8bcb1e07bf26ebef09a7211b0a37a446eafd52  # v0.5.0
                     SOURCE_SUBDIR source)  # the target m3: its library alone, not its apps
FetchContent_MakeAvailable(wasm3)

add_compile_options(-Wall -Wextra -Wpedantic)
# a description of no real game
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME scripttest)
set(RAC_GAME_APP_NAME scripttest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE scripttest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES script)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(script_test script_test.cpp)
target_link_libraries(script_test PRIVATE rac::script)
# the step counter on malformed and hostile modules (and on the mod, cut and changed, when it is built)
add_executable(meter_test meter_test.cpp)
target_link_libraries(meter_test PRIVATE rac::script)
# SANITIZE=ON: the host's code and the tests with ASan and UBSan (wasm3 without: its own casts of function pointers trip UBSan)
option(SANITIZE "the host and the tests with the address and undefined-behaviour sanitizers" OFF)
if(SANITIZE)
    foreach(_t rac_script script_test meter_test)
        target_compile_options(${_t} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
        target_link_options(${_t} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()

set(WASM_CC clang CACHE STRING "a clang that targets wasm32")
execute_process(COMMAND ${WASM_CC} --target=wasm32 -nostdlib -Wl,--no-entry -x c - -o /dev/null
                INPUT_FILE /dev/null RESULT_VARIABLE _wasm_cc_rc OUTPUT_QUIET ERROR_QUIET)
if(_wasm_cc_rc EQUAL 0)
    set(_plugin ${CMAKE_CURRENT_BINARY_DIR}/plugin.wasm)
    add_custom_command(OUTPUT ${_plugin}
        COMMAND ${WASM_CC} --target=wasm32 -O2 -nostdlib -fno-builtin -Wl,--no-entry -Wl,--export-dynamic
                -I ${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/wasm -o ${_plugin} ${CMAKE_CURRENT_SOURCE_DIR}/plugin.c
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/plugin.c ${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/wasm/rac1_mod_wasm.h)
    add_custom_target(script_plugin ALL DEPENDS ${_plugin})
    add_test(NAME script COMMAND script_test ${_plugin})
    add_test(NAME meter COMMAND meter_test ${_plugin})
else()
    message(WARNING "tests/script: ${WASM_CC} does not target wasm32: the mod is not built, the test not added")
    add_test(NAME meter COMMAND meter_test)
endif()
