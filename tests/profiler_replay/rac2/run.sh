#!/bin/bash
# tests/profiler_replay/rac2/run.sh <engine tree> <rac2-native-game tree> [<frames>]: cmp.cpp built against both profilers and run.
set -euo pipefail
E=$(realpath "$1"); R=$(realpath "$2"); N=${3:-600}
here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/profiler_rac2.XXXXXX")
trap 'rm -rf "${W:?}"' EXIT
cat > "$W/rac_game_config.h" <<CFG
#pragma once
#define RAC_GAME_ID 2
#define RAC_GAME_TRACE_ID 2
#define RAC_GAME_NAME "replay"
#define RAC_GAME_APP_NAME "replay"
#define RAC_GAME_ENV_PREFIX "RACX_"
#define RAC_GAME_RENDERER_ROW "-"
#define RAC_GAME_NAMESPACE replay
#define RAC_ENGINE_API 0
#define RAC_GAME_ENGINE_API 0
#define RAC_KNOB_PROFILER_GL 0
CFG
C="${CXX:-g++} -std=c++20 -O1 -pthread"
# (rac2's native/1.0 on the engine: its rac2::platform an alias of rac::platform, its headers from the engine's)
A=0; RI=""
if grep -q 'namespace platform = ::rac::platform' "$R/src/platform/platform.h"; then A=1; RI="-I$W -I$E/src"; fi
$C -I"$W" -I"$here" -I"$E/src" -include "$here/../fake_clock.h" -c "$E/src/rac/profiler/host_profiler.cpp" -o "$W/e.o"
$C $RI -I"$R/src" -include "$here/../fake_clock.h" -c "$R/src/profiler/host_profiler.cpp" -o "$W/r.o"
$C -DRAC2_PLATFORM_ALIAS=$A -I"$W" -I"$here" -I"$E/src" -I"$R/src" -c "$here/cmp.cpp" -o "$W/c.o"
$C "$W/e.o" "$W/r.o" "$W/c.o" -o "$W/cmp"
"$W/cmp" "$N"
