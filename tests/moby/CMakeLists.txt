# tests/moby: rac::moby (docs/shared-moby.md) on mobys it makes up itself (no game data):
#   cmake -S tests/moby -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# With a game's own code at hand, every call against the original, run by the EE interpreter (nothing of it is kept):
#   <build dir>/moby_test <game 1..4> <image file> <its EE address, hex> [calls] [seed]
cmake_minimum_required(VERSION 3.24)
project(rac-engine-moby-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME mobytest)
set(RAC_GAME_APP_NAME mobytest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE mobytest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES moby)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_GAME_PS2_GROUPS ee_memory ee_interp vu_interp xgkick)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(moby_test moby_test.cpp)
target_link_libraries(moby_test PRIVATE rac::moby)
foreach(_g 1 2 3 4)
    add_test(NAME moby_rac${_g} COMMAND moby_test ${_g})
endforeach()
add_test(NAME moby_accessors_1 COMMAND moby_test 1 --accessors)
add_test(NAME moby_accessors_4 COMMAND moby_test 4 --accessors)

add_executable(colour_test colour_test.cpp)
target_link_libraries(colour_test PRIVATE rac::moby)
add_test(NAME moby_colour COMMAND colour_test)

add_executable(palette_test palette_test.cpp)
target_link_libraries(palette_test PRIVATE rac::moby)
add_test(NAME moby_palette COMMAND palette_test)

add_executable(frames_test frames_test.cpp)
target_link_libraries(frames_test PRIVATE rac::moby)
add_test(NAME moby_frames COMMAND frames_test)

add_executable(record_test record_test.cpp)
target_link_libraries(record_test PRIVATE rac::moby)
add_test(NAME moby_record COMMAND record_test)

add_executable(selection_test selection_test.cpp)
target_link_libraries(selection_test PRIVATE rac::moby)
add_test(NAME moby_selection COMMAND selection_test)

add_executable(chains_test chains_test.cpp)
target_link_libraries(chains_test PRIVATE rac::moby)
add_test(NAME moby_chains COMMAND chains_test)

add_executable(masked_test masked_test.cpp)
target_link_libraries(masked_test PRIVATE rac::moby)
add_test(NAME moby_masked COMMAND masked_test)

add_executable(retire_test retire_test.cpp)
target_link_libraries(retire_test PRIVATE rac::moby)
add_test(NAME moby_retire COMMAND retire_test)

add_executable(init_test init_test.cpp)
target_link_libraries(init_test PRIVATE rac::moby)
add_test(NAME moby_init COMMAND init_test)

add_executable(spawn_test spawn_test.cpp)
target_link_libraries(spawn_test PRIVATE rac::moby)
add_test(NAME moby_spawn COMMAND spawn_test)

add_executable(anim_time_test anim_time_test.cpp)
target_link_libraries(anim_time_test PRIVATE rac::moby)
add_test(NAME moby_anim_time COMMAND anim_time_test)

add_executable(gap_test gap_test.cpp)
target_link_libraries(gap_test PRIVATE rac::moby)
add_test(NAME moby_sphere_gap COMMAND gap_test)

add_executable(world_test world_test.cpp)
target_link_libraries(world_test PRIVATE rac::moby)
add_test(NAME moby_world COMMAND world_test)

add_executable(flag_test flag_test.cpp)
target_link_libraries(flag_test PRIVATE rac::moby)
add_test(NAME moby_coll_flag8 COMMAND flag_test)

add_executable(lookup_test lookup_test.cpp)
target_link_libraries(lookup_test PRIVATE rac::moby)
add_test(NAME moby_take_hit COMMAND lookup_test)

add_executable(hit_record_test hit_record_test.cpp)
target_link_libraries(hit_record_test PRIVATE rac::moby)
add_test(NAME moby_hit_record_init COMMAND hit_record_test)

add_executable(properties_test properties_test.cpp)
target_link_libraries(properties_test PRIVATE rac::moby)
add_test(NAME moby_properties COMMAND properties_test)

add_executable(relocate_test relocate_test.cpp)
target_link_libraries(relocate_test PRIVATE rac::moby)
add_test(NAME moby_seq_relocate COMMAND relocate_test)

add_executable(private_words_test private_words_test.cpp)
target_link_libraries(private_words_test PRIVATE rac::moby)
add_test(NAME moby_private_words COMMAND private_words_test)

add_executable(group_ops_test group_ops_test.cpp)
target_link_libraries(group_ops_test PRIVATE rac::moby)
add_test(NAME moby_group_ops COMMAND group_ops_test)

add_executable(hit_list_test hit_list_test.cpp)
target_link_libraries(hit_list_test PRIVATE rac::moby)
add_test(NAME moby_hit_list COMMAND hit_list_test)

add_executable(queries_test queries_test.cpp)
target_link_libraries(queries_test PRIVATE rac::moby)
add_test(NAME moby_queries COMMAND queries_test)

add_executable(update_test update_test.cpp)
target_link_libraries(update_test PRIVATE rac::moby)
add_test(NAME moby_update COMMAND update_test)

add_executable(layers_test layers_test.cpp)
target_link_libraries(layers_test PRIVATE rac::moby)
add_test(NAME moby_layers COMMAND layers_test)

add_executable(advance_test advance_test.cpp)
target_link_libraries(advance_test PRIVATE rac::moby)
add_test(NAME moby_advance COMMAND advance_test)
