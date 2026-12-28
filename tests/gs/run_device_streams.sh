#!/bin/bash
# tests/gs/run_device_streams.sh <engine tree> <volk-src> <Vulkan headers include> <rac2's src/render/vk/shaders> [<Vulkan GPU index>
# [<Direct3D 12 adapter index>]]: 120 random GS scenes through the engine's replica and GS core (device_streams.cpp), a hash of the GS's
# memory a scene. With DXC set they are drawn on Vulkan and on Direct3D 12 (tests/gpu_d3d12/build.sh; CXX is then the compiler for
# Windows and VK_CXX the one for Vulkan's program), and the two lists must be the same; else on Vulkan alone, the list printed.
# On Windows both are the same: VK_CXX unset takes CXX, and volk and the headers come from a game's build/_deps. Elsewhere give two of
# one family (clang++ for both, say): the scenes follow the order a compiler evaluates a call's arguments in (g2_streams.h).
set -euo pipefail
E=$(realpath "$1")/src; V=$(realpath "$2"); H=$(realpath "$3"); G=$(realpath "$4"); here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/device_streams.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
python3 "$E/rac/gs_gpu/facade_shaders.py" "$G" "$W/fsh"
for s in gs.vert gs.frag gs_early.frag gs_fetch.frag gs_dst.frag; do glslc --target-env=vulkan1.2 -O "$W/fsh/$s" -o "$W/$s.spv"; done
mkdir "$W/cfg"; echo '#define RAC_GAME_ENV_PREFIX "RAC2_"' > "$W/cfg/rac_game_config.h"
units=("$here/device_streams.cpp" "$E"/rac/gs_gpu/{gs_core,gs_hooks,gs_facade_device}.cpp "$E"/rac/gs/{gs_replica,gs_raster}.cpp)
sys=(-lpthread); [ "${OS:-}" = Windows_NT ] || sys+=(-ldl)
vkcxx=${VK_CXX:-${CXX:-$(command -v g++ || command -v clang++)}}
$vkcxx -x c -O1 -I"$H" -DVK_NO_PROTOTYPES -c "$V/volk.c" -o "$W/volk.o"
$vkcxx -std=c++20 -O2 -ffp-contract=off -fno-strict-aliasing -Wall -Wextra -Werror -I"$E" -I"$W/cfg" -I"$V" -I"$H" -DVK_NO_PROTOTYPES \
    -DRAC_GPU_VK_STANDALONE "${units[@]}" "$E/rac/vk/gpu_vk_device.cpp" "$W/volk.o" -o "$W/streams_vk" "${sys[@]}"
cd "$W"
./streams_vk . "${5:-0}" 60 2 2> vulkan.log | tr -d '\r' > vulkan.txt
if [ -z "${DXC:-}" ]; then cat vulkan.txt; exit 0; fi
. "$here/../gpu_d3d12/build.sh"
d3d12_program "$E/.." "$W/streams_d3d12.exe" "${units[@]}" -I"$W/cfg" -fno-strict-aliasing -- "$W"/*.spv
${RUN:-} ./streams_d3d12.exe . "${6:-0}" 60 2 2> d3d12.log | tr -d '\r' > d3d12.txt
n=$(grep -c . vulkan.txt); same=$(grep -cFxf vulkan.txt d3d12.txt || true)
diff vulkan.txt d3d12.txt > diff.txt || true
grep -h '^\[streams\] on' vulkan.log d3d12.log || true
head -20 diff.txt
if [ "$n" -ne 120 ] || [ -s diff.txt ]; then echo "[streams] FAILED: $same of $n scenes the same"; exit 1; fi
echo "[streams] passed: $same of $n scenes the same on Vulkan and Direct3D 12"
