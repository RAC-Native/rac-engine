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
# (G4.3, docs/gs.md section 13) G3_MRP_RAC2=<the scratch rac2 tree>: the module built with RAC_GS_GPU_MRP=1 against rac2's MRP
# headers (tests/gs/g4/rac_gs_gpu_mrp.h), for G3_LIVE_MRP=1 -- whose engine's core draws on a device of rac2's own, its GsDevice
# taken as the module's: the two declarations must be the same but for their namespace (checked here, or no objects)
if [ -n "${G3_MRP_RAC2:-}" ]; then
    norm() { sed 's/rac::gs_gpu/NS/g; s/rac2::render/NS/g; s/rac2::mrp/NS::mrp/g' "$1" | grep -v '^ *//' |
             grep -v '^#include <rac/gs_gpu/gs_hooks.h>\|^#if !RAC_GS_GPU_MRP\|^#endif\|^namespace NS::mrp {\|^struct TfragDraw;\|^}$\|^$'; }
    norm "$engine/src/rac/gs_gpu/gs_device.h" > "$w/device.module"
    norm "$G3_MRP_RAC2/src/render/gs/gs_device.h" > "$w/device.rac2"
    if ! diff "$w/device.module" "$w/device.rac2" > "$w/device.diff"; then
        echo "g3_live: the module's GsDevice is not rac2's (G3_MRP_RAC2): $w/device.diff" >&2
        exit 1
    fi
    opts="$opts -DRAC_GS_GPU_MRP=1 -I$here/g4 -I$G3_MRP_RAC2 -I$G3_MRP_RAC2/src"
fi
objs=""
for f in gs/gs_replica gs/gs_raster gs_gpu/gs_core gs_gpu/gs_hooks gs_gpu/gs_facade_device vk/gpu_vk_device; do
    o="$w/o/$(basename "$f").o"
    nice $CXX $opts -Werror -DRAC_GPU_VK_STANDALONE -c "$engine/src/rac/$f.cpp" -o "$o"
    objs="$objs;$o"
done
nice $CXX $opts -Wno-missing-field-initializers -DRAC_GPU_VK_STANDALONE -c "$here/g3_live.cpp" -o "$w/o/g3_live.o"
echo "${objs#;};$w/o/g3_live.o" > "$w/objects"
echo "g3_live: $(cat "$w/objects")"
