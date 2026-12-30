# tests/net: rac::net's tests (docs/online.md section 9.8). The engine is configured with a neutral test description and
# only `net`; nothing needs a game, game data or a network beyond the machine (the UDP test uses 127.0.0.1 and ::1).
#   cmake -S tests/net -B <build dir> [-DCMAKE_BUILD_TYPE=Debug] [-DSANITIZE=ON]
#   cmake --build <build dir> && ctest --test-dir <build dir> --output-on-failure
cmake_minimum_required(VERSION 3.24)
project(rac-net-tests LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
option(SANITIZE "AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)
endif()
option(FUZZ "libFuzzer's coverage in every source and net_libfuzzer (clang only)" OFF)
if(FUZZ)
    add_compile_options(-fsanitize=fuzzer-no-link)
endif()
if(SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=address,undefined)
endif()

# a neutral description: no game's values matter to net
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME nettest)
set(RAC_GAME_APP_NAME nettest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE nettest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES net world)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
foreach(t wire protocol crypto endpoint udp session lockstep late relay lan dedicated rollback punch lobby progress rooms presence pad_record pad_latency state_sync state_pack coop consent activity directory start_gate text_pad game_lobby chat chat_archive screen_codec screen_windows mp_ui game_chat world)
    add_executable(net_${t} test_${t}.cpp)
    target_link_libraries(net_${t} PRIVATE rac::net rac::world)
    target_include_directories(net_${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
    add_test(NAME net_${t} COMMAND net_${t})
endforeach()

# (a part each: their seconds are the coder's real work on pictures up to 1280x720)
add_executable(net_screen_share test_screen_share.cpp)
target_link_libraries(net_screen_share PRIVATE rac::net)
target_include_directories(net_screen_share PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
foreach(t share relay hostile often quality lines loss relay_quality first old)
    add_test(NAME net_screen_share_${t} COMMAND net_screen_share ${t})
endforeach()

# made-up datagrams, messages, state blocks and texts against every reader (fuzz_readers.cpp). -DFUZZ=ON with clang++: the same
# source for libFuzzer too, net_libfuzzer <corpus dir>, not a test (it runs until it is stopped)
add_executable(net_fuzz_readers fuzz_readers.cpp)
target_link_libraries(net_fuzz_readers PRIVATE rac::net)
target_include_directories(net_fuzz_readers PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_test(NAME net_fuzz_readers COMMAND net_fuzz_readers)
if(FUZZ)
    add_executable(net_libfuzzer fuzz_readers.cpp)
    target_compile_definitions(net_libfuzzer PRIVATE RAC_LIBFUZZER)
    target_link_libraries(net_libfuzzer PRIVATE rac::net)
    target_include_directories(net_libfuzzer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
    target_link_options(net_libfuzzer PRIVATE -fsanitize=fuzzer)
endif()
# the screen share's codec on real pictures: not a test (screen_bench.cpp)
add_executable(rac-screen-bench screen_bench.cpp)
target_link_libraries(rac-screen-bench PRIVATE rac::net)
target_include_directories(rac-screen-bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)

# two real processes over real UDP on 127.0.0.1: rac-net-play (tools/net_play), a host and a guest, the toy game played with
# Lockstep and with Rollback; their per-tick hashes must be the same (two_process.cmake). The ports differ so the two tests
# may run at once.
add_executable(rac-net-play ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/net_play/main.cpp)
target_link_libraries(rac-net-play PRIVATE rac::net)
target_include_directories(rac-net-play PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_test(NAME net_two_process_lockstep COMMAND ${CMAKE_COMMAND} "-DPLAY=${CMAKE_CROSSCOMPILING_EMULATOR};$<TARGET_FILE:rac-net-play>" -DMODE=lockstep -DPORT=47191
    -DDIR=${CMAKE_CURRENT_BINARY_DIR}/two_process -P ${CMAKE_CURRENT_SOURCE_DIR}/two_process.cmake)
add_test(NAME net_two_process_rollback COMMAND ${CMAKE_COMMAND} "-DPLAY=${CMAKE_CROSSCOMPILING_EMULATOR};$<TARGET_FILE:rac-net-play>" -DMODE=rollback -DPORT=47192
    -DDIR=${CMAKE_CURRENT_BINARY_DIR}/two_process -P ${CMAKE_CURRENT_SOURCE_DIR}/two_process.cmake)
