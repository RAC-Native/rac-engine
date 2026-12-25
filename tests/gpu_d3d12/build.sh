# tests/gpu_d3d12/build.sh: what the tests that also run on Direct3D 12 share (sourced). DXC: Microsoft's shader compiler
# (1.9.2609 or later); CXX a compiler for Windows (unset: g++, or clang++ where there is none, as in MSYS2's CLANG64; elsewhere than on
# Windows give a MinGW-w64 one); RUN: what runs a Windows program (nothing on Windows, Wine with vkd3d-proton elsewhere);
# D3D12_DEBUG=1: the debug layer, whose errors fail a run.
# d3d12_program <engine tree> <out.exe> <sources and flags> -- <SPIR-V files>
d3d12_program() {
    local tree=$1 out=$2 args=() table
    shift 2
    while [ "$1" != -- ]; do args+=("$1"); shift; done
    shift
    table=$(dirname "$out")/d3d12_table.cpp
    "${PYTHON:-python3}" "$tree/tools/d3d12/spirv_table.py" "$table" d3d12_test "$(command -v "${SPIRV_CROSS:-spirv-cross}")" "$DXC" "$@"
    ${CXX:-$(command -v g++ || command -v clang++)} -std=c++20 -O2 -g -ffp-contract=off -Wall -Wextra -Werror -DRAC_TEST_D3D12 -I"$tree/src" "${args[@]}" \
        "$tree/src/rac/d3d12/gpu_d3d12_device.cpp" "$table" -o "$out" -static -ld3d12 -ldxgi -ldxguid
}
