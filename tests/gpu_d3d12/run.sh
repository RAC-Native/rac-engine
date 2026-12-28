#!/bin/bash
# tests/gpu_d3d12/run.sh <engine tree>: the Direct3D 12 rac::gpu::Device's self-test, on every adapter, the software one included.
# DXC, CXX, RUN, D3D12_DEBUG: build.sh. Needs glslc and spirv-cross. tests/scene/run_gpu.sh and tests/gs/run_scene_marker.sh run what
# is drawn through the device (the scene, the GS core) on Direct3D 12 when DXC is set.
set -euo pipefail
E=$(realpath "$1"); here=$(dirname "$(realpath "$0")"); : "${DXC:?the path of dxc}"
. "$here/build.sh"
W=$(mktemp -d "${TMPDIR:-/tmp}/gpu_d3d12.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
for s in test.comp test.vert test.frag test_attr.vert test_indirect.comp test_dst.frag test_dst_copy.frag; do
    glslc --target-env=vulkan1.3 "$here/../gpu_vk/$s" -o "$W/$s.spv"
done
d3d12_program "$E" "$W/selftest.exe" "$here/selftest.cpp" "$here/state_check.cpp" -- "$W"/*.spv
cd "$W"
${RUN:-} ./selftest.exe .
