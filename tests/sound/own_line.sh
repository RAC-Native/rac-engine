#!/bin/bash
# tests/sound/own_line.sh <engine tree> <RAC1's third_party/989snd>: a spoken line heard in this machine's own language, the game's the session's
# (own_line_test.cpp). No disc. The player is RAC1's own copy: the form's network functions are only there.
#   SAN=thread|address,undefined   with a sanitizer
set -euo pipefail
E=$(realpath "$1"); here=$(dirname "$(realpath "$0")"); snd=$(realpath "$2"); form=$E/src/rac/ps2/forms/iop/rac1
W=$(mktemp -d "${TMPDIR:-/tmp}/own_line.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
cat > "$W/rac_game_config.h" <<CFG
#define RAC_GAME_NAMESPACE t
#define RAC_GAME_ENV_PREFIX "RAC9_"
#define RAC_GAME_NAME "t"
#define RAC_GAME_APP_NAME "t"
CFG
${CXX:-g++} -std=c++20 -O2 -g -w ${SAN:+-fsanitize=$SAN} -DRAC_PS2_NS=t -I"$W" -I"$here/stub_ee" -I"$form" -I"$E/src" -I"$snd" "$here/own_line_test.cpp" \
    "$form"/snd989_{iop,stream}.cpp "$snd"/game/sound/989snd/*.cpp "$snd"/game/sound/common/*.cpp -lpthread -o "$W/t"
"$W/t" 2> "$W/err" || { /usr/bin/tail -n 5 "$W/err"; exit 1; }
