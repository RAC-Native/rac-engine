# tests/audio: the games' sound with none of their files, on Linux and Windows: the mix's limiter (rac/audio/limiter.h), the music and
# speech played from a file (rac/sound/streams.h) with VAGs made up here (tests/sound has the comparisons on a disc's):
#   cmake -S tests/audio -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-audio-test LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME audiotest)
set(RAC_GAME_APP_NAME audiotest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE audiotest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES audio sound)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(limiter_test limiter_test.cpp)
target_link_libraries(limiter_test PRIVATE rac::audio)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(limiter_test PRIVATE -frounding-math -ffp-contract=off)  # (as the games: the test changes the rounding)
endif()
add_test(NAME limiter COMMAND limiter_test)
add_executable(music_test music_test.cpp)
target_link_libraries(music_test PRIVATE rac::sound)
add_test(NAME music COMMAND music_test)
