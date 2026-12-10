#!/bin/bash
# tests/profiler_replay/run.sh <engine A> <engine B> <a game's rac_game/profiler_zones.def> [<env prefix, RAC3_>] [<frames>]
# Builds replay.cpp against each engine tree's rac/profiler (RAC_KNOB_PROFILER_GL 0: the GPU through the replay's GpuApi),
# runs both, and compares the dump, the CSV and the trace byte for byte (docs/profiler-lanes.md section 4). Exit 0: the same.
# <engine A> "-": B alone, its own checks (a zones.def with lanes: each frame's lane times against the replay's account), and
# two runs of B compared (the replay is deterministic).
set -euo pipefail
A=$1; [ "$A" != "-" ] && A=$(realpath "$A"); B=$(realpath "$2"); Z=$(realpath "$3"); P=${4:-RAC3_}; N=${5:-600}
here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/profiler_replay.XXXXXX")
trap 'rm -rf "${W:?}"' EXIT
mkdir -p "$W/gen/rac_game"
printf '#include "%s"\n' "$Z" > "$W/gen/rac_game/profiler_zones.def"
cat > "$W/gen/rac_game_config.h" <<CFG
#pragma once
#define RAC_GAME_ID 3
#define RAC_GAME_TRACE_ID 3
#define RAC_GAME_NAME "replay"
#define RAC_GAME_APP_NAME "replay"
#define RAC_GAME_ENV_PREFIX "$P"
#define RAC_GAME_RENDERER_ROW "-"
#define RAC_GAME_NAMESPACE replay
#define RAC_ENGINE_API 0
#define RAC_GAME_ENGINE_API 0
#define RAC_KNOB_PROFILER_GL 0
CFG
sides="A B"
if [ "$A" = "-" ]; then A=$B; fi
for side in $sides; do
    src=${!side}
    mkdir -p "$W/$side"
    ${CXX:-g++} -std=c++20 -O1 -pthread -I"$W/gen" -I"$src/src" -include "$here/fake_clock.h" \
        -c "$src/src/rac/profiler/host_profiler.cpp" -o "$W/$side/p.o"
    ${CXX:-g++} -std=c++20 -O1 -pthread -I"$W/gen" -I"$src/src" -c "$here/replay.cpp" -o "$W/$side/r.o"
    ${CXX:-g++} -pthread "$W/$side/p.o" "$W/$side/r.o" -o "$W/$side/replay"
    (cd "$W/$side" && ./replay "$N" "$W/$side" > dump.txt)
done
rc=0
for f in dump.txt frames.csv trace.json; do
    if [ ! -s "$W/A/$f" ]; then echo "$f: empty or missing in A"; rc=1; continue; fi
    if cmp -s "$W/A/$f" "$W/B/$f"; then echo "$f: the same ($(wc -c < "$W/A/$f") bytes)"; else echo "$f: DIFFERS"; diff "$W/A/$f" "$W/B/$f" | head -20 || true; rc=1; fi
done
[ -n "${KEEP:-}" ] && cp -r "$W" "$KEEP"
exit $rc
