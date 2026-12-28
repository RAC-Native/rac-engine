#!/bin/bash
# tests/gs/run_caches.sh <engine tree> <volk-src> <Vulkan headers include> <rac2's src/render/vk/shaders> [<GPU index>]: the GS caches'
# bounds (caches.cpp). rac2's GS shaders are read there, nothing is written. The core's pool twice: giving images back after 30 serials,
# and never; the same pictures, and in the first run nothing left of the sizes no longer drawn. With the validation layer on
# (VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation) an error of the layer fails the run. Env: CXX, CC, SANITIZE (more compile options, as
# -fsanitize=address), KEEP (a directory the first run's pictures and both outputs are copied to).
set -euo pipefail
E=$(realpath "$1")/src; V=$(realpath "$2"); H=$(realpath "$3"); G=$(realpath "$4"); here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/gs_caches.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
python3 "$E/rac/gs_gpu/facade_shaders.py" "$G" "$W/fsh"
for s in gs.vert gs.frag gs_early.frag gs_fetch.frag gs_dst.frag; do glslc --target-env=vulkan1.2 -O "$W/fsh/$s" -o "$W/$s.spv"; done
mkdir "$W/cfg" "$W/short" "$W/never"; echo '#define RAC_GAME_ENV_PREFIX "RAC2_"' > "$W/cfg/rac_game_config.h"
C="${CXX:-g++} -std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Werror -I$E -I$W/cfg -I$V -I$H -DVK_NO_PROTOTYPES -DRAC_GPU_VK_STANDALONE ${SANITIZE:-}"
${CC:-cc} -O1 -I"$H" -DVK_NO_PROTOTYPES -c "$V/volk.c" -o "$W/volk.o"
$C "$here/caches.cpp" "$E"/rac/gs_gpu/{gs_core,gs_hooks,gs_facade_device}.cpp "$E"/rac/gs/{gs_replica,gs_raster}.cpp \
    "$E/rac/vk/gpu_vk_device.cpp" "$W/volk.o" -o "$W/t" -ldl -lpthread
rc=0
export RAC2_GPU_STATS=1
RAC2_TEX_POOL_AGE=30 "$W/t" "$W" "${5:-0}" "$W/short" > "$W/out.short" 2>&1 || rc=$?
RAC2_TEX_POOL_AGE=1000000 "$W/t" "$W" "${5:-0}" "$W/never" > "$W/out.never" 2>&1 || rc=$?
grep '^\[caches\]' "$W/out.short" || tail -n 20 "$W/out.short"
grep -ho 'Validation Error: \[ [^]]*\]' "$W"/out.* | sort | uniq -c | grep . && rc=1
# (the pool's memory at vsync 960, the end of the one size: the 16th line, one a second)
pooled() { grep -o 'pooled [0-9]* ([0-9]* KB' "$1" | sed -n 16p | sed 's/.*(\([0-9]*\) KB/\1/'; }
s=$(pooled "$W/out.short"); n=$(pooled "$W/out.never")
echo "[caches] pooled after the sizes no longer drawn: $s KB given back, $n KB never"
[ "$((4 * ${s:-99999}))" -lt "${n:-0}" ] || { echo "[caches] the pool: FAILED"; rc=1; }
k=$(ls "$W/short" | wc -l)
[ "$k" -gt 10 ] && diff -rq "$W/short" "$W/never" && echo "[caches] $k pictures the same" || { echo "[caches] the pictures: FAILED"; rc=1; }
# (room: the same frames in memory enough for all of them and in a sixth of it: the same pictures, every target made)
mkdir "$W/room" "$W/tight"
RAC2_TEX_MB=100000 "$W/t" "$W" "${5:-0}" "$W/room" 8000 > "$W/out.room" 2>&1 || rc=$?
"$W/t" "$W" "${5:-0}" "$W/tight" "${ROOM_MB:-160}" > "$W/out.tight" 2>&1 || rc=$?
grep -h '^\[caches\]' "$W/out.room" "$W/out.tight"
grep -ho 'Validation Error: \[ [^]]*\]' "$W"/out.{room,tight} | sort | uniq -c | grep . && rc=1
grep -h 'could not be made' "$W"/out.{room,tight} | sort | uniq -c | grep . && { echo "[caches] room: FAILED"; rc=1; }
k=$(ls "$W/tight" | wc -l)
[ "$k" -gt 3 ] && diff -rq "$W/room" "$W/tight" && echo "[caches] $k pictures the same in little memory" || { echo "[caches] room, the pictures: FAILED"; rc=1; }
# (textures: the TEX0s of a game that uses more of them a frame than the replica may hold, and with room for all: as many in the core, the
# same pictures)
mkdir "$W/all" "$W/few"
"$W/t" "$W" "${5:-0}" "$W/all" textures > "$W/out.all" 2>&1 || rc=$?
RAC2_TEX_SNAPS=64 "$W/t" "$W" "${5:-0}" "$W/few" textures > "$W/out.few" 2>&1 || rc=$?
grep -h '^\[caches\]' "$W/out.all" "$W/out.few"
grep -ho 'Validation Error: \[ [^]]*\]' "$W"/out.{all,few} | sort | uniq -c | grep . && rc=1
k=$(ls "$W/few" | wc -l)
[ "$k" -gt 3 ] && diff -rq "$W/all" "$W/few" && echo "[caches] $k pictures the same with few TEX0s held" || { echo "[caches] textures, the pictures: FAILED"; rc=1; }
# (ring: the same textures loaded again at other addresses, by content wherever they are and as before: the same pictures)
mkdir "$W/any" "$W/at"
"$W/t" "$W" "${5:-0}" "$W/any" ring > "$W/out.any" 2>&1 || rc=$?
RAC2_TEX_CONTENT_AT=1 "$W/t" "$W" "${5:-0}" "$W/at" ring > "$W/out.at" 2>&1 || rc=$?
grep -h '^\[caches\]' "$W/out.any" "$W/out.at"
grep -ho 'Validation Error: \[ [^]]*\]' "$W"/out.{any,at} | sort | uniq -c | grep . && rc=1
k=$(ls "$W/any" | wc -l)
[ "$k" -gt 3 ] && diff -rq "$W/any" "$W/at" && echo "[caches] $k pictures the same whatever the slot" || { echo "[caches] ring, the pictures: FAILED"; rc=1; }
[ -z "${KEEP:-}" ] || cp -r "$W/short" "$W"/out.* "$KEEP"
exit $rc
