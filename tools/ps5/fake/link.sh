#!/usr/bin/env bash
# Links a game built with toolchain.cmake: link.sh <output> <objects and libraries...>. The same files of the console's layer and the
# same names taken (--wrap) as its link.sh has. RAC_PS5_LAYER: its folder (../title; rac2-native has its own). VULKAN_HEADERS: the
# folder of <vulkan/vulkan.h>, when the system has none.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd) output=$1
shift
layer=${RAC_PS5_LAYER:-$here/../title}
work=$output.link
rm -rf "$work"
mkdir -p "$work"
wraps=($(sed -n '/^for g in vfprintf/,/; do/p' "$layer/link.sh" | tr -d '\\\n' | sed 's/^for g in//;s/; do.*//'))
units=("$here/sce.c")
for u in ps5_log ps5_paths ps5_vulkan ps5_triggers ps5_emutls; do [ ! -f "$layer/$u.c" ] || units+=("$layer/$u.c"); done
if [ -f "$layer/ps5_paths.c" ]; then
    units+=("$here/names.c")
    wraps+=(fopen64 freopen64 stat64 lstat64 truncate64 open64 opendir openat openat64 _Exit)
fi
[ -f "$layer/ps5_vulkan.c" ] || plain=-DFAKE_NO_WRAPS=1
if [ -f "$layer/vk_calls.py" ]; then  # (the Vulkan functions called by name)
    objects=()
    for i in "$@"; do case $i in *.o | *.a) objects+=("$i") ;; esac; done
    nm -u "${objects[@]}" 2>/dev/null | awk '$NF ~ /^vk[A-Z]/ { print $NF }' | sort -u | python3 "$layer/vk_calls.py" >"$work/vk_calls.c"
    units+=("$work/vk_calls.c")
fi
flags=()
for w in "${wraps[@]}"; do flags+=("-Wl,--wrap=$w"); done
for u in "${units[@]}"; do
    clang -std=gnu11 -O2 -g -w -fno-builtin -fno-omit-frame-pointer ${plain:-} ${FAKE_DEFINES:-} ${VULKAN_HEADERS:+-I"$VULKAN_HEADERS"} -c "$u" -o "$work/$(basename "$u" .c).o"
done
clang++ -std=c++20 -O2 -w -femulated-tls -c "$here/once.cpp" -o "$work/once.o"
# (the C++ library in the program: its files' calls are the program's own, as on the console)
# shellcheck disable=SC2086
clang++ -O2 -fuse-ld=lld -static-libstdc++ -static-libgcc "${flags[@]}" -o "$output" "$work"/*.o -Wl,--start-group "$@" ${RAC_PS5_LIBRARIES:-} -Wl,--end-group \
    -lxcb -ldl -lpthread -lm
