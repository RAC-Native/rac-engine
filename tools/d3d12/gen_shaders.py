"""The Direct3D 12 layer's shaders (docs/d3d12.md), made from a game's Vulkan GLSL when the game is built on Windows.

A module, imported by the game's own small script, which knows its shaders (rac1-native-game's tools/gen_d3d12_shaders.py):

    gen_shaders.generate(out_dir, SHADERS, spirv_header="runtime/vk/vk_shaders.h", spirv_namespace="rac1::vk::shaders",
                         namespace="rac1", source=d3d_source, wide={"kMrpTfragCs"}, tools=(glslc, spirv_cross, dxc))

SHADERS is a list of (name, "vert" | "frag" | "comp", GLSL). Each is compiled to SPIR-V by glslc, translated to HLSL (shader model
6.6) by SPIRV-Cross and compiled to DXIL by DXC (Microsoft's DirectXShaderCompiler). Written to out_dir, nothing of it kept in a
repository: d3d12_shader_table.cpp, with void <namespace>::register_d3d12_shaders(), which the game declares and calls before
rac::vk::init (it gives the table to rac::d3d12::set_shaders), and each shader's HLSL in shaders/<name>.hlsl, to read. `name` is also the SPIR-V
array's in `spirv_namespace`: the layer finds a shader by the pointer the game gives rac::vk::create_shader_module.

`source(name, stage, glsl)` returns the GLSL for Direct3D where it must differ (doubles done in integers, an unsigned texture
sampled with texture()); `wide`: the shaders whose HLSL needs 16- or 64-bit templated loads. Without DXC ("" for any of the three
tools) the table is empty: init then fails with kNoShaders and the game starts Vulkan.

What differs from the Vulkan shaders:
- The vertex shaders flip Y and map the depth from OpenGL's -1..1 to Direct3D's 0..1 at their end (--flip-vert-y,
  --fixup-clipspace): the pictures are kept in OpenGL's orientation (row 0 at the bottom), as the Vulkan and Metal renderers'.
- A descriptor set n is register space n, a binding b register b (t, s, b or u by its kind). An array (the world's texture
  units, the ray tracing's textures) takes a space of its own (100 + 16 n + b), so that its registers do not run into the next
  bindings'. The push constants are cbuffer b0 in space 30 (the root constants), SPIRV-Cross's base vertex / instance b1 in
  space 30: Direct3D's SV_InstanceID starts at 0 where Vulkan's gl_InstanceIndex starts at the draw's first instance.
- Flat inputs: the Vulkan renderer takes a triangle's flat values from its last vertex (the rendering modules write them on
  that vertex alone), Direct3D from its first. Each fragment shader reads its `nointerpolation` inputs from the triangle's
  third vertex (GetAttributeAtVertex(x, 2), shader model 6.1's barycentrics: the device must have them), so the draws are
  the Vulkan renderer's, their indices untouched (Metal turns them instead).
- An unsigned texture is not sampled with texture(): Direct3D samples only float textures before shader model 6.7. The game's
  `source` writes it with texelFetch.

The table holds, for each shader, each of its Vulkan resources (descriptor set, binding) with its kind (CBV, SRV, UAV, sampler),
its HLSL view (a texture's dimension, a raw buffer, an acceleration structure), its register, space and count; whether it reads the
root constants and the base instance; and, for a fragment shader, whether it has flat inputs. And a few shaders of the layer's own
(UTIL below, HLSL): the blits.
"""
import os
import re
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor

GLSLC = "glslc"
SPIRV_CROSS = "spirv-cross"
DXC = ""

PUSH_SPACE = 30
ARRAY_SPACE_BASE = 100
PROFILE = {"vert": "vs_6_6", "frag": "ps_6_6", "comp": "cs_6_6"}


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit(f"d3d12/gen_shaders: {' '.join(cmd)}\n{r.stdout}{r.stderr}")
    return r.stdout


# ---- the resources of the HLSL SPIRV-Cross wrote ----
RES = re.compile(r"^(?:uniform\s+)?(\w+(?:<[^>]*>)?)\s+(\w+)(\[(\d+)\])?\s*:\s*register\(([tsbu])(\d+),\s*space(\d+)\);", re.M)
CBUF = re.compile(r"^cbuffer\s+(\w+)\s*:\s*register\(b(\d+),\s*space(\d+)\)", re.M)

GLOBAL = re.compile(r"^(?:uniform\s+)?(?:cbuffer|(?:RW|globallycoherent|Rasterizer|Texture|ByteAddress|Structured|Buffer|Sampler|Raytracing)\w*(?:<[^>]*>)?)\s+\w+")
REGISTER = re.compile(r":\s*register\(([tsbu])(\d+),\s*space(\d+)\)")

KIND = {"t": "kSrv", "u": "kUav", "b": "kCbv", "s": "kSampler"}


def view_of(htype: str) -> str:
    t = htype.split("<")[0]
    return {
        "Texture2D": "kTex2D",
        "Texture2DArray": "kTex2DArray",
        "TextureCube": "kTexCube",
        "TextureCubeArray": "kTexCubeArray",
        "Texture3D": "kTex3D",
        "ByteAddressBuffer": "kRawBuffer",
        "RWByteAddressBuffer": "kRawBuffer",
        "RaytracingAccelerationStructure": "kAccel",
        "SamplerState": "kSamplerPlain",
        "SamplerComparisonState": "kSamplerCompare",
    }.get(t, "kOther")


def remap(hlsl: str):
    """The arrays moved to spaces of their own, the push constants to b0 space 30; the resources as a list of
    (set, binding, kind, view, register, space, count)."""
    res = []

    def sub(m):
        htype, ident, arr, count, rk, reg, space = m.groups()
        s, b = int(space), int(reg)
        n = int(count) if count else 1
        nreg, nspace = b, s
        if arr:
            nreg, nspace = 0, ARRAY_SPACE_BASE + 16 * s + b
        res.append((s, b, KIND[rk], view_of(htype), nreg, nspace, n))
        return m.group(0).replace(f"register({rk}{reg}, space{space})", f"register({rk}{nreg}, space{nspace})")

    hlsl = RES.sub(sub, hlsl)
    for m in CBUF.finditer(hlsl):
        if int(m.group(3)) == PUSH_SPACE:
            continue
        res.append((int(m.group(3)), int(m.group(2)), "kCbv", "kOther", int(m.group(2)), int(m.group(3)), 1))
    # (the push constants: the one cbuffer SPIRV-Cross gives no register, whatever the game calls it)
    hlsl, pushes = re.subn(r"^(cbuffer\s+\w+)\s*$", rf"\1 : register(b0, space{PUSH_SPACE})", hlsl, flags=re.M)
    uses_push = pushes > 0
    # A resource whose register the root signature does not have: DXC gives one without a register any free one and says nothing,
    # Wine's Direct3D takes it, and a real driver refuses the pipeline (rac3's world, 2026-12-25)
    known = {(k, r, sp) for _, _, k, _, r, sp, _ in res} | {("kCbv", 0, PUSH_SPACE), ("kCbv", 1, PUSH_SPACE)}
    for line in hlsl.split("\n"):
        if not GLOBAL.match(line):
            continue
        m = REGISTER.search(line)
        if pushes > 1 or m is None or (KIND[m.group(1)], int(m.group(2)), int(m.group(3))) not in known:
            raise SystemExit(f"d3d12/gen_shaders: a resource the root signature would not have: {line}")
    return hlsl, res, uses_push


def flat_from_last_vertex(hlsl: str):
    """A fragment shader's `nointerpolation` inputs read from the triangle's third vertex; (the HLSL, whether it had any)."""
    m = re.search(r"struct SPIRV_Cross_Input\s*\{(.*?)\n\};", hlsl, re.S)
    if m is None:
        return hlsl, False
    names = re.findall(r"nointerpolation\s+\w+\s+(\w+)\s*:", m.group(1))
    for n in names:
        pat = f"    {n} = stage_input.{n};"
        if pat not in hlsl:
            raise SystemExit(f"d3d12/gen_shaders: the flat input {n} is not copied from stage_input as expected")
        hlsl = hlsl.replace(pat, f"    {n} = GetAttributeAtVertex(stage_input.{n}, 2);")
    return hlsl, bool(names)


def translate(name: str, stage: str, src: str, td: str, wide: bool):
    glsl = os.path.join(td, f"{name}.{stage}")
    spv = os.path.join(td, f"{name}.spv")
    hlsl_path = os.path.join(td, f"{name}.hlsl")
    with open(glsl, "w", encoding="utf-8") as f:
        f.write(src)
    run([GLSLC, "--target-env=vulkan1.3", f"-fshader-stage={stage}", glsl, "-o", spv])
    cmd = [SPIRV_CROSS, "--hlsl", "--shader-model", "66", "--hlsl-support-nonzero-basevertex-baseinstance",
           "--hlsl-basevertex-baseinstance-binding", "1", str(PUSH_SPACE)]
    if stage == "vert":
        cmd += ["--flip-vert-y", "--fixup-clipspace"]
    if wide:  # (64-bit integers read from a buffer: Load<uint64_t>, shader model 6.2's templated loads)
        cmd += ["--hlsl-enable-16bit-types"]
    cmd += ["--output", hlsl_path, spv]
    run(cmd)
    with open(hlsl_path, encoding="utf-8") as f:
        hlsl = f.read()
    hlsl, res, uses_push = remap(hlsl)
    base_instance = "SPIRV_Cross_BaseInstance" in hlsl or "SPIRV_Cross_BaseVertex" in hlsl
    flat = False
    if stage == "frag":
        hlsl, flat = flat_from_last_vertex(hlsl)
        # (debugging: RAC_D3D12_DBGOUT=<shader>:<expression> - that fragment shader's colour replaced by the HLSL expression)
        dbg = os.environ.get("RAC_D3D12_DBGOUT", "")
        if dbg.startswith(name + ":"):
            hlsl = hlsl.replace("    stage_output.FragColor = FragColor;", f"    stage_output.FragColor = {dbg[len(name) + 1:]};")
            hlsl = hlsl.replace("    stage_output.FragFactor = FragFactor;", "    stage_output.FragFactor = 0.0f.xxxx;")
            if os.environ.get("RAC_D3D12_DBGSKIP"):  # (and its own code skipped: no discard)
                hlsl = hlsl.replace("    frag_main();\n", "")
    with open(hlsl_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(hlsl)
    dxil = b""
    if DXC:
        out = os.path.join(td, f"{name}.dxil")
        dxil = dxc(hlsl_path, PROFILE[stage], "main", out, ["-enable-16bit-types"] if wide else [])
    return hlsl, dxil, res, uses_push, base_instance, flat


def dxc(hlsl_path: str, profile: str, entry: str, out: str, extra) -> bytes:
    run([DXC, "-nologo", "-T", profile, "-E", entry, "-O3", "-Qstrip_debug", "-Qstrip_reflect"] + extra + ["-Fo", out, hlsl_path])
    with open(out, "rb") as f:
        return f.read()


# ---- the layer's own shaders (src/rac/vk/d3d12): the blits (vkCmdBlitImage, vk::blit_image, the present's flip) ----
# A quad over the viewport (the destination rectangle), its corners' texture coordinates uv0 (the rectangle's left and top
# row) and uv1 (right, bottom); the source one level and layer of a Texture2DArray (its view holds just those).
BLIT_HLSL = r"""
cbuffer Blit : register(b0) { float4 uv0; float4 uv1; uint use_linear; uint3 pad; };
Texture2DArray<float4> src : register(t0);
Texture2DArray<float> src_depth : register(t0);
SamplerState s_point : register(s0);
SamplerState s_linear : register(s1);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V vs(uint id : SV_VertexID) {
    float2 t = float2(id & 1, id >> 1);
    V o;
    o.pos = float4(t.x * 2.0 - 1.0, 1.0 - t.y * 2.0, 0.0, 1.0);
    o.uv = lerp(uv0.xy, uv1.xy, t);
    return o;
}
float4 ps(V i) : SV_Target {
    return use_linear != 0 ? src.SampleLevel(s_linear, float3(i.uv, 0.0), 0.0) : src.SampleLevel(s_point, float3(i.uv, 0.0), 0.0);
}
float ps_depth(V i) : SV_Depth { return src_depth.SampleLevel(s_point, float3(i.uv, 0.0), 0.0); }
"""
UTIL = [
    ("kD3d12BlitVs", "vs_6_6", "vs", BLIT_HLSL),
    ("kD3d12BlitPs", "ps_6_6", "ps", BLIT_HLSL),
    ("kD3d12BlitDepthPs", "ps_6_6", "ps_depth", BLIT_HLSL),
]


def write_if_changed(path: str, text: str) -> None:
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            if f.read() == text:
                return
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def array_of(name: str, data: bytes):
    lines = [f"const unsigned char {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 32):
        lines.append("    " + ",".join(str(x) for x in data[i:i + 32]) + ",")
    return lines + ["};"]


def generate(out_dir, shaders, spirv_header, spirv_namespace, namespace, source=None, wide=(), tools=("glslc", "spirv-cross", "")):
    global GLSLC, SPIRV_CROSS, DXC
    GLSLC, SPIRV_CROSS, DXC = ["" if t == "none" or t.endswith("NOTFOUND") else t for t in tools]
    on = bool(GLSLC and SPIRV_CROSS and DXC)
    shaders_dir = os.path.join(out_dir, "shaders")
    os.makedirs(shaders_dir, exist_ok=True)
    head = "// Made by rac-engine's tools/d3d12/gen_shaders.py when the game is built - not in the repository."
    arrays, rows = [], []
    if on:
        with tempfile.TemporaryDirectory() as td:
            def one(sh):
                name, stage, src = sh
                return translate(name, stage, source(name, stage, src) if source else src, td, name in wide)

            # (each shader is three programs run one after the other: a few at a time, half the machine left to the rest of the build)
            with ThreadPoolExecutor(max(1, (os.cpu_count() or 2) // 2)) as pool:
                made = list(pool.map(one, shaders))
            for (name, stage, _), (hlsl, dxil, res, uses_push, base_instance, flat) in zip(shaders, made):
                write_if_changed(os.path.join(shaders_dir, f"{name}.hlsl"),
                                 f"// {name} ({stage}): made by rac-engine's tools/d3d12/gen_shaders.py - do not edit.\n" + hlsl)
                arrays += array_of(name, dxil)
                ent = ", ".join(f"{{{s}, {b}, {k}, {v}, {r}, {sp}, {n}}}" for s, b, k, v, r, sp, n in sorted(res))
                rows.append(f'        {{"{name}", {spirv_namespace}::{name}, dxil::{name}, sizeof dxil::{name}, "{stage}", '
                            f"{str(uses_push).lower()}, {str(base_instance).lower()}, {str(flat).lower()}, {{{ent}}}}},")
            for name, profile, entry, src in UTIL:
                path = os.path.join(td, f"{name}.hlsl")
                with open(path, "w", encoding="utf-8") as f:
                    f.write(src)
                arrays += array_of(name, dxc(path, profile, entry, os.path.join(td, f"{name}.dxil"), []))
                rows.append(f'        {{"{name}", nullptr, dxil::{name}, sizeof dxil::{name}, "{profile[:2]}", false, false, false, {{}}}},')
    cpp = [head, "#include <rac/vk/d3d12/d3d12_host.h>", f"#include <{spirv_header}>", "",
           "namespace {", "namespace dxil {"] + arrays + ["}  // namespace dxil", "}  // namespace", "", f"namespace {namespace} {{", "",
           "void register_d3d12_shaders();  // (the game's own declaration, where it calls it)", "void register_d3d12_shaders() {"]
    if on:
        cpp += ["    using namespace rac::d3d12;  // (the kinds and the views)", "    set_shaders({"] + rows + ["    });"]
    else:
        cpp += ["    // (no dxc, spirv-cross or glslc when it was built: no table, Direct3D 12 does not start)"]
    cpp += ["}", "", f"}}  // namespace {namespace}", ""]
    write_if_changed(os.path.join(out_dir, "d3d12_shader_table.cpp"), "\n".join(cpp))
    if on:
        print(f"[d3d12] {len(shaders)} shaders compiled with {os.path.basename(DXC)}")
    else:
        print(f"[d3d12] {len(shaders)} shaders left out (no dxc): the Direct3D 12 renderer will not start")
