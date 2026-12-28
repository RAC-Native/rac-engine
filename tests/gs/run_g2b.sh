#!/bin/sh
# docs/gs.md, G2b: the GS on the GPU against its reference (tests/gs/g2b_core.cpp). rac2's runtime/ and src/ are taken by git archive
# from its checkout (read only: never built there, never written); its shaders compiled with glslc as its build does.
#   tests/gs/run_g2b.sh [<rac2 checkout> [<commit> [<scenes> [<seeds>]]]]
# Env: CXX (g++), CC (cc), SCRATCH (a directory of its own; default a temporary one, removed after), RAC2_GPU (the device: part of
# its name; default the first with Vulkan 1.3), VOLK (volk's source), VK_HEADERS (the Vulkan headers' include directory): as
# tests/gpu_vk/run.sh takes them (default rac1's fetched ones, ../rac1-native-game-dev/build/_deps).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
engine=$(cd "$here/../.." && pwd)
rac2=${1:-$engine/../rac2-native-game}
commit=${2:-9883cd7}
scenes=${3:-100}
seeds=${4:-2}
CXX=${CXX:-g++}
deps=$engine/../rac1-native-game-dev/build/_deps
VOLK=$(realpath "${VOLK:-$deps/volk-src}")
VK_HEADERS=$(realpath "${VK_HEADERS:-$deps/vulkan_headers-src/include}")
if [ -n "${SCRATCH:-}" ]; then
    w=$SCRATCH
    mkdir -p "$w"
else
    w=$(mktemp -d)
    trap 'rm -rf "${w:?}"' EXIT
fi
rm -rf "${w:?}/rac2" "${w:?}/spv" "${w:?}/fsh" && mkdir -p "$w/rac2" "$w/spv" "$w/o"
git -C "$rac2" archive "$commit" runtime src | tar -x -C "$w/rac2"
# (rac2_facade_device.cpp compiles the engine's device against rac2's gs_core.h: a rac2 from before the AO's other modes has a GsAo
# without `shader`, engine 0.1.25's. The copy gets it, MXAO: the one it had)
for f in $(grep -rl '^struct GsAo {' "$w/rac2/src" || true); do
    sed -n '/^struct GsAo {/,/^};/p' "$f" | grep -q '\bshader\b' || sed -i 's/^struct GsAo {/&\n    int shader = 5;/' "$f"
done
for f in "$w"/rac2/src/render/vk/shaders/*.vert "$w"/rac2/src/render/vk/shaders/*.frag "$w"/rac2/src/render/vk/shaders/*.comp; do
    glslc --target-env=vulkan1.2 -O -mfmt=num "$f" -o "$w/spv/$(basename "$f").spv.inc"
done
# (rac2 since 6f99b2a: the GS fragment shaders a second time without the CLUT, cmake/spirv.cmake's NOPAL_SOURCES)
if grep -q 'nopal.spv.inc' "$w/rac2/src/render/vk/vk_gs_device.cpp"; then
    for f in gs.frag gs_early.frag gs_simple.frag gs_simple_early.frag gs_fetch.frag gs_dst.frag; do
        glslc --target-env=vulkan1.2 -O -mfmt=num -DNO_PAL "$w/rac2/src/render/vk/shaders/$f" -o "$w/spv/$f.nopal.spv.inc"
    done
fi
python3 "$here/../../src/rac/gs_gpu/facade_shaders.py" "$w/rac2/src/render/vk/shaders" "$w/fsh"
for f in gs.vert gs.frag gs_early.frag gs_fetch.frag gs_dst.frag mrp_gs.vert mrp_gsz.vert tie.vert mrp_tie.vert mrp_tie_inst.vert mrp_tfrag.comp gs_simple.frag gs_simple_early.frag \
         mrp_ao.vert mrp_mxao_pyr.frag mrp_mxao.frag mrp_ao_blur.frag; do
    [ -f "$w/fsh/$f" ] || continue  # (the AO's: a rac2 with it)
    glslc --target-env=vulkan1.3 -O "$w/fsh/$f" -o "$w/fsh/$f.spv"
done
# (rac2's options: tests/build/rac2.cmake's RAC_GAME_REQUIRED_OPTIONS)
opts="-std=c++20 -O2 -ffp-contract=off -fno-strict-aliasing -frounding-math -DNDEBUG"
inc="-I$w/rac2 -I$w/rac2/src -I$engine/src -I$w/spv -I$VOLK -I$VK_HEADERS -DVK_NO_PROTOTYPES -include volk.h"
objs=""
for f in runtime/gs/gs_emu.cpp runtime/gs/gs_raster.cpp src/render/gs/gs_core.cpp src/render/vk/vk_gs_device.cpp src/render/vk/vk_tfrag.cpp; do
    o="$w/o/rac2_$(basename "$f" .cpp).o"
    nice $CXX $opts $inc -c "$w/rac2/$f" -o "$o"
    objs="$objs $o"
done
for f in rac2_stubs rac2_core_stubs; do
    nice $CXX $opts $inc -c "$here/$f.cpp" -o "$w/o/$f.o"
    objs="$objs $w/o/$f.o"
done
nice ${CC:-cc} -O1 -I"$VK_HEADERS" -DVK_NO_PROTOTYPES -c "$VOLK/volk.c" -o "$w/o/volk.o"
nice $CXX $opts -Wall -Wextra -Werror -I"$engine/src" $inc -DRAC_GPU_VK_STANDALONE -c "$engine/src/rac/vk/gpu_vk_device.cpp" -o "$w/o/gpu_vk_device.o"
mkdir -p "$w/cfg" && echo '#define RAC_GAME_ENV_PREFIX "RAC2_"' > "$w/cfg/rac_game_config.h"  # (the engine's: rac2's prefix)
nice $CXX $opts -Wall -Wextra -I"$engine/src" -I"$w/cfg" $inc -DRAC_GPU_VK_STANDALONE -c "$here/rac2_facade_device.cpp" -o "$w/o/facade_device.o"
for f in gs_core gs_hooks gs_facade_device; do  # (the engine's core: its replica's objects too)
    nice $CXX $opts -Wall -Wextra -Werror -I"$engine/src" -I"$w/cfg" -I"$VOLK" -I"$VK_HEADERS" -DVK_NO_PROTOTYPES -c "$engine/src/rac/gs_gpu/$f.cpp" -o "$w/o/e_$f.o"
done
for f in gs_replica gs_raster; do
    nice $CXX $opts -Wall -Wextra -Werror -I"$engine/src" -I"$w/cfg" -c "$engine/src/rac/gs/$f.cpp" -o "$w/o/e_$f.o"
done
nice $CXX $opts -Wall -Wextra -Wno-missing-field-initializers -I"$engine/src" -I"$w/cfg" $inc -DRAC_GPU_VK_STANDALONE -c "$here/g2b_core.cpp" -o "$w/o/g2b.o"
nice $CXX -o "$w/g2b" "$w/o/g2b.o" "$w/o/facade_device.o" "$w"/o/e_*.o "$w/o/gpu_vk_device.o" "$w/o/volk.o" $objs -ldl -lpthread
"$w/g2b" "$w/fsh" "$scenes" "$seeds"
