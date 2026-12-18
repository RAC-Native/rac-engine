#!/bin/bash
# tests/io/compare.sh <rac1 sources> <rac2 sources> <build dir> <image>...: rac::io::IsoImage against rac1's setup's reader, rac2's
# and Deadlocked's boot file (compare.cpp), on each image. The games are only read.
set -euo pipefail
r1=$(realpath "$1"); r2=$(realpath "$2"); out=$3; shift 3
here=$(cd "$(dirname "$0")" && pwd); engine=$(cd "$here/../.." && pwd)
cmake -S "$here" -B "$out" >/dev/null && cmake --build "$out" -j 2 >/dev/null
# rac1's three functions, as they are in its setup (from iso9660_find_file to the line before `struct LevelRange`)
src=$r1/src/setup/iso_extract.cpp
mkdir -p "$out/inc"
sed -n '/^bool iso9660_find_file/,/^struct LevelRange/p' "$src" | sed '$d' | sed '/^constexpr KnownDisc/,/^};/d' > "$out/inc/rac1_iso.inc"
grep -q '^std::string iso9660_version' "$out/inc/rac1_iso.inc" || { echo "rac1's reader not found in $src"; exit 1; }
cfg=$(dirname "$(find "$out" -name rac_game_config.h | head -1)")
c++ -std=c++20 -O2 -w -I"$engine/src" -I"$cfg" -I"$out/inc" -I"$r2/src" "$here/compare.cpp" "$r2/src/formats/iso9660.cpp" \
    $(find "$out" -name 'librac_platform.a') -pthread -o "$out/compare"
"$out/compare" "$@"
