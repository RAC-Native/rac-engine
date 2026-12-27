#!/bin/bash
# tests/sound/run.sh <engine tree>: the sound player without a game (seconds): voices that nobody hears end as the heard ones; the
# IOP's mirror (rac3's form) with the game over x1.00 gets 60 vsyncs a second (speed_test.cpp); a line whose place on the disc holds no
# VAG is a silent one, not asked for again and again (both forms, no_vag_test.cpp).
# With banks of your own (none is in this repository):
#   SOUND_BANKS='<files>'     each played heard and unheard: the same answers
#   SOUND_RAC3=1              by RAC3's driver's rules (Deadlocked's too)
#   SOUND_RAC2=1              by RAC2's: 48 voices at most
#   SOUND_OTHER=<tree>        and by another copy of the player (the directory with game/sound in it): the same answers and sound
#                             (RAC2's older copy: how many of its answers are the same, no more)
set -euo pipefail
E=$(realpath "$1"); here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/sound.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
build() { # tree, output, flags
    local o=$2 t=$1; shift 2
    ${CXX:-g++} -std=c++20 -O2 -w "$@" -I"$t" "$here/player_test.cpp" "$t"/game/sound/989snd/*.cpp "$t"/game/sound/common/*.cpp -o "$W/$o"
}
rules=(); other=(-DSOUND_TREE_RAC1)
[ -z "${SOUND_RAC3:-}" ] || rules=(-DSOUND_RAC3) other=(-DSOUND_TREE_RAC3)
[ -z "${SOUND_RAC2:-}" ] || rules=(-DSOUND_RAC2) other=(-DSOUND_TREE_RAC2)
build "$E/src/rac/sound/989snd" ours ${rules[@]+"${rules[@]}"}
"$W/ours" voices
"$W/ours" limit
mkdir "$W/cfg"; echo '#define RAC_GAME_ENV_PREFIX "RAC3_"' > "$W/cfg/rac_game_config.h"
iop=$E/src/rac/ps2/forms/iop/rac3 snd=$E/src/rac/sound/989snd
${CXX:-g++} -std=c++20 -O2 -w -DRAC_PS2_NS=rac3 -I"$here/stub" -I"$W/cfg" -I"$iop" -I"$E/src" -I"$snd" "$here/speed_test.cpp" "$iop"/snd989_iop.cpp \
    "$iop"/snd989_stream.cpp "$snd"/game/sound/989snd/*.cpp "$snd"/game/sound/common/*.cpp -lpthread -o "$W/speed"
"$W/speed"
for f in 1 3; do
    form=$E/src/rac/ps2/forms/iop/rac$f
    ${CXX:-g++} -std=c++20 -O2 -w -DRAC_PS2_NS=rac$f -DSTREAMS_GAME=$f -I"$here/stub" -I"$W/cfg" -I"$form" -I"$E/src" -I"$snd" "$here/no_vag_test.cpp" \
        "$form"/snd989_stream.cpp "$snd"/game/sound/989snd/*.cpp "$snd"/game/sound/common/*.cpp -lpthread -o "$W/no_vag"
    "$W/no_vag" 2> /dev/null
done
[ -n "${SOUND_BANKS:-}" ] || exit 0
[ -z "${SOUND_OTHER:-}" ] || build "$(realpath "$SOUND_OTHER")" other ${rules[@]+"${rules[@]}"} "${other[@]}"
n=0 bad=0
for b in $SOUND_BANKS; do
    n=$((n + 1))
    "$W/ours" heard "$b" > "$W/a" 2> "$W/ta"; "$W/ours" unheard "$b" > "$W/b" 2> "$W/tb"
    tail -n 1 "$W/ta" >> "$W/heard"; tail -n 1 "$W/tb" >> "$W/unheard"
    [ "$(grep answers "$W/a")" = "$(grep answers "$W/b")" ] || { bad=$((bad + 1)); echo "[sound] $b: unheard, not the same answers: $(cat "$W/a" "$W/b" | tr '\n' ' ')"; }
    [ -n "${SOUND_OTHER:-}" ] || continue
    "$W/other" heard "$b" > "$W/c" 2> /dev/null
    cmp -s "$W/a" "$W/c" || { bad=$((bad + 1)); echo "[sound] $b: not the other copy's: $(cat "$W/a" "$W/c" | tr '\n' ' ')"; }
done
mean() { LC_ALL=C awk '{ s += $1 } END { printf "%.1f", s / NR }' "$1"; }
echo "[sound] $n banks, $bad differences; 1/60 s: $(mean "$W/heard") us heard, $(mean "$W/unheard") us unheard; the last: $(cat "$W/a" | tr '\n' ' ')"
[ "$bad" = 0 ]
