#!/bin/sh
# sdk/wasm/build.sh <out.wasm> <mod.c>... [-D..., -I..., -O...]: a mod written for rac1_mod.h as a WebAssembly module
# (docs/modding.md, section 5). WASM_CC: a clang that targets wasm32, with wasm-ld (default clang).
#   -mcpu=mvp and the extensions after it: what the game's interpreter (wasm3 v0.5.0) reads; newer clangs use more by default
#   -ffp-contract=off, -fno-strict-aliasing: the native plugins' rules (sdk/profiles/rac1_mod.cmake)
set -eu
[ $# -ge 2 ] || { echo "usage: build.sh <out.wasm> <mod.c>... [clang's options]" >&2; exit 2; }
out=$1
shift
sdk=$(cd "$(dirname "$0")/.." && pwd)
exec "${WASM_CC:-clang}" --target=wasm32 -mcpu=mvp -mbulk-memory -msign-ext -mnontrapping-fptoint -mmutable-globals \
    -O2 -nostdlib -nostdlibinc -fno-builtin -ffp-contract=off -fno-strict-aliasing \
    -Wl,--no-entry -Wl,-z,stack-size=262144 -I "$sdk/profiles" -I "$sdk/wasm/libc" \
    -o "$out" "$@" "$sdk/wasm/rac1_wasm.c" "$sdk/wasm/libc/rac1_libc.c"
