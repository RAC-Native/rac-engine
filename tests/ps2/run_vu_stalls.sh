#!/bin/sh
# tests/ps2/run_vu_stalls.sh <Deadlocked's sources (its own vu_interpreter.cpp, read only)> <build dir>
set -e
dir=$1 out=$2
engine=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out"
cmake -S "$engine/tests/build" -B "$out/cfg" -DGAME=deadlocked -DGAME_DIR="$dir" -DDEPS_DIR=/none "-DMODULES=platform" -DNO_GL=ON >/dev/null
cfg=$(dirname "$(find "$out/cfg" -name rac_game_config.h | head -1)")
f="-std=c++20 -O2 -frounding-math -ffp-contract=off -fno-strict-aliasing -w"
for k in 0 1; do
    sed "s/^#define RAC_KNOB_VU_OPERAND_STALLS.*//" "$cfg/rac_game_config.h" > "$out/rac_game_config.h"
    d="-DRAC_PS2_NS=eng$k -DNS=eng$k -DSIDE=run_$([ $k = 1 ] && echo on || echo off) -DRAC_KNOB_VU_OPERAND_STALLS=$k -I$out -I$engine/src"
    c++ $f $d -DRAC_PS2_ENV_PREFIX='"DL_"' -c "$engine/src/rac/ps2/vu_interpreter.cpp" -o "$out/vi$k.o"
    c++ $f $d -DRAC_PS2_ENV_PREFIX='"DL_"' -c "$engine/tests/ps2/vu_side.cpp" -o "$out/side$k.o"
done
o="-DOWN -DNS=dl -DSIDE=run_own -I$dir -I$dir/src -I$dir/runtime/vu"
c++ $f $o -c "$dir/runtime/vu/vu_interpreter.cpp" -o "$out/vi_own.o"
c++ $f $o -c "$engine/tests/ps2/vu_side.cpp" -o "$out/side_own.o"
c++ $f "$engine/tests/ps2/vu_stalls.cpp" "$out"/*.o -Wl,--unresolved-symbols=ignore-all -no-pie -pthread -o "$out/vu_stalls"
"$out/vu_stalls"
