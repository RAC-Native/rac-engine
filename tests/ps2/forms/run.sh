#!/bin/bash
# tests/ps2/forms/run.sh <engine tree>: the PS2 runtime's pieces Deadlocked asks for (its docs/engine-needs.md), each with its knob and
# without: every <name>_test.sh here, with no game and no game data (a minute). On AArch64 too, from an x86 host:
#   CXX=aarch64-linux-gnu-g++ RUN="qemu-aarch64 -L /usr/aarch64-linux-gnu" SSE2NEON=<sse2neon's directory> SAN= tests/ps2/forms/run.sh .
# (on an ARM host SSE2NEON alone). The movies with libavcodec too when pkg-config finds it and CXX is the host's.
set -uo pipefail
E=$(realpath "$1")/src; here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/ps2forms.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
SAN=${SAN--fsanitize=address,undefined}
printf '#define RAC_GAME_NAMESPACE t\n#define RAC_GAME_ENV_PREFIX "RAC9_"\n#define RAC_GAME_NAME "t"\n#define RAC_GAME_APP_NAME "t"\n' > "$W/rac_game_config.h"
# (a unit's functions no test reaches call the game's: dropped at the link)
C="${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Wno-unused-function -frounding-math -ffp-contract=off -fno-strict-aliasing -ffunction-sections -fdata-sections -Wl,--gc-sections $SAN
   -I$W -I$E ${SSE2NEON:+-isystem $SSE2NEON} -DRAC_PS2_NS=t -DRAC_PS2_ENV_PREFIX=\"RAC9_\""
P=$E/rac/ps2; F=$P/forms
bad=0
t() {  # a test built and run: <name> <arguments of the compiler>...
    local n=$1; shift
    if $C "$@" -o "$W/$n" -ldl -lpthread; then ${RUN:-} "$W/$n" > "$W/out" 2> "$W/err" || bad=1; grep -E '\] ok$|FAILED|not checked$' "$W/out" || { bad=1; tail -5 "$W/err"; }
    else echo "[$n] FAILED: not built"; bad=1; fi
}
for s in "$here"/*_test.sh; do [[ -f $s ]] && . "$s"; done
exit $bad
