#!/bin/bash
# tests/gpu_metal/run.sh <engine tree>: rac::mtl's Metal device built and its self-test run (macOS). No Metal device (a CI
# machine without a GPU): built only, said so, exit 0.
set -euo pipefail
E=$(realpath "$1")/src; here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/gpu_metal.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
C="${CXX:-clang++} -std=c++20 -O1 -g -fobjc-arc -Wall -Wextra -Werror -I$E"
$C -c "$E/rac/mtl/gpu_metal_device.mm" -o "$W/dev.o"
$C "$here/selftest.mm" "$W/dev.o" -o "$W/selftest" -framework Metal -framework Foundation
set +e; "$W/selftest" "$here/test.metal"; rc=$?; set -e
if [ "$rc" -eq 2 ]; then echo "[gpu-selftest] built; not run (no Metal device here)"; exit 0; fi
exit "$rc"
