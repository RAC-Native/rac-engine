#!/bin/sh
# tests/formats/run.sh <rac3|deadlocked> <the game's sources> <its build's _deps> <its iso> <its assets/generated/mrp/world> <build dir>
# The engine's decoders against the game's own copies (compare.cpp), for as long as the game still has them. The game is only read.
set -e
game=$1 dir=$(realpath "$2") deps=$(realpath "$3") iso=$4 world=$5 out=$6
here=$(cd "$(dirname "$0")" && pwd)
engine=$(cd "$here/../.." && pwd)
case $game in rac3) ns=rac3 modules="ps2;io;formats" order=rows ;; deadlocked) ns=dl modules="ps2;io;formats;sound" order=blocks ;; *) echo "rac3 or deadlocked"; exit 2 ;; esac
cmake -S "$engine/tests/build" -B "$out" -DGAME="$game" -DGAME_DIR="$dir" -DDEPS_DIR="$deps" "-DMODULES=$modules" -DNO_GL=ON >/dev/null
cmake --build "$out" -j 2 >/dev/null 2>&1 || { echo "the engine does not build"; exit 1; }
lib=$out/engine
inc="-I$engine/src -I$engine/src/rac/ps2/forms/vu1/rac3 -I$engine/src/rac/ps2/forms/ee_hw/rac3 -I$engine/src/rac/ps2/forms/gs_state/rac3"
flags="-std=c++20 -O2 -frounding-math -ffp-contract=off -fno-strict-aliasing -w -DGAME_NS=$ns -DRAC_PS2_NS=$ns"
libs="$(find "$lib" -name 'librac_ps2.a') $(find "$lib" -name 'librac_formats.a') $(find "$lib" -name 'librac_io.a') $(find "$lib" -name 'librac_platform.a')"
# (the PS2 runtime's calls into the game, never reached here, stay unresolved)
link="-Wl,--unresolved-symbols=ignore-all -no-pie -pthread"
c++ $flags -DOWN "$here/compare.cpp" "$dir"/src/formats/wad_lz.cpp "$dir"/src/formats/level_container.cpp "$dir"/src/formats/level_core.cpp \
    "$dir"/src/formats/mrp_textures.cpp "$dir"/src/formats/world_mrp.cpp "$dir"/src/mrp/world_mrp.cpp "$dir"/src/mrp/world_assets.cpp \
    -I"$dir/src" -I"$dir" $inc $libs $link -o "$out/compare_own"
c++ $flags "$here/compare.cpp" "$dir"/src/formats/level_container.cpp -I"$dir/src" -I"$dir" $inc $libs $link -o "$out/compare_engine"
c++ $flags "$here/levels.cpp" "$dir"/src/formats/level_container.cpp -I"$dir/src" -I"$dir" $inc $libs $link -o "$out/levels"
"$out/levels" "$iso" "$world" || { echo "$game: a level is not read as it is drawn"; exit 1; }
"$out/compare_own" "$iso" "$world" "$out/own.tmp" > "$out/own.txt"
"$out/compare_engine" "$iso" "$world" "$out/engine.tmp" > "$out/engine.txt"
cut -d: -f1 "$out/own.txt" | sed 's/ [0-9]*$//' | sort | uniq -c
cmp "$out/own.txt" "$out/engine.txt" && [ -s "$out/own.txt" ] && echo "$game: the same"
# the mobys: RAC3's assets have the triangles the original program kicks, Deadlocked's are only read
[ "$game" = rac3 ] && kicks="-DKICKS $dir/src/formats/moby_mrp.cpp"
c++ $flags $kicks "$here/mobys.cpp" "$dir"/src/formats/level_container.cpp "$dir"/src/formats/wad_lz.cpp -I"$dir/src" -I"$dir" $inc $libs $link -o "$out/mobys"
"$out/mobys" "$iso" "$world/../moby" || { echo "$game: a moby class is not read as it is drawn"; exit 1; }
# the skies: only read, RAC3's and Deadlocked's
c++ $flags "$here/skies.cpp" "$dir"/src/formats/level_container.cpp -I"$dir/src" -I"$dir" $inc $libs $link -o "$out/skies"
"$out/skies" "$iso" || { echo "$game: a sky is not read"; exit 1; }
# the texels' order, which the comparison above cannot tell
c++ $flags "$here/texels.cpp" "$dir"/src/formats/level_container.cpp -I"$dir/src" -I"$dir" $inc $libs $link -o "$out/texels"
"$out/texels" "$iso" $order || { echo "$game: the texels are read in another order than theirs"; exit 1; }
