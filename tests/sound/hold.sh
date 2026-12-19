#!/bin/bash
# tests/sound/hold.sh <engine tree> <rac1|rac3> <iso>: a form's streams held while the mirror plays alone (hold_test.cpp): the stall
# silent, no edge at its start or end. rac3's form is also RAC2's and Deadlocked's (iop=rac3).
#   SAN=thread|address,undefined   with a sanitizer
set -euo pipefail
E=$(realpath "$1"); here=$(dirname "$(realpath "$0")"); snd=$E/src/rac/sound/989snd
W=$(mktemp -d "${TMPDIR:-/tmp}/hold.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
case $2 in
rac1) n=1 form=$E/src/rac/ps2/forms/iop/rac1 ns=rac1 ;;
rac3) n=3 form=$E/src/rac/ps2/forms/iop/rac3 ns=rac3 ;;
*) echo "which form?"; exit 2 ;;
esac
${CXX:-g++} -std=c++20 -O2 -g -w ${SAN:+-fsanitize=$SAN} -DRAC_PS2_NS=$ns -DSTREAMS_GAME=$n '-DSTREAMS_HEADER=<rac/ps2/snd989_stream.h>' -I"$here/stub" \
    -I"$form" -I"$E/src" -I"$snd" "$here/hold_test.cpp" "$form/snd989_stream.cpp" "$snd"/game/sound/989snd/*.cpp "$snd"/game/sound/common/*.cpp \
    -lpthread -o "$W/t"
"$W/t" "$3" 2> "$W/err" || { /usr/bin/tail -n 5 "$W/err"; exit 1; }
