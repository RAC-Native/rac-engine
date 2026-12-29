#!/usr/bin/env bash
# A game that uses GLFW (rac1, rac3) as a program of the launcher's PS5 app: build.sh <game repository> <id> [cmake options...].
# In build-ps5/ of the game's repository, or BUILD=<a folder>. APP=<rac-native-launcher's dist/ps5/PPSA99402>: put in it, with FILES (install.py's
# <path>=<source> words). PS5_VULKAN: the PS5_Vulkan checkout set up by tools.sh, rac2-native's beside unless given.
# The game's code must have been generated from the player's disc (its ./setup.sh). Needs clang, lld and llvm-config of LLVM 18,
# cmake, ninja, glslc, python3.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$1" && pwd) id=$2
shift 2
vulkan=$(cd "${PS5_VULKAN:-$root/../rac2-native/.toolchain/ps5/title/PS5_Vulkan}" && pwd)
export PS5_PAYLOAD_SDK=$vulkan/.deps/native/ps5-payload-sdk
export LLVM_CONFIG=${LLVM_CONFIG:-$(command -v llvm-config-18 || command -v llvm-config)}
upper=$(printf %s "$id" | tr a-z A-Z)
build=${BUILD:-$root/build-ps5}
[ -f "$build/ffmpeg/lib/libavcodec.a" ] || "$here/ffmpeg.sh" "$vulkan" "$build/ffmpeg"
cmake -S "$root" -B "$build/$id" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$here/toolchain.cmake" -DRAC_PS5_TITLE="$vulkan" \
    -DRAC_PS5_FFMPEG="$build/ffmpeg" -D"${upper}"_MOVIES=OFF -D"${upper}"_VULKAN=REQUIRED "$@"
cmake --build "$build/$id" ${JOBS:+-j "$JOBS"} --target "$id-native"
# shellcheck disable=SC2086
[ -z "${APP:-}" ] || python3 "$here/install.py" "$vulkan" "$build/$id/$id-native" "$APP" "$id" ${FILES:-}
