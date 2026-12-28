#!/usr/bin/env python3
"""The DXIL of a game's SPIR-V, for rac::gpu::Device on Direct3D 12 (docs/d3d12.md, section 6).

    spirv_table.py <out.cpp> <namespace> <spirv-cross> <dxc> <SPIR-V file>... | @<a file that lists them>

A file is glslc's binary (.spv) or its -mfmt=num / -mfmt=c text (.inc): the same bytes the game gives its Vulkan device. Each is
translated to HLSL by SPIRV-Cross and compiled by DXC; <out.cpp> has void <namespace>::register_d3d12_gpu_shaders(), which the game
calls before rac::d3d12::create_gpu_device. The device finds a shader's DXIL by the hash of its SPIR-V. With "none" for a tool the
table is empty and the device does not start.

The registers are the device's one root signature (gpu_d3d12_device.cpp, Root): a binding b of set 0 is register b, the
target's pixel (set 1, an input attachment) t0 in space 1 -- there the device puts a copy of the target --, the push
constants b0 and SPIRV-Cross's base vertex and instance b1 in space 30. y is flipped at the vertex shaders' end; the depth is
Vulkan's 0 .. 1 already, and flat values are the first vertex's on both.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_shaders as gen  # noqa: E402

BUFFERS = 8  # (rac::gpu::kBuffers)
VERTEX, FRAGMENT = 0, 4  # (SPIR-V's execution models)
PROFILE = {0: "vs_6_6", 4: "ps_6_6", 5: "cs_6_6"}

# (what SPIRV-Cross calls for OpUMulExtended and leaves to whoever compiles: in 32 bits, as a GPU may have no 64-bit integers)
UMUL_HLSL = r"""void umulExtended(uint x, uint y, out uint hi, out uint lo) {
    uint a = (x & 0xffffu) * (y & 0xffffu), b = (x >> 16) * (y & 0xffffu), c = (x & 0xffffu) * (y >> 16);
    uint mid = (a >> 16) + (b & 0xffffu) + (c & 0xffffu);
    hi = (x >> 16) * (y >> 16) + (b >> 16) + (c >> 16) + (mid >> 16);
    lo = (mid << 16) | (a & 0xffffu);
}
"""

BLIT_HLSL = r"""
cbuffer Blit : register(b0) { float4 uv; uint use_linear; };
Texture2D<float4> src : register(t0);
SamplerState s_point : register(s0);
SamplerState s_linear : register(s1);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V vs(uint id : SV_VertexID) {
    float2 t = float2(id & 1, id >> 1);
    V o;
    o.pos = float4(t.x * 2.0 - 1.0, 1.0 - t.y * 2.0, 0.0, 1.0);
    o.uv = lerp(uv.xy, uv.zw, t);
    return o;
}
float4 ps(V i) : SV_Target { return use_linear != 0 ? src.SampleLevel(s_linear, i.uv, 0.0) : src.SampleLevel(s_point, i.uv, 0.0); }
float ps_depth(V i) : SV_Depth { return src.SampleLevel(s_point, i.uv, 0.0).x; }
"""


def words_of(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x03\x02\x23\x07":
        data = struct.pack("<%dI" % len(nums := re.findall(rb"0x[0-9a-fA-F]+|\d+", data)), *(int(n, 0) for n in nums))
    if data[:4] != b"\x03\x02\x23\x07" or len(data) % 4:
        raise SystemExit(f"spirv_table: {path} is not SPIR-V")
    return data


def spirv_hash(data):
    h = 0xCBF29CE484222325
    for (w,) in struct.iter_unpack("<I", data):
        h = ((h ^ w) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def model_of(data):
    """The execution model of its entry point"""
    w = struct.unpack("<%dI" % (len(data) // 4), data)
    i = 5
    while i < len(w):
        if w[i] & 0xFFFF == 15:  # (OpEntryPoint)
            return w[i + 1]
        i += max(1, w[i] >> 16)
    return None


def translate(path, spirv_cross, td, i):
    """A file's Shader: its HLSL, not compiled yet"""
    data = words_of(path)
    model = model_of(data)
    if model not in PROFILE:
        raise SystemExit(f"spirv_table: {path}: not a vertex, fragment or compute shader")
    spv, hlsl_path = os.path.join(td, f"{i}.spv"), os.path.join(td, f"{i}.hlsl")
    with open(spv, "wb") as f:
        f.write(data)
    cmd = [spirv_cross, "--hlsl", "--shader-model", "66", "--hlsl-support-nonzero-basevertex-baseinstance",
           "--hlsl-basevertex-baseinstance-binding", "1", str(gen.PUSH_SPACE)]
    if model == VERTEX:
        cmd.append("--flip-vert-y")
    gen.run(cmd + ["--output", hlsl_path, spv])
    with open(hlsl_path, encoding="utf-8") as f:
        hlsl = f.read()
    # (the one cbuffer SPIRV-Cross gives no register is the push constants')
    hlsl, n = re.subn(r"^(cbuffer \w+)\s*$", rf"\1 : register(b0, space{gen.PUSH_SPACE})", hlsl, flags=re.M)
    if n > 1:
        raise SystemExit(f"spirv_table: {path}: {n} blocks without a register")
    if "umulExtended(" in hlsl:
        hlsl = UMUL_HLSL + hlsl
    uavs = 0
    for m in re.finditer(r"register\(([tsbu])(\d+), space(\d+)\)", hlsl):
        kind, reg, space = m.group(1), int(m.group(2)), int(m.group(3))
        if space == gen.PUSH_SPACE or (kind, reg, space) == ("t", 0, 1):
            continue
        if space != 0 or reg > BUFFERS + 3 or kind == "b" or (kind == "u" and reg >= BUFFERS):
            raise SystemExit(f"spirv_table: {path}: {m.group(0)} is not among rac::gpu::Bindings")
        if kind == "u":
            uavs |= 1 << reg
    return Shader(path, spirv_hash(data), model, hlsl, uavs)


class Shader:
    def __init__(self, path, spirv, model, hlsl, uavs):
        self.path, self.spirv, self.model, self.hlsl, self.uavs = path, spirv, model, hlsl, uavs
        # what goes from the vertex to the fragment shader: location -> its declaration ("noperspective float3")
        self.between = {}
        block = re.search(r"struct SPIRV_Cross_%s\s*\{(.*?)\};" % ("Output" if model == VERTEX else "Input"), hlsl, re.S)
        if model != 5 and block:
            for d, loc in re.findall(r"^\s*(.+?) \w+ : TEXCOORD(\d+);", block.group(1), re.M):
                self.between[int(loc)] = d


def line_up(shaders):
    """Direct3D links the two stages by the registers DXC packs their values into, in the order they are declared, not by their
    locations: a fragment shader that leaves one out (glslc -O drops what is not read) would find those after it elsewhere. So the
    position comes first in every shader, and a location left out before another is declared again, as in the vertex shaders that
    give the fragment shader all it reads."""
    vertex = [s for s in shaders if s.model == VERTEX]
    for s in shaders:
        if s.model not in (VERTEX, FRAGMENT):
            continue
        name = "SPIRV_Cross_" + ("Output" if s.model == VERTEX else "Input")
        block = re.search(r"struct %s\n\{\n(.*?)\};\n" % name, s.hlsl, re.S)
        if s.model == FRAGMENT and block is None:
            continue  # (nothing read)
        lines = {}
        rest = []
        position = "    float4 rac_unread : SV_Position;\n"
        for x in block.group(1).splitlines(keepends=True):
            if m := re.search(r": TEXCOORD(\d+);", x):
                lines[int(m.group(1))] = x
            elif x.rstrip().endswith(": SV_Position;"):
                position = x
            else:
                rest.append(x)
        fits = [v for v in vertex if all(v.between.get(n) == d for n, d in s.between.items())]
        for n in range(max(lines, default=0)):
            if n in lines or s.model == VERTEX:
                continue
            found = sorted({v.between[n] for v in fits if n in v.between})
            if len(found) > 1:
                print(f"[d3d12] {os.path.basename(s.path)}: location {n}, which it does not read, is {' or '.join(found)}: the first taken")
            if found:
                lines[n] = f"    {found[0]} rac_unread{n} : TEXCOORD{n};\n"
        if s.model == FRAGMENT:
            apart = [os.path.basename(v.path) for v in fits if [n for n in sorted(v.between) if n <= max(lines, default=-1)] != sorted(lines)]
            if apart:
                print(f"[d3d12] {os.path.basename(s.path)}: Direct3D cannot link it with {', '.join(apart)}: a location before its last is in one of the two only")
        body = position + "".join(lines[n] for n in sorted(lines)) + "".join(rest)
        s.hlsl = s.hlsl[:block.start(1)] + body + s.hlsl[block.end(1):]


def compile_one(s, td, i):
    path = os.path.join(td, f"{i}.hlsl")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(s.hlsl)
    wide = ["-enable-16bit-types"] if re.search(r"<\s*u?int(16|64)_t", s.hlsl) else []
    return gen.dxc(path, PROFILE[s.model], "main", os.path.join(td, f"{i}.dxil"), wide)


def main():
    if len(sys.argv) < 6:
        sys.exit(__doc__)
    out, namespace, spirv_cross, gen.DXC = sys.argv[1:5]
    files = sys.argv[5:]
    if len(files) == 1 and files[0].startswith("@"):  # (@list: a file a line)
        with open(files[0][1:], encoding="utf-8") as f:
            files = [line for line in f.read().splitlines() if line]
    on = "none" not in (spirv_cross, gen.DXC)
    cpp = ["// Made by rac-engine's tools/d3d12/spirv_table.py when the game is built - not in the repository.",
           "#include <rac/d3d12/gpu_d3d12_device.h>", "", f"namespace {namespace} {{", "void register_d3d12_gpu_shaders();", f"}}  // namespace {namespace}", ""]
    rows, util = [], []
    if on:
        with tempfile.TemporaryDirectory() as td:
            with ThreadPoolExecutor(max(1, (os.cpu_count() or 2) // 2)) as pool:
                shaders = list(pool.map(lambda a: translate(a[1], spirv_cross, td, a[0]), enumerate(files)))
                line_up(shaders)
                made = list(pool.map(lambda a: compile_one(a[1], td, a[0]), enumerate(shaders)))
            seen = set()
            cpp.append("namespace {")
            for i, (s, dxil) in enumerate(zip(shaders, made)):
                if s.spirv in seen:
                    continue
                seen.add(s.spirv)
                cpp += [f"// {os.path.basename(s.path)}"] + gen.array_of(f"s{i}", dxil)
                rows.append(f"        {{0x{s.spirv:016x}ull, s{i}, sizeof s{i}, 0x{s.uavs:x}}},")
            src = os.path.join(td, "blit.hlsl")
            with open(src, "w", encoding="utf-8") as f:
                f.write(BLIT_HLSL)
            for entry, profile in (("vs", "vs_6_6"), ("ps", "ps_6_6"), ("ps_depth", "ps_6_6")):
                cpp += gen.array_of(f"blit_{entry}", gen.dxc(src, profile, entry, os.path.join(td, f"{entry}.dxil"), []))
                util.append(f"{{0, blit_{entry}, sizeof blit_{entry}, 0}}")
            cpp += ["}  // namespace", ""]
    cpp += [f"void {namespace}::register_d3d12_gpu_shaders() {{", "    static bool done = false;", "    if (done) return;", "    done = true;"]
    if on:
        cpp += ["    static const rac::d3d12::GpuShader shaders[] = {"] + rows + ["    };",
                "    rac::d3d12::add_gpu_shaders(shaders, sizeof shaders / sizeof shaders[0]);",
                f"    static const rac::d3d12::GpuShader blit[3] = {{{', '.join(util)}}};", "    rac::d3d12::set_gpu_util_shaders(blit);"]
    else:
        cpp.append("    // (no dxc or spirv-cross when it was built: no table, Direct3D 12 does not start)")
    cpp += ["}", ""]
    gen.write_if_changed(out, "\n".join(cpp))
    print(f"[d3d12] {len(rows)} of {len(files)} shaders compiled" if on else "[d3d12] no dxc: Direct3D 12 will not start")


if __name__ == "__main__":
    main()
