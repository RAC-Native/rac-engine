#!/bin/bash
# tests/profiler_replay/tools/run.sh <engine tree>: the sampler writes its samples; the stall dump fires and ends the process (86).
set -euo pipefail
E=$(realpath "$1")/src; here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/profiler_tools.XXXXXX")
trap 'rm -rf "${W:?}"' EXIT
mkdir -p "$W/rac_game"; cp "$here/../rac2/rac_game/profiler_zones.def" "$W/rac_game/"
cat > "$W/rac_game_config.h" <<CFG
#pragma once
#define RAC_GAME_ID 2
#define RAC_GAME_NAME "t"
#define RAC_GAME_APP_NAME "t"
#define RAC_GAME_ENV_PREFIX "RACT_"
#define RAC_GAME_NAMESPACE t
#define RAC_GAME_TRACE_ID 2
#define RAC_GAME_RENDERER_ROW "-"
#define RAC_ENGINE_API 0
#define RAC_GAME_ENGINE_API 0
#define RAC_KNOB_PROFILER_GL 0
#define RAC_KNOB_PROFILER_TOOLS 1
CFG
C="${CXX:-g++} -std=c++20 -O1 -g -pthread -I$W -I$E"
$C "$here/tools.cpp" "$E/rac/profiler/host_profiler.cpp" "$E/rac/profiler/sample_prof.cpp" "$E/rac/profiler/stall_dump.cpp" -o "$W/t" -ldl
RACT_SAMPLE_PROF="$W/s.txt" "$W/t" 2>/dev/null
n=$(awk '/^SAMPLES/{print $2}' "$W/s.txt"); echo "sampler: $n samples"; [ "$n" -gt 100 ]
set +e; RACT_STALL_DUMP=2 RACT_STALL_TEST=30 timeout 30 "$W/t" 2> "$W/d.txt"; rc=$?; set -e
grep -q "waits on: RACT_STALL_TEST's stop" "$W/d.txt"; echo "stall dump: exit $rc, the stopped thread's wait named"; [ "$rc" -eq 86 ]
