#!/bin/bash
# tests/gpu_vk/run.sh <engine tree> <volk-src> <Vulkan headers include>: the Vulkan rac::gpu::Device's self-test, built against
# the engine and run on every GPU the loader lists (VK_LOADER_DEBUG etc. as usual). Needs glslc. With
# VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation an error of the layer fails the run (as the CI's does): right pixels are not proof
# alone (a pipeline without the depth's dynamic states drew right on every driver here).
set -euo pipefail
E=$(realpath "$1")/src; V=$(realpath "$2"); H=$(realpath "$3"); here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/gpu_vk.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
for s in test.comp test.vert test.frag test_attr.vert test_indirect.comp test_dst.frag test_dst_copy.frag; do glslc --target-env=vulkan1.3 "$here/$s" -o "$W/$s.spv"; done
C="${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -I$E -I$V -I$H -DVK_NO_PROTOTYPES -DRAC_GPU_VK_STANDALONE"
${CC:-cc} -O1 -I"$H" -DVK_NO_PROTOTYPES -c "$V/volk.c" -o "$W/volk.o"
$C -c "$E/rac/vk/gpu_vk_device.cpp" -o "$W/dev.o"
$C "$here/selftest.cpp" "$W/dev.o" "$W/volk.o" -o "$W/selftest" -ldl
n=$(vulkaninfo --summary 2>/dev/null | grep -c 'deviceName' || true); [ "$n" -gt 0 ] || n=1
rc=0
for ((i = 0; i < n; i++)); do "$W/selftest" "$W" "$i" 2>&1 | tee "$W/out" || rc=1; ! grep -q 'Validation Error' "$W/out" || { echo "[gpu-selftest] the validation layer's errors above"; rc=1; }; done
exit $rc
