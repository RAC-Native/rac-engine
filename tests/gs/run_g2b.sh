#!/bin/sh
# docs/gs.md, G2b: the GS on the GPU against its reference (tests/gs/g2b_core.cpp). rac2's runtime/ and src/ are taken by git archive
# from its checkout (read only: never built there, never written); its shaders compiled with glslc as its build does.
#   tests/gs/run_g2b.sh [<rac2 checkout> [<commit> [<scenes> [<seeds>]]]]
# Env: CXX (g++), SCRATCH (a directory of its own; default a temporary one, removed after), RAC2_GPU (the device: part of its name;
# default the first with Vulkan 1.3).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
engine=$(cd "$here/../.." && pwd)
rac2=${1:-$engine/../rac2-native-game}
commit=${2:-9883cd7}
scenes=${3:-100}
seeds=${4:-2}
CXX=${CXX:-g++}
if [ -n "${SCRATCH:-}" ]; then
    w=$SCRATCH
    mkdir -p "$w"
else
    w=$(mktemp -d)
    trap 'rm -rf "${w:?}"' EXIT
fi
rm -rf "${w:?}/rac2" "${w:?}/spv" && mkdir -p "$w/rac2" "$w/spv" "$w/o"
git -C "$rac2" archive "$commit" runtime src | tar -x -C "$w/rac2"
for f in "$w"/rac2/src/render/vk/shaders/*.vert "$w"/rac2/src/render/vk/shaders/*.frag "$w"/rac2/src/render/vk/shaders/*.comp; do
    glslc --target-env=vulkan1.2 -O -mfmt=num "$f" -o "$w/spv/$(basename "$f").spv.inc"
done
# (rac2's options: tests/build/rac2.cmake's RAC_GAME_REQUIRED_OPTIONS)
opts="-std=c++20 -O2 -ffp-contract=off -fno-strict-aliasing -frounding-math -DNDEBUG"
inc="-I$w/rac2 -I$w/rac2/src -I$w/spv"
objs=""
for f in runtime/gs/gs_emu.cpp runtime/gs/gs_raster.cpp src/render/gs/gs_core.cpp src/render/vk/vk_gs_device.cpp src/render/vk/vk_headless.cpp \
         src/render/vk/vk_tfrag.cpp; do
    o="$w/o/rac2_$(basename "$f" .cpp).o"
    nice $CXX $opts $inc -c "$w/rac2/$f" -o "$o"
    objs="$objs $o"
done
for f in rac2_stubs rac2_core_stubs; do
    nice $CXX $opts $inc -c "$here/$f.cpp" -o "$w/o/$f.o"
    objs="$objs $w/o/$f.o"
done
nice $CXX $opts -Wall -Wextra $inc -c "$here/g2b_core.cpp" -o "$w/o/g2b.o"
nice $CXX -o "$w/g2b" "$w/o/g2b.o" $objs -lvulkan -lpthread
"$w/g2b" "$scenes" "$seeds"
