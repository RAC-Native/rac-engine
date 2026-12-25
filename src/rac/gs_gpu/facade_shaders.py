#!/usr/bin/env python3
"""docs/gs.md G2b: the GS core's game's shaders (its src/render/vk/shaders) on rac::gpu::Device's
bindings, nothing else changed.
    facade_shaders.py <the game's shaders dir> <out dir>
The texture (set 0 binding 0) is the facade's frame (binding 9: a one-layer Texture, a Target or a Picture); the target's pixel of
gs_fetch.frag (set 0 binding 1) the facade's reads_target input (set 1 binding 0, as gs_dst.frag's already is); the CLUT, after
GsPush in the push constants, the facade's inline data (binding 10); the ties' templates and instances (set 2 bindings 1 and 2)
the facade's storage buffers 0 and 1 (mrp_tfrag.comp's records and vertices already are). Each change is matched exactly once, or the script fails."""
import pathlib, re, shutil, sys

src, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
CHANGES = [
    ("layout(set = 0, binding = 0) uniform sampler2D tex;",
     "layout(set = 0, binding = 9) uniform sampler2D tex;"),
    ("layout(input_attachment_index = 0, set = 0, binding = 1) uniform subpassInput fb;",
     "layout(input_attachment_index = 0, set = 1, binding = 0) uniform subpassInput fb;"),
    # (the CLUT out of the push constants: rac2's line at 9883cd7, and with native/1.0's NO_PAL guard -- 6f99b2a -- its comment's
    # second line too; the guard left around nothing)
    (re.compile(r"    uint pal\[256\];[^\n]*\n(?:                     //[^\n]*\n)?((?:#endif\n)?)\} pc;\n"),
     "\\1} pc;\nlayout(set = 0, binding = 10, std430) readonly buffer Clut { uint pal[256]; } clut;  // its CLUT (texel() returns pal[index])\n"),
    ("pc.pal[", "clut.pal["),
]
text = (src / "gs_main.glsl").read_text()
for a, b in CHANGES:
    n = len(a.findall(text)) if isinstance(a, re.Pattern) else text.count(a)
    if n != 1:
        sys.exit(f"facade_shaders: {getattr(a, 'pattern', a)!r} found {n} times in gs_main.glsl")
    text = a.sub(b, text) if isinstance(a, re.Pattern) else text.replace(a, b)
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
# (G4.4d) the MRP's ambient occlusion: the depth (rac2's set 0 binding 0) the facade's frame (binding 9), its source (binding 1)
# the facade's second frame (binding 11). Absent in a rac2 before the AO: none made.
if (src / "mrp_ao_common.glsl").exists():
    AO = [
        ("layout(set = 0, binding = 0) uniform sampler2D uDepth;", "layout(set = 0, binding = 9) uniform sampler2D uDepth;"),
        ("layout(set = 0, binding = 1) uniform sampler2D uSrc;", "layout(set = 0, binding = 11) uniform sampler2D uSrc;"),
    ]
    text = (src / "mrp_ao_common.glsl").read_text()
    for a, b in AO:
        n = text.count(a)
        if n != 1:
            sys.exit(f"facade_shaders: {a!r} found {n} times in mrp_ao_common.glsl")
        text = text.replace(a, b)
    # (the mobys' marks, the depth's stencil as an integer texture: Bindings has none, and GsCaps::ao_marks is false on the facade --
    # rac2's own device binds a texel of 0 then. In a rac2 from 5062b20 on)
    marks = re.compile(r"layout\(set = 0, binding = 2\) uniform usampler2D uMarks;[^\n]*\n")
    text, marked = marks.subn("", text)
    (out / "mrp_ao_common.glsl").write_text(text)
    # (its MXAO's head: rac2's own copy, or from 2026-12-23 the engine's bodies through rac2's hooks -- rac/look/glsl.h, the
    # bodies' files on glslc's include path, FacadeShaders.cmake)
    head = "mrp_look_hooks.glsl" if (src / "mrp_look_hooks.glsl").exists() else "mrp_mxao_head.glsl"
    for f in ["mrp_ao.vert", "mrp_mxao_pyr.frag", "mrp_mxao.frag", "mrp_ao_blur.frag", head]:
        shutil.copy(src / f, out / f)
    if marked:
        text, n = re.subn(r"texture\(uMarks, [^;{}]*?\)\.r\b", "0u", (out / "mrp_ao_blur.frag").read_text())
        if n != 1:
            sys.exit(f"facade_shaders: uMarks read {n} times in mrp_ao_blur.frag")
        (out / "mrp_ao_blur.frag").write_text(text)
