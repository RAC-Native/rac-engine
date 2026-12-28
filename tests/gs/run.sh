#!/bin/sh
# docs/gs.md, G2: the engine's GS replica against rac2's (tests/gs/g2_replica.cpp). rac2's runtime/ and src/ are taken by git archive
# from its checkout at the commit rac::gs came from (read only: never built there, never written).
#   tests/gs/run.sh [<rac2 checkout> [<commit> [<scenes> [<seeds>]]]]
# Env: CXX (g++), SCRATCH (a directory of its own; default a temporary one, removed after).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
engine=$(cd "$here/../.." && pwd)
rac2=${1:-$engine/../rac2-native-game}
commit=${2:-9883cd7}
scenes=${3:-300}
seeds=${4:-4}
CXX=${CXX:-g++}
if [ -n "${SCRATCH:-}" ]; then
    w=$SCRATCH
    mkdir -p "$w"
else
    w=$(mktemp -d)
    trap 'rm -rf "${w:?}"' EXIT
fi
rm -rf "${w:?}/rac2" && mkdir -p "$w/rac2" "$w/cfg"
git -C "$rac2" archive "$commit" runtime src | tar -x -C "$w/rac2"
echo '#define RAC_GAME_ENV_PREFIX "RAC2_"' > "$w/cfg/rac_game_config.h"
# (rac2's options: tests/build/rac2.cmake's RAC_GAME_REQUIRED_OPTIONS)
opts="-std=c++20 -O2 -ffp-contract=off -fno-strict-aliasing -frounding-math -DNDEBUG"
objs=""
for f in runtime/gs/gs_emu.cpp runtime/gs/gs_raster.cpp; do
    o="$w/rac2_$(basename "$f" .cpp).o"
    nice $CXX $opts -I"$w/rac2" -I"$w/rac2/src" -c "$w/rac2/$f" -o "$o"
    objs="$objs $o"
done
nice $CXX $opts -I"$w/rac2" -I"$w/rac2/src" -c "$here/rac2_stubs.cpp" -o "$w/rac2_stubs.o"
for f in gs_replica gs_raster; do
    nice $CXX $opts -Wall -Wextra -Werror -I"$engine/src" -I"$w/cfg" -c "$engine/src/rac/gs/$f.cpp" -o "$w/rac_$f.o"
    objs="$objs $w/rac_$f.o"
done
nice $CXX $opts -Wall -Wextra -I"$engine/src" -I"$w/cfg" -I"$w/rac2" -I"$w/rac2/src" -c "$here/g2_replica.cpp" -o "$w/g2.o"
nice $CXX -o "$w/g2" "$w/g2.o" $objs "$w/rac2_stubs.o" -lpthread
"$w/g2" "$scenes" "$seeds"
# (a decode by its address too: rac2's ids, as they were)
RAC2_TEX_CONTENT_AT=1 "$w/g2" "$scenes" "$seeds"
