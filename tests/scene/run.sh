#!/bin/bash
# tests/scene/run.sh <engine tree>: the scene contract and the world's culling on made-up levels (no game, no GPU; seconds).
set -euo pipefail
E=$(realpath "$1")/src; here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/scene.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
${CXX:-g++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Wconversion -Werror ${SCENE_CXXFLAGS:-} -I"$E" \
    "$here/world_cull_test.cpp" "$E/rac/scene/world_cull.cpp" -o "$W/t"
"$W/t"
${CXX:-g++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Wconversion -Werror ${SCENE_CXXFLAGS:-} -I"$E" \
    "$here/world_shapes_test.cpp" "$E/rac/scene/world_cull.cpp" "$E/rac/scene/world_steps.cpp" "$E/rac/scene/world_still.cpp" -o "$W/s"
"$W/s"
