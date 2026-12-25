#!/bin/bash
# tests/ps2/run.sh <engine tree> [a real 989snd bank ...]: the PS2 runtime's bounds, with no game and no game data (seconds).
set -uo pipefail
E=$(realpath "$1")/src; shift; here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/ps2.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
CXX=${CXX:-g++}; F="-std=c++20 -O1 -g -Wall -Wextra -frounding-math -ffp-contract=off -fno-strict-aliasing -fsanitize=address,undefined -I$E"
bad=0
$CXX $F "$here/gs_snapshot_test.cpp" -o "$W/gs" && "$W/gs" || bad=1
$CXX $F "$here/snd989_bank_test.cpp" -o "$W/bank" && "$W/bank" "$@" || bad=1
cat > "$W/rac_game_config.h" <<CFG
#define RAC_GAME_NAMESPACE t
#define RAC_GAME_ENV_PREFIX "RAC9_"
#define RAC_GAME_NAME "t"
#define RAC_GAME_APP_NAME "t"
CFG
for form in rac3: rac1:-DRAC_PS2_EE_SESSION=1; do
    echo "# the form of ${form%%:*}"
    if $CXX $F -I"$W" -DRAC_PS2_NS=t ${form#*:} "$here/ee_memory_test.cpp" "$E/rac/ps2/ee_memory.cpp" "$here/stubs.cpp" -ldl -o "$W/mem"; then
        "$W/mem" 2>"$W/err" || { bad=1; grep -vE '^\[EE Memory\]' "$W/err" | head -12; }
        # (the whole reserved range in use: nothing after it but what the engine set apart)
        [[ $form != rac1* ]] || RAC9_SESSION_RAM_MB=64 "$W/mem" 2>"$W/err" || { bad=1; grep -vE '^\[EE Memory\]' "$W/err" | head -12; }
    else bad=1; fi
done
echo "# the VU's MAX / MINI, rac3's interpreter and rac1's"
for form in 0 1; do
    $CXX $F -Wno-unused-variable -I"$W" -DRAC_PS2_NS=t '-DRAC_PS2_ENV_PREFIX="RAC9_"' -DRAC_KNOB_VU_INTERP=$form "$here/vu_minmax_test.cpp" "$E"/rac/ps2/vu_{interpreter,xgkick}.cpp -o "$W/minmax" &&
        "$W/minmax" || bad=1
done
echo "# the memory card"
mkdir "$W/card" "$W/other"
$CXX $F -I"$W" -DRAC_PS2_NS=t "$here/memcard_test.cpp" "$E/rac/ps2/memcard.cpp" "$E/rac/ps2/ee_memory.cpp" "$here/stubs.cpp" -ldl -o "$W/mc" &&
    "$W/mc" "$W" 2>"$W/err" || { bad=1; grep -vE '^\[EE Memory\]' "$W/err" | head -12; }
echo "# the texture snapshots' bound (the form of rac3's GS)"
G=$E/rac/ps2/forms
if $CXX $F -march=x86-64-v3 -I"$W" -I"$G/gs_emu/rac3" -I"$G/vu1/rac3" -I"$G/ee_hw/rac3" -DRAC_PS2_NS=t "$here/gs_tex_snaps_test.cpp" "$G/gs_emu/rac3/gs_emu.cpp" \
    "$E/rac/ps2/ee_memory.cpp" "$here/stubs.cpp" -ldl -lpthread -o "$W/snaps"; then
    for limits in 16:64 1000:1 65536:512; do  # (snapshots:MB; the last the default)
        RAC9_TEX_SNAPS=${limits%:*} RAC9_TEX_SNAPS_MB=${limits#*:} RAC9_TEX_ABSENT_PX=32768 "$W/snaps" 2>"$W/err" || { bad=1; grep -vE '^\[EE Memory\]' "$W/err" | head -12; }
    done
else bad=1; fi
echo "# the program ending during a movie"
if av=$(pkg-config --cflags --libs libavcodec libavutil 2>/dev/null); then
    $CXX $F -I"$W" -DRAC_PS2_NS=t -DRAC_PS2_ENV_PREFIX='"RAC9_"' -DRAC_PS2_MOVIE_AVCODEC=1 "$here/movie_exit_test.cpp" "$E/rac/ps2/movie_hw.cpp" -pthread $av -o "$W/movie" &&
        "$W/movie" 2>"$W/err" || { bad=1; head -20 "$W/err"; }
else echo "not checked: no libavcodec here"; fi
exit $bad
