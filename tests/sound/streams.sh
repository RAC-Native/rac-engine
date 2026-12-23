#!/bin/bash
# tests/sound/streams.sh <engine tree> <rac1|rac2|rac3|deadlocked> <iso> [<seconds> [<seed> [<a read's delay at most, us>]]]: the native streams
# (src/rac/sound/streams.h) beside those the game has now (streams_test.cpp). rac2's are its own: RAC2=<its sources>.
#   SAN=thread|address,undefined   with a sanitizer
#   STREAMS_BIN=<file>             the program is kept there and not run
set -euo pipefail
E=$(realpath "$1"); here=$(dirname "$(realpath "$0")"); snd=$E/src/rac/sound/989snd
W=$(mktemp -d "${TMPDIR:-/tmp}/streams.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
case $2 in
rac1) n=1 old=$E/src/rac/ps2/forms/iop/rac1/snd989_stream.cpp inc=$E/src/rac/ps2/forms/iop/rac1 head='<rac/ps2/snd989_stream.h>' ns=rac1 ;;
rac2) n=2 old=${RAC2:?its sources}/runtime/iop/snd989_stream.cpp inc=$W head='<runtime/iop/snd989_stream.h>' ns=rac2
    mkdir -p "$W/runtime/iop"; cp "$RAC2/runtime/iop/snd989_stream.h" "$W/runtime/iop/" ;;
rac3 | deadlocked) n=3 old=$E/src/rac/ps2/forms/iop/rac3/snd989_stream.cpp inc=$E/src/rac/ps2/forms/iop/rac3 head='<rac/ps2/snd989_stream.h>' ns=rac3 ;;
*) echo "which game?"; exit 2 ;;
esac
${CXX:-g++} -std=c++20 -O2 -g -w ${SAN:+-fsanitize=$SAN} -DRAC_PS2_NS=$ns -DSTREAMS_GAME=$n "-DSTREAMS_HEADER=$head" -I"$here/stub" -I"$inc" -I"$E/src" -I"$snd" \
    "$here/streams_test.cpp" "$old" "$E/src/rac/sound/streams.cpp" "$snd"/game/sound/989snd/*.cpp "$snd"/game/sound/common/*.cpp -lpthread -o "$W/t"
if [ -n "${STREAMS_BIN:-}" ]; then cp "$W/t" "$STREAMS_BIN"; exit 0; fi
"$W/t" "$3" "${4:-120}" ${5:+"$5"} ${6:+"$6"} 2> "$W/err" || { tail -n 5 "$W/err"; exit 1; }
