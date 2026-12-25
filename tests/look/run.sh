#!/bin/bash
# tests/look/run.sh <engine tree> [glm's include directory]: the sun, its cascades and its rays (rac/look) against RAC1's sums (no game, no
# GPU; seconds). glm: as the games have it, or the system's.
set -euo pipefail
E=$(realpath "$1")/src; here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/look.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
${CXX:-g++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Wconversion -Werror ${LOOK_CXXFLAGS:-} -I"$E" ${2:+-isystem "$2"} \
    "$here/look_sun_test.cpp" -o "$W/t"
"$W/t"
# the shadows' and the rays' shaders under heads of their own (glslc, when it is there)
if command -v glslc > /dev/null; then
    ${CXX:-g++} -std=c++20 -I"$E" "$here/look_bodies.cpp" -o "$W/b"
    mkdir "$W/rac_look"; "$W/b" "$W/rac_look"
    for s in "$here"/shaders/*.frag; do glslc --target-env=vulkan1.1 -Werror -I "$W" "$s" -o "$W/s.spv"; echo "look: $(basename "$s") compiles"; done
else
    echo "look: no glslc, the shaders not compiled"
fi
