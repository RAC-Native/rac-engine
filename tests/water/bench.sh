#!/bin/sh
# The waves' cost on this machine, no game needed: tests/water/bench.sh [<older commit>]
# With a commit its waves.cpp is timed too, for a before and after. CXX picks the compiler; the flags are the games'.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
flags="-std=c++20 -O2 -DNDEBUG -frounding-math -ffp-contract=off -fno-strict-aliasing ${CXXFLAGS:-}"
bench() {  # <name> <src folder>
    # shellcheck disable=SC2086
    "${CXX:-c++}" $flags -I"$2" "$here/waves_bench.cpp" "$2/rac/water/waves.cpp" -pthread -o "$tmp/$1"
    echo "== $1"
    "$tmp/$1"
    "$tmp/$1" paced
}
if [ $# -gt 0 ]; then
    mkdir -p "$tmp/old/rac/water"
    for f in waves.h waves.cpp; do git -C "$root" show "$1:src/rac/water/$f" > "$tmp/old/rac/water/$f"; done
    bench before "$tmp/old"
fi
bench now "$root/src"
