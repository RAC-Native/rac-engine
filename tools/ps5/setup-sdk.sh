#!/usr/bin/env bash
# The PS5 payload SDK (github.com/ps5-payload-dev/sdk, GPL-3.0-or-later) the PS5 builds use, installed in <dir>:
#   tools/ps5/setup-sdk.sh <dir>
# Release v0.50 (its C++ library included), with the start code and the kernel's part built from the pinned commit: v0.50 stops
# at firmware 14.22, that commit has 14.23, 14.40 and 14.42. Nothing of the SDK is in this repository.
# Needs git, make, curl, unzip and LLVM 18's clang and lld (macOS: brew install llvm@18, lld included; Debian: clang-18 lld-18).
set -euo pipefail

version=v0.50
sha256=2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2
commit=dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0

[ $# -eq 1 ] || { echo "usage: $0 <dir>" >&2; exit 2; }
[ ! -e "$1" ] || { echo "$1 exists already" >&2; exit 1; }
if [ -z "${LLVM_CONFIG:-}" ] && command -v brew >/dev/null && brew --prefix llvm@18 >/dev/null 2>&1; then
    export LLVM_CONFIG="$(brew --prefix llvm@18)/bin/llvm-config"
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
curl -fsSL -o "$work/sdk.zip" "https://github.com/ps5-payload-dev/sdk/releases/download/$version/ps5-payload-sdk.zip"
if command -v sha256sum >/dev/null; then sum=$(sha256sum "$work/sdk.zip"); else sum=$(shasum -a 256 "$work/sdk.zip"); fi
[ "${sum%% *}" = "$sha256" ] || { echo "the SDK's archive is not the one expected (${sum%% *})" >&2; exit 1; }
unzip -q "$work/sdk.zip" -d "$work"

git clone -q https://github.com/ps5-payload-dev/sdk "$work/src"
git -C "$work/src" checkout -q "$commit"
make -C "$work/src" DESTDIR="$work/new" install >"$work/log" 2>&1 || { tail -30 "$work/log" >&2; exit 1; }
cp "$work/new/target/lib/crt1.o" "$work/ps5-payload-sdk/target/lib/crt1.o"

mkdir -p "$(dirname "$1")"
mv "$work/ps5-payload-sdk" "$1"
echo "the PS5 payload SDK is in $1"
