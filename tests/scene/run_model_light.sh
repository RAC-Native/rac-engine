#!/bin/bash
# model_light_test.cpp: the lights of a model on one normal (rac/scene/shaders/model_light.glsl), its text compiled as C++ with glm (GLM_INCLUDE: where it is)
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
sed 's/\bout vec3 /vec3\& /g' "$here/../../src/rac/scene/shaders/model_light.glsl" > "$out/model_light.inc"
${CXX:-g++} -std=c++20 -O1 -Wall -fsingle-precision-constant ${GLM_INCLUDE:+-I"$GLM_INCLUDE"} -I"$out" "$here/model_light_test.cpp" -o "$out/t"
"$out/t"
