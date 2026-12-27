#!/bin/bash
# tests/gx2/build.sh <CafeGLSL's glslcompiler> <out dir>: world_gx2_test.rpx, for a Wii U (devkitPPC + wut), its shaders in it; for Cemu 2.6 with
# CEMU=1 (split_bursts.py)
set -euo pipefail
here=$(dirname "$(realpath "$0")"); E=$(realpath "$here/../.."); G=$(realpath "$1"); mkdir -p "$2"; O=$(realpath "$2")
: "${DEVKITPRO:=/opt/devkitpro}"; K=$DEVKITPRO/devkitPPC/bin/powerpc-eabi; T=$DEVKITPRO/wut
python3 "$E/tools/gx2/gx2_shaders.py" --glslc "$G" --out "$O/shaders"
if [ -n "${CEMU:-}" ]; then
    for f in "$O"/shaders/world_*vert.gsh; do python3 "$here/split_bursts.py" "$f" "$f.split" && mv "$f.split" "$f"; done
fi
{
    echo '.section .rodata'
    for n in world_vert world_frag world_cutout_frag world_fringe_frag world_terrain_vert world_stand_in_vert world_still_vert; do
        printf '.balign 256\n.global blob_%s, blob_%s_end\nblob_%s: .incbin "%s"\nblob_%s_end:\n' $n $n $n "$O/shaders/$n.gsh" $n
    done
} > "$O/blobs.S"
M="-mcpu=750 -meabi -mhard-float -ffunction-sections -fdata-sections -DESPRESSO -D__WIIU__ -D__WUT__"
C="$K-g++ -std=c++20 -O2 -Wall -Wextra $M -Dthread_local= -ffp-contract=off -I$E/src -isystem $T/include"  # (an .rpx has no thread-local memory)
for f in src/rac/scene/world_cull.cpp src/rac/scene/world_renderer.cpp src/rac/scene/world_still.cpp src/rac/gx2/gpu_gx2_device.cpp tests/gx2/world_gx2_test.cpp; do
    $C -c "$E/$f" -o "$O/$(basename "$f" .cpp).o" &
done
wait
$K-gcc $M -c "$O/blobs.S" -o "$O/blobs.o"
$K-g++ $M -specs="$T/share/wut.specs" -Wl,--gc-sections "$O"/{world_gx2_test,world_cull,world_renderer,world_still,gpu_gx2_device,blobs}.o -L"$T/lib" -lwut -lm -o "$O/world_gx2_test.elf"
cp "$O/world_gx2_test.elf" "$O/stripped.elf"; $K-strip -g "$O/stripped.elf"
"$DEVKITPRO/tools/bin/elf2rpl" "$O/stripped.elf" "$O/world_gx2_test.rpx" > /dev/null; rm "$O/stripped.elf"
ls -la "$O/world_gx2_test.rpx"
