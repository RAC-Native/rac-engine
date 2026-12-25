#!/bin/bash
# tests/screen_grab/run.sh <engine tree> <a RAC1 build directory>: the screen share's readers (src/rac/screen/grab_*.h) on a real
# device, against the rac::vk, glad and GLFW a game's build made. Vulkan needs no display; OpenGL does (xvfb-run). A machine without
# a device skips that part (77). RAC1_VK_VALIDATION=1: the validation layer's errors fail the run.
set -euo pipefail
E=$(realpath "$1"); B=$(realpath "$2"); here=$(dirname "$(realpath "$0")")
W=$(mktemp -d "${TMPDIR:-/tmp}/screen_grab.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
G=$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$B/CMakeCache.txt")
lib() { find "$B" -name "lib$1.a" | head -1; }
I="-I$E/src -I$B/engine/generated -I$(find "$B/_deps" -maxdepth 1 -name 'vulkan_headers-src')/include -I$(find "$B/_deps" -maxdepth 1 -name 'volk-src') -I$B/_deps/glfw-src/include -I$G/third_party/glad/include"
C="${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -DVK_NO_PROTOTYPES $I"
rc=0
$C "$here/grab_vk.cpp" -o "$W/vk" -Wl,--start-group $(find "$B" -name '*.a' | grep -E 'rac_vk|rac_vk_safety|rac_profiler|rac_platform|rac_core|rac_jobs|rac_io|volk|glfw|imgui|glad') -Wl,--end-group -lpthread -ldl
RAC1_VK_VALIDATION=1 "$W/vk" 2>&1 | tee "$W/out" || { s=${PIPESTATUS[0]}; [ "$s" = 77 ] || rc=1; }
! grep -qE 'Validation Error|VUID' "$W/out" || rc=1
$C "$here/grab_gl.cpp" -o "$W/gl" "$(lib glad)" "$(find "$B" -name 'libglfw3.a')" -lGL -lpthread -ldl
"$W/gl" || { s=$?; [ "$s" = 77 ] || rc=1; }
exit $rc
