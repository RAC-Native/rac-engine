#!/usr/bin/env python3
"""tools/gx2/gx2_shaders.py: the native renderers' shaders compiled into .gsh files (CafeGLSL's glslcompiler) for rac::gpu's GX2 device
(src/rac/gx2/gpu_gx2_device.h says what it expects of them).

  gx2_shaders.py --glslc <CafeGLSL's bin/glslcompiler> --out <dir> [--keep] [--converted] [NAME ...]

NAME: the build's name of a shader (world_vert, world_terrain_vert, world_cutout_frag ... as rac_engine_scene_shaders names its
SPIR-V; none: the world's seven). Each is compiled alone (-vs or -ps) into <dir>/<name>.gsh; --keep writes the GLSL given to the compiler
beside it (<name>.vert / <name>.frag).

The world's seven are written for this GPU (src/rac/gx2/shaders: what is said there and in world.vert's head), after the scene's own of the
same names; when one of those changes (FOLLOWS, their sums) the tool says so: look at what changed, bring it over, write the new sum.
--converted: the scene's Vulkan GLSL itself, turned as below, which draws the same picture four times dearer (for comparing).

What changes in a converted one (GLSL 450 for Vulkan -> 330 for CafeGLSL; the device's side in gpu_gx2_device.cpp):
- #include "x.glsl" put in (from the shaders' folder), the defines after #version; #version 330 core and the extensions CafeGLSL
  has for the packing functions and the bits of floats;
- a storage buffer (layout(std430, binding = N) readonly buffer B { T name[]; }) becomes `usampler2D rac_buf_N`, an R32UI texture
  of the buffer's 32-bit words, 2048 a row (kBufferRow): name[i] becomes name_at(i), which reads T's words from it and puts them
  together. T is a struct of 32-bit scalars and arrays of them (float, int, uint), or one such scalar. The words start at
  rac_offs[N] (the binding's offset, in words);
- gl_VertexIndex / gl_InstanceIndex: gl_VertexID / gl_InstanceID plus the draw's base vertex / first instance (rac_draw.x / .y):
  the device draws with neither and passes them in the block RacDraw;
- the push constants: a std140 block Push (the same layout as the push's std430 where all of it is vec4 / mat4, as the scene's);
- a sampler at binding N: `rac_tex_N` (the device finds its unit by that name); varyings without their locations (matched by name);
- the clip space as it is: GX2's y goes up where Vulkan's goes down, so the picture is the Vulkan device's turned over, rows from
  the bottom (as the PC's frame is kept: the scene's rows_up views come out upright); the device sets the winding and the rectangles that
  go with the turned picture; the view's depth is made for z -w .. w (gpu_gx2_device.h); `invariant gl_Position` dropped.
Refused (an error): a storage buffer written by the shader, a block of another kind, gl_ClipDistance, an input attachment.
"""
import argparse
import hashlib
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SRC = HERE.parent.parent / "src/rac/scene/shaders"
OWN = HERE.parent.parent / "src/rac/gx2/shaders"  # the ones written for this GPU, by the same file names and defines
ROW_LOG2 = 11  # gpu_gx2_device.h's kBufferRowLog2: 2048 words a row

# name -> (file, defines): rac_engine_scene_shaders' list (cmake/RacEngine.cmake), by the names its SPIR-V has
SHADERS = {
    "world_vert": ("world.vert", []),
    "world_frag": ("world.frag", []),
    "world_cutout_frag": ("world.frag", ["CUTOUT"]),
    "world_fringe_frag": ("world.frag", ["FRINGE"]),
    "world_terrain_vert": ("world.vert", ["TERRAIN"]),
    "world_stand_in_vert": ("world.vert", ["STAND_IN"]),
    "world_still_vert": ("world.vert", ["STILL"]),  # (this GPU's alone: world_still.h)
}
# the scene's shaders the ones of OWN were written after: sha256's first 16 digits
FOLLOWS = {"world.vert": "80e68737a7791ada", "world.frag": "a4132bd74af14ebe"}
WORLD = ["world_vert", "world_frag", "world_cutout_frag", "world_fringe_frag", "world_terrain_vert", "world_stand_in_vert", "world_still_vert"]

EXT = ("#version 330 core\n#extension GL_ARB_shading_language_packing : enable\n#extension GL_ARB_shader_bit_encoding : enable\n"
       "#extension GL_ARB_gpu_shader5 : enable\n")


class Refused(Exception):
    pass


def includes(s, seen=()):
    def put(m):
        name = m.group(1)
        if name in seen:
            raise Refused("%s includes itself" % name)
        return includes((SRC / name).read_text(), seen + (name,))
    return re.sub(r'^[ \t]*#include "([^"]+)"[^\n]*$', put, s, flags=re.M)


def matching(s, i, open_c, close_c):
    """s[i] is open_c: the index after its matching close_c"""
    d = 0
    for k in range(i, len(s)):
        if s[k] == open_c:
            d += 1
        elif s[k] == close_c:
            d -= 1
            if d == 0:
                return k + 1
    raise Refused("no %s for the %s at %d" % (close_c, open_c, i))


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", " ", s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def struct_fields(s):
    """the structs' fields: name -> [(type, name, count)] (count 0: a scalar)"""
    out = {}
    for m in re.finditer(r"\bstruct\s+(\w+)\s*\{([^}]*)\}", s):
        fields = []
        for decl in m.group(2).split(";"):
            decl = decl.strip()
            if not decl:
                continue
            t, rest = decl.split(None, 1)
            for part in rest.split(","):
                part = part.strip()
                a = re.match(r"(\w+)\s*\[\s*(\d+)\s*\]$", part)
                if a:
                    fields.append((t, a.group(1), int(a.group(2))))
                else:
                    fields.append((t, part, 0))
        out[m.group(1)] = fields
    return out


def word(t, expr):
    if t == "uint":
        return expr
    if t == "int":
        return "int(%s)" % expr
    if t == "float":
        return "uintBitsToFloat(%s)" % expr
    raise Refused("a storage buffer's field of type %s (32-bit scalars only)" % t)


def accessor(binding, elem, name, structs):
    fetch = "rac_word_%d" % binding
    lines = ["uint %s(uint w) { w += rac_offs[%d].x; return texelFetch(rac_buf_%d, ivec2(int(w & %du), int(w >> %du)), 0).x; }"
             % (fetch, binding, binding, (1 << ROW_LOG2) - 1, ROW_LOG2)]
    if elem in ("uint", "int", "float"):
        lines.append("%s %s_at(uint i) { return %s; }" % (elem, name, word(elem, "%s(i)" % fetch)))
        return "\n".join(lines) + "\n"
    if elem not in structs:
        raise Refused("a storage buffer of %s, not a struct of scalars" % elem)
    fields = structs[elem]
    n = sum(max(c, 1) for _, _, c in fields)
    body = ["    uint b = i * %du;" % n, "    %s r;" % elem]
    k = 0
    for t, f, c in fields:
        if c == 0:
            body.append("    r.%s = %s;" % (f, word(t, "%s(b + %du)" % (fetch, k))))
            k += 1
        else:
            for j in range(c):
                body.append("    r.%s[%d] = %s;" % (f, j, word(t, "%s(b + %du)" % (fetch, k))))
                k += 1
    body.append("    return r;")
    lines.append("%s %s_at(uint i) {\n%s\n}" % (elem, name, "\n".join(body)))
    return "\n".join(lines) + "\n"


def replace_index(s, name):
    """name[expr] -> name_at(uint(expr)), brackets nested"""
    out, i = [], 0
    pat = re.compile(r"(?<![\w.])%s\s*\[" % re.escape(name))
    while True:
        m = pat.search(s, i)
        if not m:
            out.append(s[i:])
            return "".join(out)
        j = m.end() - 1
        k = matching(s, j, "[", "]")
        inner = replace_index(s[j + 1:k - 1], name)
        out.append(s[i:m.start()] + "%s_at(uint(%s))" % (name, inner))
        i = k


def convert(file, defs, stage):
    s = (SRC / file).read_text()
    if not s.startswith("#version 450"):
        raise Refused("%s: not #version 450" % file)
    s = re.sub(r"^#extension GL_GOOGLE_include_directive[^\n]*\n", "", s, flags=re.M)
    s = preprocessed_view(s, defs)  # (the branches the defines leave, before the files they include are put in)
    s = includes(s)
    s = preprocessed_view(s, defs)
    s = s.replace("#version 450\n", EXT + "".join("#define %s 1\n" % d for d in defs), 1)
    if "gl_ClipDistance" in strip_comments(s):
        raise Refused("%s %s: gl_ClipDistance" % (file, defs))
    if re.search(r"subpassInput|input_attachment_index", s):
        raise Refused("%s: an input attachment" % file)
    structs = struct_fields(strip_comments(s))
    head = []
    # the storage buffers
    def ssbo(m):
        binding, body = int(m.group(1)), m.group(3)
        if m.group(2).strip() != "readonly":
            raise Refused("%s: a storage buffer the shader writes (binding %d)" % (file, binding))
        a = re.match(r"\s*(\w+)\s+(\w+)\s*\[\s*\]\s*;\s*$", body)
        if not a:
            raise Refused("%s: storage buffer %d is not one array (%s)" % (file, binding, body.strip()))
        ssbo.found.append((binding, a.group(1), a.group(2)))
        return "uniform usampler2D rac_buf_%d;\n" % binding
    ssbo.found = []
    s = re.sub(r"layout\(\s*std430\s*,\s*binding\s*=\s*(\d+)\s*\)\s*(readonly\s+|)buffer\s+\w+\s*\{([^}]*)\}\s*;\n", ssbo, s)
    if re.search(r"\bbuffer\s+\w+\s*\{", strip_comments(s)):
        raise Refused("%s: a storage buffer of another layout" % file)
    # the accessors go after the last struct their element type needs: where the buffer was declared
    for binding, elem, name in ssbo.found:
        decl = "uniform usampler2D rac_buf_%d;\n" % binding
        s = s.replace(decl, decl + accessor(binding, elem, name, structs), 1)
        s = replace_index(s, name)
    # the push constants and the draw's own block
    s = re.sub(r"layout\(\s*push_constant\s*\)\s*uniform\s+Push", "layout(std140) uniform Push", s)
    if re.search(r"layout\(\s*push_constant", s):
        raise Refused("%s: a push block not named Push" % file)
    s = re.sub(r"layout\(\s*(std140\s*,\s*)?binding\s*=\s*\d+\s*\)\s*uniform\s+(?!sampler|usampler|isampler)\w+\s*\{",
               lambda m: (_ for _ in ()).throw(Refused("%s: a uniform block at a binding" % file)), s)
    # samplers by binding -> rac_tex_N
    for m in list(re.finditer(r"layout\(\s*binding\s*=\s*(\d+)\s*\)\s*uniform\s+(\w*sampler\w+)\s+(\w+)\s*;", s)):
        binding, typ, name = m.group(1), m.group(2), m.group(3)
        s = s.replace(m.group(0), "uniform %s rac_tex_%s;" % (typ, binding), 1)
        s = re.sub(r"(?<![\w.])%s(?!\w)" % re.escape(name), "rac_tex_%s" % binding, s)
    draw_block = "layout(std140) uniform RacDraw { uvec4 rac_draw; uvec4 rac_offs[8]; };\n"
    if stage == "vert":
        s = s.replace("gl_VertexIndex", "int(uint(gl_VertexID) + rac_draw.x)")
        s = s.replace("gl_InstanceIndex", "int(uint(gl_InstanceID) + rac_draw.y)")
        s = re.sub(r"^[ \t]*invariant\s+gl_Position\s*;[^\n]*\n", "", s, flags=re.M)
        # varyings: no locations
        s = re.sub(r"layout\(\s*location\s*=\s*\d+\s*\)\s*(?=((noperspective|flat|smooth)\s+)?out\s)", "", s)
    else:
        s = re.sub(r"layout\(\s*location\s*=\s*\d+\s*\)\s*(?=((noperspective|flat|smooth)\s+)?in\s)", "", s)
    if "rac_offs" in s or "rac_draw" in s:
        # before the first use: after the defines, past the version and the extensions
        at = s.index("\n", s.index("#extension GL_ARB_gpu_shader5")) + 1
        s = s[:at] + draw_block + s[at:]
    return s


def preprocessed_view(s, defs):
    """the source as the active #ifdef branches leave it (a rough pass: #ifdef/#ifndef/#if defined/#elif/#else/#endif)"""
    out, stack = [], []
    defined = set(defs)
    def cond(line):
        line = line.strip()
        if line.startswith("#ifdef"):
            return line.split()[1] in defined
        if line.startswith("#ifndef"):
            return line.split()[1] not in defined
        expr = re.sub(r"^#(el)?if\s+", "", line)
        expr = re.sub(r"defined\s*\(\s*(\w+)\s*\)", lambda m: "True" if m.group(1) in defined else "False", expr)
        expr = expr.replace("||", " or ").replace("&&", " and ").replace("!", " not ")
        try:
            return bool(eval(expr, {}, {}))
        except Exception:
            return True
    for line in s.splitlines():
        t = line.strip()
        if t.startswith(("#ifdef", "#ifndef", "#if ")):
            parent = all(x[0] for x in stack)
            c = cond(t)
            stack.append([parent and c, c])
            continue
        if t.startswith("#elif"):
            parent = all(x[0] for x in stack[:-1])
            c = (not stack[-1][1]) and cond(t)
            stack[-1] = [parent and c, stack[-1][1] or c]
            continue
        if t.startswith("#else"):
            parent = all(x[0] for x in stack[:-1])
            stack[-1] = [parent and not stack[-1][1], True]
            continue
        if t.startswith("#endif"):
            stack.pop()
            continue
        if all(x[0] for x in stack):
            out.append(line)
    return "\n".join(out) + "\n"


def own(file, defs):
    """a shader of OWN: its defines after #version"""
    text = (OWN / file).read_text()
    first, rest = text.split("\n", 1)
    if not first.startswith("#version"):
        raise Refused("%s: its first line is not #version" % file)
    return first + "\n" + "".join("#define %s\n" % d for d in defs) + rest


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glslc", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--converted", action="store_true")
    ap.add_argument("names", nargs="*")
    a = ap.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    bad = 0
    for file, was in FOLLOWS.items():
        now = hashlib.sha256((SRC / file).read_bytes()).hexdigest()[:16]
        if now != was and not a.converted:
            print("gx2_shaders: src/rac/scene/shaders/%s changed (%s, not %s) since src/rac/gx2/shaders/%s was written after it" % (file, now, was, file), file=sys.stderr)
    for name in a.names or WORLD:
        file, defs = SHADERS[name]
        stage = file.rsplit(".", 1)[1]
        try:
            text = own(file, defs) if (OWN / file).is_file() and not a.converted else convert(file, defs, stage)
        except Refused as e:
            print("gx2_shaders: %s: %s" % (name, e), file=sys.stderr)
            bad += 1
            continue
        tmp = out / ("%s.%s" % (name, stage))
        tmp.write_text(text)
        gsh = out / ("%s.gsh" % name)
        r = subprocess.run([a.glslc, "-vs" if stage == "vert" else "-ps", str(tmp), "-o", str(gsh), "--uniform-mode", "block"],
                           capture_output=True, text=True)
        if r.returncode != 0 or not gsh.is_file():
            print("gx2_shaders: %s: the compiler refused it (exit %d)\n%s%s" % (name, r.returncode, r.stdout, r.stderr), file=sys.stderr)
            bad += 1
        if not a.keep:
            tmp.unlink()
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
