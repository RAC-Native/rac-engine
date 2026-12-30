#!/bin/bash
# tests/scene/run_gpu.sh <engine tree> <volk-src> <Vulkan headers include> [<GPU index> [bench]]: the world's and the objects' pixels
# on a made-up level, on one GPU (as VK_DRIVER_FILES lists them; 0 the first). Needs glslc (Vulkan 1.2's SPIR-V: 1.3's
# discard asks for a device feature). With the validation layer on
# (VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation) an error of the layer fails the run.
# With DXC set: on Direct3D 12 (tests/gpu_d3d12/build.sh; <volk-src> and <Vulkan headers include> are then not used).
set -euo pipefail
E=$(realpath "$1")/src; V=$(realpath "$2"); H=$(realpath "$3"); here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/scene_gpu.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
for s in world.vert world.frag object.vert shadow.vert shadow.frag sky.vert sky.frag effect.vert effect.frag surface.vert surface.frag surface_layers.vert surface_layers.frag ui.vert ui.frag; do glslc --target-env=vulkan1.2 -O "$E/rac/scene/shaders/$s" -o "$W/$s.spv"; done
glslc --target-env=vulkan1.2 -O -DSHINE "$E/rac/scene/shaders/world.vert" -o "$W/shine_world.vert.spv"
glslc --target-env=vulkan1.2 -O "$E/rac/scene/shaders/shine.frag" -o "$W/shine.frag.spv"
glslc --target-env=vulkan1.2 -O -DCUTOUT "$E/rac/scene/shaders/world.frag" -o "$W/world_cutout.frag.spv"
glslc --target-env=vulkan1.2 -O -DFRINGE "$E/rac/scene/shaders/world.frag" -o "$W/world_fringe.frag.spv"
glslc --target-env=vulkan1.2 -O -DTERRAIN "$E/rac/scene/shaders/world.vert" -o "$W/terrain.vert.spv"
for s in vert frag; do glslc --target-env=vulkan1.2 -O -DSPRITE "$E/rac/scene/shaders/sky.$s" -o "$W/sky_sprite.$s.spv"; done
glslc --target-env=vulkan1.2 -O -DCOVER "$E/rac/scene/shaders/shadow.vert" -o "$W/shadow_cover.vert.spv"
glslc --target-env=vulkan1.2 -O -DSTAND_IN "$E/rac/scene/shaders/world.vert" -o "$W/stand_in.vert.spv"
cut() { glslc --target-env=vulkan1.2 -O -DCUT "${@:3}" "$E/rac/scene/shaders/$1" -o "$W/$2.spv"; }
cut world.vert cut_world.vert; cut world.vert cut_terrain.vert -DTERRAIN; cut world.vert cut_stand_in.vert -DSTAND_IN; cut object.vert cut_object.vert
python3 -B - "$E" "$W" <<'PYTHON'
import pathlib, sys
sys.path.insert(0, sys.argv[1] + '/rac/look')
import look_glsl
out = pathlib.Path(sys.argv[2]) / 'rac_look'
out.mkdir()
for name, text in look_glsl.bodies(sys.argv[1]).items():
    (out / (name + '.glsl')).write_text(text)
PYTHON
lit() { glslc --target-env=vulkan1.2 -O -I "$W" -DLIT "${@:3}" "$E/rac/scene/shaders/$1" -o "$W/$2.spv"; }
lit world.vert lit_world.vert; lit world.vert lit_terrain.vert -DTERRAIN; lit world.vert lit_stand_in.vert -DSTAND_IN
lit world.frag lit_world.frag; lit world.frag lit_cutout.frag -DCUTOUT; lit world.frag lit_fringe.frag -DFRINGE
lit object.vert lit_object.vert; lit world.frag lit_object.frag -DOBJECT; lit world.frag lit_object_cutout.frag -DOBJECT -DCUTOUT; lit world.frag lit_object_fringe.frag -DOBJECT -DFRINGE
glslc --target-env=vulkan1.2 -O -DTERRAIN -DCAST "$E/rac/scene/shaders/world.vert" -o "$W/cast_terrain.vert.spv"
glslc --target-env=vulkan1.2 -O "$E/rac/scene/shaders/cast.frag" -o "$W/cast.frag.spv"
glslc --target-env=vulkan1.2 -O -DCUTOUT "$E/rac/scene/shaders/cast.frag" -o "$W/cast_cutout.frag.spv"
glslc --target-env=vulkan1.2 -O -DNEAR "$E/rac/scene/shaders/world.vert" -o "$W/world_near.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DTERRAIN "$E/rac/scene/shaders/world.vert" -o "$W/world_near_terrain.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DSTAND_IN "$E/rac/scene/shaders/world.vert" -o "$W/world_near_stand_in.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DCUT "$E/rac/scene/shaders/world.vert" -o "$W/world_near_cut.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DCUT -DTERRAIN "$E/rac/scene/shaders/world.vert" -o "$W/world_near_cut_terrain.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DCUT -DSTAND_IN "$E/rac/scene/shaders/world.vert" -o "$W/world_near_cut_stand_in.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DLIT "$E/rac/scene/shaders/world.vert" -o "$W/world_near_lit.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DLIT -DTERRAIN "$E/rac/scene/shaders/world.vert" -o "$W/world_near_lit_terrain.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DLIT -DSTAND_IN "$E/rac/scene/shaders/world.vert" -o "$W/world_near_lit_stand_in.vert.spv"
glslc --target-env=vulkan1.2 -O -DNEAR -DSHINE "$E/rac/scene/shaders/world.vert" -o "$W/world_near_shine.vert.spv"
glslc --target-env=vulkan1.2 -O -DOBJECT "$E/rac/scene/shaders/world.frag" -o "$W/world_object.frag.spv"
glslc --target-env=vulkan1.2 -O -DOBJECT -DCUTOUT "$E/rac/scene/shaders/world.frag" -o "$W/world_object_cutout.frag.spv"
glslc --target-env=vulkan1.2 -O -DOBJECT -DFRINGE "$E/rac/scene/shaders/world.frag" -o "$W/world_object_fringe.frag.spv"
units=("$here/world_render_test.cpp" "$E"/rac/scene/{world_cull,world_renderer,world_steps,world_still,object_renderer,shadow_renderer,sky_renderer,effect_renderer,surface_renderer,ui_renderer}.cpp)
if [ -n "${DXC:-}" ]; then
    . "$here/../gpu_d3d12/build.sh"
    d3d12_program "$E/.." "$W/t.exe" "${units[@]}" -- "$W"/*.spv
    t=(${RUN:-} "$W/t.exe"); cd "$W"; at=.
else
    ${CC:-cc} -O1 -I"$H" -DVK_NO_PROTOTYPES -c "$V/volk.c" -o "$W/volk.o"
    ${CXX:-$(command -v g++ || command -v clang++)} -std=c++20 -O2 -Wall -Wextra -Werror -I"$E" -I"$V" -I"$H" -DVK_NO_PROTOTYPES -DRAC_GPU_VK_STANDALONE \
        "${units[@]}" "$E/rac/vk/gpu_vk_device.cpp" "$W/volk.o" -o "$W/t" -ldl
    t=("$W/t"); at=$W
fi
rc=0
"${t[@]}" "$at" "${4:-0}" ${5:+"$5"} > "$W/out" 2>&1 || rc=$?
cat "$W/out"
! grep -q 'Validation Error' "$W/out" || rc=1
exit $rc
