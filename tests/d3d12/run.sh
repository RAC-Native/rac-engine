#!/bin/bash
# tests/d3d12/run.sh <build dir> [<wrapper>]: every pipeline made, then d3d12_test (CMakeLists.txt here) drawn by Vulkan, by Direct3D 12, and by Direct3D 12 with the
# indirect draws one by one and with its rings small; each checks its own picture, and the four must be the same bytes. On Windows from Git Bash or MSYS2; on
# Linux, built with MinGW, <wrapper> is what runs a Windows program: Wine with vkd3d-proton's d3d12.dll and DXVK's dxgi.dll. There
# "the command signature could not be made" is normal (a driver without VK_EXT_device_generated_commands): on Windows it is a failure.
set -euo pipefail
B=$(realpath "$1"); run=${2:-}; rc=0
T="$B/d3d12_test.exe"; [ -e "$T" ] || T="$B/d3d12_test"
cd "$B"
$run "$T" vulkan vulkan.rgba || rc=1
$run "$T" d3d12 d3d12.rgba 2>&1 | tee d3d12.log || rc=1
if [ -z "$run" ] && grep -q 'signature could not be made' d3d12.log; then echo "FAIL the indirect draws' command signature"; rc=1; fi
# (the draws whose commands go past their buffer's end: skipped and said, each kind by itself; the picture shows they are not drawn)
for m in '\] indirect draws past the end' '\] indexed indirect draws past the end'; do grep -q "$m" d3d12.log || { echo "FAIL not said: $m"; rc=1; }; done
RAC3_D3D12_NO_EI=1 WENV=RAC3_D3D12_NO_EI=1 $run "$T" d3d12 one_by_one.rgba || rc=1
# (both rings full many times inside a frame)
RAC3_D3D12_RINGS=64,256 WENV=RAC3_D3D12_RINGS=64,256 $run "$T" d3d12 small_rings.rgba 2>&1 | tee small_rings.log || rc=1
for m in 'descriptor ring was full' 'frame ring was full'; do grep -q "$m" small_rings.log || { echo "FAIL the small rings were never full ($m)"; rc=1; }; done
$run "$T" d3d12 pipelines || rc=1
# (a driver that refuses a start's pipeline: init says so and the game takes Vulkan)
if RAC3_D3D12_FAIL=pipeline WENV=RAC3_D3D12_FAIL=pipeline $run "$T" d3d12 none.rgba >refused.log 2>&1 || ! grep -q 'init: .*pipeline' refused.log; then
    echo "FAIL a refused pipeline does not stop the start"; rc=1
fi
# (the GPU chosen, here the first, refused: no other one taken in its place, the game starts Vulkan on it)
if RAC3_GPU=0 RAC3_D3D12_FAIL=chosen WENV="RAC3_GPU=0 RAC3_D3D12_FAIL=chosen" $run "$T" d3d12 none.rgba >chosen.log 2>&1 || ! grep -q 'init: no device taken' chosen.log; then
    echo "FAIL a chosen GPU refused does not stop the start"; rc=1
fi
for f in d3d12 one_by_one small_rings; do
    if cmp vulkan.rgba $f.rgba; then echo "ok   $f: the same bytes as Vulkan"; else rc=1; fi
done
[ $rc = 0 ] && echo "d3d12 tests: passed" || echo "d3d12 tests: FAILED"
exit $rc
