#!/bin/bash
# tests/facade/run.sh <engine tree>: the facades' sketches compiled (warnings as errors) and their null devices run.
set -euo pipefail
E=$(realpath "$1")/src; here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/facade.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Wpedantic -Werror -I"$E" "$here/gpu_device_null.cpp" -o "$W/gpu"
"$W/gpu"
