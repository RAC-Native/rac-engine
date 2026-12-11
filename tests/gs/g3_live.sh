#!/bin/sh
# docs/gs.md section 12, G3 step 2: the engine's GS objects for a scratch rac2-boot (tests/gs/g3_live.cpp), and the CMake
# option that links them in.
#   tests/gs/g3_live.sh <out dir>
# Then, in a scratch copy of rac2 (git archive of 9883cd7, never its checkout) with tests/gs/g3_live.patch applied:
#   cmake -DG3_LIVE_OBJECTS="$(cat <out dir>/objects)" ...; build rac2-boot; run it with RAC2_GS_THREAD=0, RAC2_RENDERER=replica,
#   RAC2_GPU_GS=1 and g3_live.cpp's G3_LIVE_* (the facade's shaders: run_g2b.sh's fsh, kept with SCRATCH).
# rac2 links the Vulkan loader itself (no volk): the engine's device is compiled against the loader's prototypes, through a
# volk.h of three no-op functions.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
engine=$(cd "$here/../.." && pwd)
w=$(mkdir -p "$1" && cd "$1" && pwd)
CXX=${CXX:-clang++}
mkdir -p "$w/cfg" "$w/shim" "$w/o"
echo '#define RAC_GAME_ENV_PREFIX "G3E_"' > "$w/cfg/rac_game_config.h"  # (the engine's core: its own env, G3E_DUMP_PICTURE ...)
cat > "$w/shim/volk.h" <<'EOF'
#pragma once
#include <vulkan/vulkan.h>
inline VkResult volkInitialize() { return VK_SUCCESS; }
inline void volkLoadInstance(VkInstance) {}
inline void volkLoadDevice(VkDevice) {}
EOF
# (rac2's options: tests/build/rac2.cmake's RAC_GAME_REQUIRED_OPTIONS)
opts="-std=c++20 -O2 -g -ffp-contract=off -fno-strict-aliasing -frounding-math -DNDEBUG -Wall -Wextra -I$engine/src -I$w/cfg -I$w/shim"
objs=""
for f in gs/gs_replica gs/gs_raster gs_gpu/gs_core gs_gpu/gs_hooks gs_gpu/gs_facade_device vk/gpu_vk_device; do
    o="$w/o/$(basename "$f").o"
    nice $CXX $opts -Werror -DRAC_GPU_VK_STANDALONE -c "$engine/src/rac/$f.cpp" -o "$o"
    objs="$objs;$o"
done
nice $CXX $opts -Wno-missing-field-initializers -DRAC_GPU_VK_STANDALONE -c "$here/g3_live.cpp" -o "$w/o/g3_live.o"
echo "${objs#;};$w/o/g3_live.o" > "$w/objects"
echo "g3_live: $(cat "$w/objects")"
