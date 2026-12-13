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

set(WASM_CC clang CACHE STRING "a clang that targets wasm32")
execute_process(COMMAND ${WASM_CC} --target=wasm32 -nostdlib -Wl,--no-entry -x c - -o /dev/null
                INPUT_FILE /dev/null RESULT_VARIABLE _wasm_cc_rc OUTPUT_QUIET ERROR_QUIET)
if(_wasm_cc_rc EQUAL 0)
    set(_plugin ${CMAKE_CURRENT_BINARY_DIR}/plugin.wasm)
    add_custom_command(OUTPUT ${_plugin}
        COMMAND ${WASM_CC} --target=wasm32 -O2 -nostdlib -Wl,--no-entry -Wl,--export-dynamic
                -o ${_plugin} ${CMAKE_CURRENT_SOURCE_DIR}/plugin.c
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/plugin.c)
    add_custom_target(script_plugin ALL DEPENDS ${_plugin})
    add_test(NAME script COMMAND script_test ${_plugin})

    # rac1's SDK: a mod written for rac1_mod.h, through sdk/wasm and its bridge
    set(_sdk ${CMAKE_CURRENT_SOURCE_DIR}/../../sdk)
    set(_mod ${CMAKE_CURRENT_BINARY_DIR}/bridge_plugin.wasm)
    file(GLOB _inputs ${_sdk}/wasm/*.* ${_sdk}/wasm/libc/*.* ${CMAKE_CURRENT_SOURCE_DIR}/*.inc)
    add_custom_command(OUTPUT ${_mod}
        COMMAND ${CMAKE_COMMAND} -E env WASM_CC=${WASM_CC} ${_sdk}/wasm/build.sh ${_mod} ${CMAKE_CURRENT_SOURCE_DIR}/bridge_plugin.c -Wall -Wextra
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/bridge_plugin.c ${_sdk}/profiles/rac1_mod.h ${_inputs})
    add_custom_target(bridge_plugin ALL DEPENDS ${_mod})
    add_executable(bridge_test bridge_test.cpp ${_sdk}/wasm/host/rac1_wasm_bridge.cpp)
    target_include_directories(bridge_test PRIVATE ${_sdk}/wasm ${_sdk}/profiles ${CMAKE_CURRENT_SOURCE_DIR})
    set_source_files_properties(bridge_test.cpp PROPERTIES COMPILE_OPTIONS "-Wno-unknown-warning-option;-frounding-math;-Wno-format-truncation;-Wno-format;-Wno-restrict;-Wno-stringop-truncation")
    target_link_libraries(bridge_test PRIVATE rac::script)
    add_test(NAME bridge COMMAND bridge_test ${_mod})
else()
    message(WARNING "tests/script: ${WASM_CC} does not target wasm32: the mod is not built, the test not added")
endif()
