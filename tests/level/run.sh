#!/bin/bash
# tests/level/run.sh <rac3|deadlocked> <the game's sources> <a build's _deps> <iso> <level> <memory dump> <tables> [<GPU index> <picture.ppm>]
# rac/level on a dump of the game's memory (dump.cpp); with a GPU, its picture too. The game is only read.
set -euo pipefail
game=$1 dir=$(realpath "$2") deps=$(realpath "$3") iso=$4 level=$5 dump=$6 tables=$7 gpu=${8:-} to=${9:-}
here=$(dirname "$(realpath "$0")"); engine=$(realpath "$here/../..")
case $game in rac3) ns=rac3 ;; deadlocked) ns=dl ;; *) echo "rac3 or deadlocked"; exit 2 ;; esac
W=$(mktemp -d "${TMPDIR:-/tmp}/level.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
cmake -S "$engine/tests/build" -B "$W" -DGAME="$game" -DGAME_DIR="$dir" -DDEPS_DIR="$deps" "-DMODULES=io;scene;formats;level" -DNO_GL=ON > "$W/log"
cmake --build "$W" -j 2 >> "$W/log" 2>&1 || { tail -30 "$W/log"; exit 1; }
I="-I$engine/src -I$deps/volk-src -I$deps/vulkan_headers-src/include -I$dir/src -I$dir"
${CC:-cc} -O1 $I -DVK_NO_PROTOTYPES -c "$deps/volk-src/volk.c" -o "$W/volk.o"
lib() { find "$W" -name "librac_$1.a"; }
${CXX:-g++} -std=c++20 -O2 -w $I -DVK_NO_PROTOTYPES -DRAC_GPU_VK_STANDALONE -DGAME_NS=$ns "$here/dump.cpp" "$dir/src/formats/level_container.cpp" "$engine/src/rac/vk/gpu_vk_device.cpp" \
    "$W/volk.o" $(lib level) $(lib scene_shaders) $(lib scene) $(lib formats) $(lib io) $(lib platform) -o "$W/dump" -ldl -pthread
${CXX:-g++} -std=c++20 -O2 -w $I -DVK_NO_PROTOTYPES -DGAME_NS=$ns "$here/sea.cpp" $(lib level) $(lib scene_shaders) $(lib scene) $(lib formats) $(lib io) $(lib platform) -o "$W/sea" -ldl -pthread
"$W/sea" > "$W/sea.txt" || { cat "$W/sea.txt"; exit 1; }; cat "$W/sea.txt"
[ -z "${LEVEL_BIN:-}" ] || cp "$W/dump" "$LEVEL_BIN"  # (kept, to run it again without building)
"$W/dump" "$game" "$iso" "$level" "$dump" "$tables" ${gpu:+"$gpu" "$to"}
