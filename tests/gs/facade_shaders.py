#!/usr/bin/env python3
"""docs/gs.md G2b: rac2's GS shaders (src/render/vk/shaders) on rac::gpu::Device's bindings, nothing else changed.
    facade_shaders.py <rac2 shaders dir> <out dir>
The texture (set 0 binding 0) is the facade's frame (binding 9: a one-layer Texture, a Target or a Picture); the target's pixel of
gs_fetch.frag (set 0 binding 1) the facade's reads_target input (set 1 binding 0, as gs_dst.frag's already is); the CLUT, after
GsPush in the push constants, the facade's inline data (binding 10); the ties' templates and instances (set 2 bindings 1 and 2)
the facade's storage buffers 0 and 1 (mrp_tfrag.comp's records and vertices already are). Each change is matched exactly once, or the script fails."""
import pathlib, shutil, sys

src, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
CHANGES = [
    ("layout(set = 0, binding = 0) uniform sampler2D tex;",
     "layout(set = 0, binding = 9) uniform sampler2D tex;"),
    ("layout(input_attachment_index = 0, set = 0, binding = 1) uniform subpassInput fb;",
     "layout(input_attachment_index = 0, set = 1, binding = 0) uniform subpassInput fb;"),
    ("    uint pal[256];   // its CLUT (texel() returns pal[index])\n} pc;\n",
     "} pc;\nlayout(set = 0, binding = 10, std430) readonly buffer Clut { uint pal[256]; } clut;  // its CLUT (texel() returns pal[index])\n"),
    ("pc.pal[", "clut.pal["),
]
text = (src / "gs_main.glsl").read_text()
for a, b in CHANGES:
    n = text.count(a)
    if n != 1:
        sys.exit(f"facade_shaders: {a!r} found {n} times in gs_main.glsl")
    text = text.replace(a, b)
(out / "gs_main.glsl").write_text(text)
for f in ["gs_vert.glsl", "gs.vert", "gs.frag", "gs_early.frag", "gs_fetch.frag", "gs_dst.frag", "mrp_gs.vert", "mrp_gsz.vert",
          "tie.vert", "mrp_tie.vert", "mrp_tie_inst.vert", "mrp_tfrag.comp", "gs_simple.frag", "gs_simple_early.frag"]:
    shutil.copy(src / f, out / f)
# (G4.4b) the ties' buffers, rac2's set 2 bindings 1 and 2, the facade's storage buffers 0 and 1 (the check, testing only: not here)
TIE = [
    ("layout(std430, set = 2, binding = 1) readonly buffer Templates", "layout(std430, set = 0, binding = 0) readonly buffer Templates"),
    ("layout(std430, set = 2, binding = 2) readonly buffer Instances", "layout(std430, set = 0, binding = 1) readonly buffer Instances"),
]
text = (src / "tie_main.glsl").read_text()
for a, b in TIE:
    n = text.count(a)
    if n != 1:
        sys.exit(f"facade_shaders: {a!r} found {n} times in tie_main.glsl")
    text = text.replace(a, b)
(out / "tie_main.glsl").write_text(text)
