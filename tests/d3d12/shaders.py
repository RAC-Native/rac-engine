#!/usr/bin/env python3
"""tests/d3d12's shaders: vertices pulled from a buffer by gl_VertexIndex, as the games' world does, and a texture array's levels.

    shaders.py --spirv <out dir> <glslc>                                       test_shaders.h, the SPIR-V
    shaders.py <out dir> <engine>/tools/d3d12 <glslc> <spirv-cross> <dxc>      the Direct3D 12 table (rac_vk_d3d12_shaders)

No flat input: the layer reads those through the barycentrics, which a software Vulkan driver under vkd3d-proton does not have.
"""

import os
import struct
import subprocess
import sys

PUSH = """
layout(push_constant) uniform Push { vec2 size; float z; float level; } pc;
"""
# (a rectangle a vertex group of six: x0 y0 x1 y1 in pixels; the instance chooses the layer and the shade; the texture
# read a little to the side, so that no pixel's centre is on the edge of two texels)
PULL_VS = """#version 450
""" + PUSH + """
layout(std430, set = 0, binding = 0) readonly buffer Rects { vec4 rect[]; };
layout(location = 0) out vec3 vUv;
layout(location = 1) out vec4 vCol;
void main() {
    vec4 r = rect[gl_VertexIndex / 6];
    int k = gl_VertexIndex % 6;
    vec2 t = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : 0.0, k == 2 || k == 4 || k == 5 ? 1.0 : 0.0);
    gl_Position = vec4(mix(r.xy, r.zw, t) / pc.size * 2.0 - 1.0, pc.z, 1.0);
    vUv = vec3(t + 0.0015, float(gl_InstanceIndex % 4));
    vCol = vec4(1.0, 1.0 - float(gl_InstanceIndex) / 16.0, float(gl_VertexIndex / 6) / 32.0, 1.0);
}
"""
# (its push constants under another name: a game calls them what it likes, and rac3's got no register, 2026-12-25)
TEX_FS = """#version 450
""" + PUSH.replace("Push", "TexPush") + """
layout(set = 0, binding = 1) uniform sampler2DArray uTex;
layout(location = 0) in vec3 vUv;
layout(location = 1) in vec4 vCol;
layout(location = 0) out vec4 FragColor;
void main() { FragColor = textureLod(uTex, vUv, pc.level) * vCol; }
"""
SHADERS = [("kPullVs", "vert", PULL_VS), ("kTexFs", "frag", TEX_FS)]


def spirv(out_dir: str, glslc: str) -> None:
    os.makedirs(out_dir, exist_ok=True)
    text = ["#pragma once", "#include <cstdint>", "namespace test::shaders {"]
    for name, stage, src in SHADERS:
        out = os.path.join(out_dir, name + ".spv")
        subprocess.run([glslc, "--target-env=vulkan1.3", f"-fshader-stage={stage}", "-", "-o", out], input=src.encode(), check=True)
        with open(out, "rb") as f:
            data = f.read()
        words = ",".join(str(w) for w in struct.unpack(f"<{len(data) // 4}I", data))
        text.append(f"inline constexpr uint32_t {name}[] = {{{words}}};")
    text.append("}  // namespace test::shaders\n")
    with open(os.path.join(out_dir, "test_shaders.h"), "w", encoding="utf-8") as f:
        f.write("\n".join(text))


if __name__ == "__main__":
    if sys.argv[1] == "--spirv":
        spirv(sys.argv[2], sys.argv[3])
    else:
        sys.path.insert(0, sys.argv[2])
        import gen_shaders

        gen_shaders.generate(sys.argv[1], SHADERS, spirv_header="test_shaders.h", spirv_namespace="test::shaders", namespace="test",
                             tools=sys.argv[3:6])
