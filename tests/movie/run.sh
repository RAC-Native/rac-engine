#!/bin/bash
# tests/movie/run.sh <rac3|deadlocked> <the game's sources> <a build's _deps> <iso, of any of the four games> [<GPU index, or -> [<movies at most>]]
# rac/movie on the movies of a game's disc, against the stand-in the games play them with (compare.cpp). MOVIE_BIN=<file>: the program is
# kept there and not run. The game is only read.
set -euo pipefail
game=$1 dir=$(realpath "$2") deps=$(realpath "$3") iso=$4 gpu=${5:--} most=${6:-}
here=$(dirname "$(realpath "$0")"); engine=$(realpath "$here/../..")
W=$(mktemp -d "${TMPDIR:-/tmp}/movie.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
cmake -S "$engine/tests/build" -B "$W" -DGAME="$game" -DGAME_DIR="$dir" -DDEPS_DIR="$deps" "-DMODULES=scene;movie;platform" -DNO_GL=ON > "$W/log"
cmake --build "$W" -j 2 >> "$W/log" 2>&1 || { tail -30 "$W/log"; exit 1; }
! grep 'warning:' "$W/log" || exit 1
form=$engine/src/rac/ps2
I="-I$engine/src -I$deps/volk-src -I$deps/vulkan_headers-src/include"
D="-DVK_NO_PROTOTYPES -DRAC_GPU_VK_STANDALONE -DGAME_NS=rac1 -DRAC_PS2_NS=rac1 -DRAC_PS2_ENV_PREFIX=\"RAC1_\" -DRAC_PS2_MOVIE_AVCODEC"
echo '#define RAC_GAME_ENV_PREFIX "RAC1_"' > "$W/rac_game_config.h"
lib() { find "$W" -name "librac_$1.a"; }
${CC:-cc} -O1 $I -DVK_NO_PROTOTYPES -c "$deps/volk-src/volk.c" -o "$W/volk.o"
${CXX:-g++} -std=c++20 -O2 -w -I"$W" $I $D "$here/compare.cpp" "$form/movie_hw.cpp" "$engine/src/rac/vk/gpu_vk_device.cpp" "$W/volk.o" $(lib movie) $(lib scene_shaders) $(lib scene) $(lib platform) \
    $(pkg-config --cflags --libs libavcodec libavutil) -o "$W/compare" -ldl -pthread
if [ -n "${MOVIE_BIN:-}" ]; then cp "$W/compare" "$MOVIE_BIN"; exit 0; fi
"$W/compare" "$iso" "$gpu" $most
