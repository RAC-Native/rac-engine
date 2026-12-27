#!/usr/bin/env bash
# The same FFmpeg as ../title/ffmpeg.sh, for this computer: ffmpeg.sh <dir> (RAC_PS5_FFMPEG's)
set -euo pipefail
title=$(cd "$(dirname "$0")/../title" && pwd)
eval "$(grep -E '^(version|sha256)=' "$title/ffmpeg.sh")"
mkdir -p "$1"
out=$(cd "$1" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
curl -fsSL -o "$work/ffmpeg.tgz" "https://github.com/FFmpeg/FFmpeg/archive/refs/tags/$version.tar.gz"
echo "$sha256  $work/ffmpeg.tgz" | sha256sum -c - >/dev/null
tar xzf "$work/ffmpeg.tgz" -C "$work"
cd "$work/FFmpeg-$version"
./configure --prefix="$out" --cc=clang --disable-everything --disable-programs --disable-doc --disable-network --disable-avformat --disable-avdevice \
    --disable-avfilter --disable-swscale --disable-swresample --disable-postproc --disable-autodetect --disable-debug --enable-pic \
    --enable-static --disable-shared --enable-decoder=mpeg2video,mpeg1video --enable-parser=mpegvideo >"$work/log" 2>&1 || { tail -20 "$work/log" >&2; exit 1; }
make -j"${JOBS:-4}" >"$work/log" 2>&1 || { grep -E 'error' "$work/log" >&2; exit 1; }
make install >/dev/null 2>&1
