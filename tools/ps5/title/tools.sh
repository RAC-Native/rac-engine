#!/usr/bin/env bash
# The tools that make a console's program, set up once in a folder for every game and the launcher: tools.sh <folder>. Then
# PS5_VULKAN=<folder>/PS5_Vulkan for build.sh.
# They are PS5_Vulkan's and its payload SDK's (GPL-3.0-or-later); the Vulkan driver is its Mesa's (RADV, MIT). Fetched at the
# pinned revisions and built by their own scripts, which check what they download by digest. Linux; the packages: ../Dockerfile.
set -Eeuo pipefail
trap 'echo "error: tools.sh stopped at line $LINENO: $BASH_COMMAND" >&2' ERR
mkdir -p "$1"
tools=$(cd "$1" && pwd)
vulkan=$tools/PS5_Vulkan
vulkan_revision=3f3ee69607013b345d2baa6d6a37c86745649a08
sdk_revision=95c08f27386fc698f6bbe21dde3030140a41d10b   # (the one that PS5_Vulkan pins)
mesa_revision=0b2d6d1a61d9bbf89cf8beb88a696144f67c61f8  # (too)
export LLVM_CONFIG=${LLVM_CONFIG:-$(command -v llvm-config-18 || command -v llvm-config)}

fetch() {  # <folder> <revision>
    [ -d "$tools/$1/.git" ] || { git init -q "$tools/$1"; git -C "$tools/$1" remote add origin "https://github.com/mihawk-99/$1.git"; }
    [ "$(git -C "$tools/$1" rev-parse -q --verify HEAD || true)" = "$2" ] && return
    git -C "$tools/$1" fetch -q --depth 1 origin "$2"
    git -C "$tools/$1" -c advice.detachedHead=false checkout -q "$2"
}
made() { [ -f "$vulkan/runtime/libc.prx" ] && [ -f "$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a" ]; }
if made; then echo "@say Ready, from an earlier time"; else echo "@say The first time only: up to half an hour, then kept for every game"; fi
made || echo "@say 1 of 3: downloading the PS5's development kit"
fetch PS5_Vulkan $vulkan_revision
fetch PS5_PayloadSDK $sdk_revision
if [ ! -f "$vulkan/runtime/libc.prx" ]; then
    echo "@say 2 of 3: building the development kit and the C library"
    # (zlib from its GitHub release, for a network without zlib.net)
    zlib=$vulkan/.deps/native/zlib/zlib-1.3.2.tar.gz
    mkdir -p "$(dirname "$zlib")"
    [ -f "$zlib" ] || curl -fsSL -o "$zlib" https://github.com/madler/zlib/releases/download/v1.3.2/zlib-1.3.2.tar.gz
    bash "$vulkan/tools/setup-native-dependencies.sh"
    bash "$vulkan/tools/rebuild-libc.sh"
fi
sdk=$vulkan/.deps/native/ps5-payload-sdk
export PS5_PAYLOAD_SDK=$sdk
radv=$vulkan/.deps/native/radv-release
if [ ! -f "$radv/lib/libvulkan_radeon.ps5.a" ]; then
    echo "@say 3 of 3: building the Vulkan driver, the longest part"
    fetch PS5_Mesa $mesa_revision
    # (zlib's archives from GitHub's releases of the same, for a network without zlib.net and wrapdb: meson checks the digests)
    cache=$vulkan/.deps/work/radv-src/subprojects/packagecache
    mkdir -p "$cache"
    wrapdb=https://github.com/mesonbuild/wrapdb/releases/download/zlib_1.3.1-1
    [ -f "$cache/zlib-1.3.1.tar.gz" ] || curl -fsSL -o "$cache/zlib-1.3.1.tar.gz" https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz
    [ -f "$cache/zlib_1.3.1-1_patch.zip" ] || curl -fsSL -o "$cache/zlib_1.3.1-1_patch.zip" $wrapdb/zlib_1.3.1-1_patch.zip
    bash "$vulkan/tools/build-radv.sh" release
fi
[ -f "$radv/nothing.a" ] || "$sdk/bin/prospero-ar" rcs "$radv/nothing.a"
