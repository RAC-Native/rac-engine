#!/usr/bin/env bash
# What ps5_setup.py runs on Linux, in its container or here: inside.sh <the game's repository> <id> <work folder> <out> [cmake options...]
# The tools and the build are kept in the work folder; the program goes to <out>/games/<id>. FILES: install.py's words.
# HOST_IDS=<uid>:<gid>: whose <out> is to be. The repository is only read.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
game=$1 id=$2 work=$3 out=$4
shift 4
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0='*'
if [ -z "${JOBS:-}" ]; then  # (one a core, a gigabyte each)
    JOBS=$(awk '/^MemTotal/ { print int($2 / 1000000 + 0.5) }' /proc/meminfo)
    [ "$JOBS" -le "$(nproc)" ] || JOBS=$(nproc)
    [ "$JOBS" -ge 1 ] || JOBS=1
fi
export JOBS
echo "@step tools"
"$here/title/tools.sh" "${PS5_TOOLS:-$work/tools}"
echo "@step game"
mkdir -p "$out"
PS5_VULKAN=${PS5_TOOLS:-$work/tools}/PS5_Vulkan BUILD=$work/build-$id APP=$out NEW_APP=1 "$here/title/build.sh" "$game" "$id" "$@"
[ -z "${HOST_IDS:-}" ] || chown -R "$HOST_IDS" "$out"
