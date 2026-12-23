#!/bin/bash
# tests/gs/run_scene_marker.sh <engine tree> <volk-src> <Vulkan headers include> <rac2's src/render/vk/shaders> [<GPU index>]: a scene of
# the game's own inside the GS core's picture (scene_marker.cpp). rac2's GS shaders are read there, nothing is written. With the
# validation layer on (VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation) an error of the layer fails the run.
set -euo pipefail
E=$(realpath "$1")/src; V=$(realpath "$2"); H=$(realpath "$3"); G=$(realpath "$4"); here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/scene_marker.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
python3 "$E/rac/gs_gpu/facade_shaders.py" "$G" "$W/fsh"
for s in gs.vert gs.frag gs_early.frag gs_fetch.frag gs_dst.frag mrp_gs.vert mrp_gsz.vert; do glslc --target-env=vulkan1.2 -O "$W/fsh/$s" -o "$W/$s.spv"; done
scene() { glslc --target-env=vulkan1.2 -O "${@:3}" "$E/rac/scene/shaders/$1" -o "$W/$2.spv"; }
scene world.vert world.vert; scene world.frag world.frag; scene world.frag world_cutout.frag -DCUTOUT; scene world.frag world_fringe.frag -DFRINGE
scene world.vert terrain.vert -DTERRAIN; scene world.vert stand_in.vert -DSTAND_IN
mkdir "$W/cfg" "$W/one" "$W/two"; echo '#define RAC_GAME_ENV_PREFIX "RAC2_"' > "$W/cfg/rac_game_config.h"
C="${CXX:-g++} -std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Werror -I$E -I$W/cfg -I$V -I$H -DVK_NO_PROTOTYPES -DRAC_GPU_VK_STANDALONE"
${CC:-cc} -O1 -I"$H" -DVK_NO_PROTOTYPES -c "$V/volk.c" -o "$W/volk.o"
$C "$here/scene_marker.cpp" "$E"/rac/gs_gpu/{gs_core,gs_hooks,gs_facade_device}.cpp "$E"/rac/gs/{gs_replica,gs_raster}.cpp \
    "$E"/rac/scene/{world_cull,world_renderer}.cpp "$E/rac/vk/gpu_vk_device.cpp" "$W/volk.o" -o "$W/t" -ldl -lpthread
rc=0
"$W/t" "$W" "${5:-0}" "$W/one" > "$W/out" 2>&1 || rc=$?
RAC2_MRP_OUTPUT=1024x896 "$W/t" "$W" "${5:-0}" "$W/two" >> "$W/out" 2>&1 || rc=$?
cat "$W/out"
! grep -q 'Validation Error' "$W/out" || rc=1
exit $rc
