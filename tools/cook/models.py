#!/usr/bin/env python3
"""tools/cook/models.py - models in and out between glTF 2.0 and the OBJ files the mods' levels use (docs/modding.md,
section 4, "L2": the cooker's first converters; rac1-native-game docs/mods.md: `meshes.obj` with its .mtl and PNG
textures, `collision.obj`, a class's `<model.obj>`). Python alone.

    python3 tools/cook/models.py import <model.gltf|model.glb> <out.obj>   glTF to OBJ + .mtl + the textures as PNG files
    python3 tools/cook/models.py export <model.obj> <out.gltf>             OBJ (+ .mtl) to glTF, the buffer and the PNGs inside

The axes: glTF's up is +Y, the games' (and the OBJ files written here) +Z: a glTF point (x, y, z) is the game's
(x, -z, y), and back. UVs: glTF's v runs down from the top, OBJ's up from the bottom (v' = 1 - v). Every node's
transform (matrix, or translation / rotation / scale) is applied to its mesh. Triangles only (glTF mode 4; an OBJ's
polygons become fans). Each glTF material is an OBJ material with its base colour texture (map_Kd) and factor (Kd).
"""
import base64
import json
import math
import os
import struct
import sys

COMPONENT = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
COUNT = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def f32(v):
    return struct.unpack("<f", struct.pack("<f", v))[0]


# ---- glTF ----

def load_gltf(path):
    """(document, [buffers' bytes]) of a .gltf (buffers in data URIs or files beside it) or a .glb."""
    with open(path, "rb") as f:
        data = f.read()
    base = os.path.dirname(os.path.abspath(path))
    glb_bin = None
    if data[:4] == b"glTF":
        _, _, length = struct.unpack_from("<3I", data, 0)
        p, doc = 12, None
        while p < length:
            n, kind = struct.unpack_from("<2I", data, p)
            chunk = data[p + 8:p + 8 + n]
            if kind == 0x4E4F534A:
                doc = json.loads(chunk)
            elif kind == 0x004E4942:
                glb_bin = chunk
            p += 8 + n
    else:
        doc = json.loads(data)
    buffers = []
    for i, b in enumerate(doc.get("buffers", [])):
        uri = b.get("uri")
        if uri is None:
            buffers.append(glb_bin or b"")
        elif uri.startswith("data:"):
            buffers.append(base64.b64decode(uri.split(",", 1)[1]))
        else:
            with open(inside(base, uri), "rb") as f:
                buffers.append(f.read())
    return doc, buffers, base


def inside(base, uri):
    """A glTF's file uri as a path under the model's own folder; an absolute path or one that climbs out is refused"""
    from urllib.parse import unquote
    rel = unquote(uri)
    full = os.path.realpath(os.path.join(base, rel))
    root = os.path.realpath(base)
    if os.path.isabs(rel) or os.path.commonpath([root, full]) != root:
        raise ValueError(f"{uri}: outside the model's folder")
    return full


def accessor(doc, buffers, i):
    a = doc["accessors"][i]
    fmt, size = COMPONENT[a["componentType"]]
    n = COUNT[a["type"]]
    if "bufferView" not in a:
        return [tuple([0] * n)] * a["count"]
    v = doc["bufferViews"][a["bufferView"]]
    buf = buffers[v["buffer"]]
    start = v.get("byteOffset", 0) + a.get("byteOffset", 0)
    stride = v.get("byteStride", 0) or size * n
    out = []
    for k in range(a["count"]):
        vals = struct.unpack_from("<%d%s" % (n, fmt), buf, start + k * stride)
        if a.get("normalized"):
            vals = tuple(max(x / {"b": 127, "B": 255, "h": 32767, "H": 65535}[fmt], -1.0) for x in vals)
        out.append(vals)
    return out


def mat_mul(a, b):  # 4x4, column-major as glTF
    return [sum(a[r + 4 * k] * b[k + 4 * c] for k in range(4)) for c in range(4) for r in range(4)]


def node_matrix(node):
    if "matrix" in node:
        return list(node["matrix"])
    t = node.get("translation", [0, 0, 0])
    x, y, z, w = node.get("rotation", [0, 0, 0, 1])
    s = node.get("scale", [1, 1, 1])
    r = [1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
         2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
         2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0,
         0, 0, 0, 1]
    for c in range(3):
        for k in range(3):
            r[4 * c + k] *= s[c]
    r[12:15] = t
    return r


def apply(m, p, w=1.0):
    return tuple(m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r] * w for r in range(3))


def normal_matrix(m):
    """The inverse transpose of m's 3 x 3 part, as a 4 x 4 (column-major) for apply(..., w=0)."""
    a = [[m[4 * c + r] for c in range(3)] for r in range(3)]
    det = (a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
           a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0])) or 1.0
    cof = [[(a[(r + 1) % 3][(c + 1) % 3] * a[(r + 2) % 3][(c + 2) % 3] - a[(r + 1) % 3][(c + 2) % 3] * a[(r + 2) % 3][(c + 1) % 3]) / det
            for c in range(3)] for r in range(3)]  # (the inverse's transpose is the cofactors over the determinant)
    out = [0.0] * 16
    for r in range(3):
        for c in range(3):
            out[4 * c + r] = cof[r][c]
    out[15] = 1.0
    return out


def to_game(p):
    return (p[0] + 0.0, -p[2] + 0.0, p[1] + 0.0)  # (+ 0.0: no -0.0 from the negation)


def from_game(p):
    return (p[0] + 0.0, p[2] + 0.0, -p[1] + 0.0)


def gltf_to_obj(path, out_obj):
    doc, buffers, base = load_gltf(path)
    out_dir = os.path.dirname(os.path.abspath(out_obj))
    stem = os.path.splitext(os.path.basename(out_obj))[0]
    # the textures: each image a PNG beside the OBJ
    images = {}
    for i, img in enumerate(doc.get("images", [])):
        if "bufferView" in img:
            v = doc["bufferViews"][img["bufferView"]]
            data = buffers[v["buffer"]][v.get("byteOffset", 0):v.get("byteOffset", 0) + v["byteLength"]]
        elif img.get("uri", "").startswith("data:"):
            data = base64.b64decode(img["uri"].split(",", 1)[1])
        else:
            with open(inside(base, img["uri"]), "rb") as f:
                data = f.read()
        if data[:8] != b"\x89PNG\r\n\x1a\n":
            raise ValueError(f"image {i}: not a PNG (the mods' textures are PNG files: convert it first)")
        name = f"{stem}_{i}.png"
        with open(os.path.join(out_dir, name), "wb") as f:
            f.write(data)
        images[i] = name
    mtl = []
    for i, m in enumerate(doc.get("materials", [])):
        pbr = m.get("pbrMetallicRoughness", {})
        r, g, b, _ = pbr.get("baseColorFactor", [1, 1, 1, 1])
        mtl.append(f"newmtl {m.get('name') or f'material{i}'}\nKd {r:.6g} {g:.6g} {b:.6g}")
        tex = pbr.get("baseColorTexture")
        if tex is not None:
            src = doc["textures"][tex["index"]].get("source")
            if src in images:
                mtl[-1] += f"\nmap_Kd {images[src]}"
    lines = [f"# from {os.path.basename(path)} (tools/cook/models.py; z up)"]
    if mtl:
        lines.append(f"mtllib {stem}.mtl")
    counts = [0, 0, 0]  # v, vt, vn written so far

    def walk(ni, parent):
        node = doc["nodes"][ni]
        m = mat_mul(parent, node_matrix(node))
        if "mesh" in node:
            mesh = doc["meshes"][node["mesh"]]
            lines.append("o " + (node.get("name") or mesh.get("name") or f"mesh{node['mesh']}"))
            normal_m = normal_matrix(m)  # (the inverse transpose: right for a non-uniform scale too)
            for prim in mesh["primitives"]:
                if prim.get("mode", 4) != 4:
                    raise ValueError("a primitive that is not triangles (mode 4)")
                at = prim["attributes"]
                pos = [to_game(apply(m, p)) for p in accessor(doc, buffers, at["POSITION"])]
                uv = accessor(doc, buffers, at["TEXCOORD_0"]) if "TEXCOORD_0" in at else None
                nrm = None
                if "NORMAL" in at:
                    nrm = []
                    for n in accessor(doc, buffers, at["NORMAL"]):
                        v = to_game(apply(normal_m, n, 0.0))
                        ln = math.sqrt(sum(c * c for c in v)) or 1.0
                        nrm.append(tuple(c / ln for c in v))
                idx = [i[0] for i in accessor(doc, buffers, prim["indices"])] if "indices" in prim else list(range(len(pos)))
                if "material" in prim:
                    mm = doc["materials"][prim["material"]]
                    lines.append(f"usemtl {mm.get('name') or 'material%d' % prim['material']}")
                lines.extend("v %r %r %r" % tuple(f32(c) for c in p) for p in pos)
                if uv:
                    lines.extend("vt %r %r" % (f32(t[0]), f32(1.0 - t[1])) for t in uv)
                if nrm:
                    lines.extend("vn %r %r %r" % tuple(f32(c) for c in n) for n in nrm)
                det = (m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]))
                for k in range(0, len(idx) - 2, 3):
                    tri = idx[k:k + 3] if det >= 0 else [idx[k], idx[k + 2], idx[k + 1]]  # (a mirroring transform: the winding kept)
                    words = []
                    for i in tri:
                        v = str(counts[0] + i + 1)
                        t = str(counts[1] + i + 1) if uv else ""
                        n = str(counts[2] + i + 1) if nrm else ""
                        words.append(v + ("/" + t if t or n else "") + ("/" + n if n else ""))
                    lines.append("f " + " ".join(words))
                counts[0] += len(pos)
                counts[1] += len(uv) if uv else 0
                counts[2] += len(nrm) if nrm else 0
        for c in node.get("children", []):
            walk(c, m)

    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    scene = doc.get("scenes", [{"nodes": list(range(len(doc.get("nodes", []))))}])[doc.get("scene", 0)]
    for ni in scene["nodes"]:
        walk(ni, ident)
    with open(out_obj, "w") as f:
        f.write("\n".join(lines) + "\n")
    if mtl:
        with open(os.path.join(out_dir, stem + ".mtl"), "w") as f:
            f.write("\n\n".join(mtl) + "\n")


# ---- OBJ ----

def read_obj(path):
    """{objects: [{name, groups: [{material, tris: [((v, vt, vn) x 3)]}]}], v, vt, vn, materials: {name: {Kd, map_Kd}}}"""
    base = os.path.dirname(os.path.abspath(path))
    v, vt, vn, objects, materials = [], [], [], [], {}
    cur_obj, cur_mat = None, None

    def group():
        nonlocal cur_obj
        if cur_obj is None:
            cur_obj = {"name": "object", "groups": []}
            objects.append(cur_obj)
        if not cur_obj["groups"] or cur_obj["groups"][-1]["material"] != cur_mat:
            cur_obj["groups"].append({"material": cur_mat, "tris": []})
        return cur_obj["groups"][-1]

    def ref(word):
        parts = (word.split("/") + ["", ""])[:3]
        out = []
        for k, (s, lst) in enumerate(zip(parts, (v, vt, vn))):
            if s == "":
                out.append(None)
                continue
            i = int(s)
            out.append(i - 1 if i > 0 else len(lst) + i)
        return tuple(out)

    with open(path) as f:
        for line in f:
            w = line.split()
            if not w or w[0].startswith("#"):
                continue
            if w[0] == "v":
                v.append(tuple(float(x) for x in w[1:4]))
            elif w[0] == "vt":
                vt.append(tuple(float(x) for x in w[1:3]))
            elif w[0] == "vn":
                vn.append(tuple(float(x) for x in w[1:4]))
            elif w[0] in ("o", "g"):
                cur_obj = {"name": " ".join(w[1:]) or "object", "groups": []}
                objects.append(cur_obj)
            elif w[0] == "usemtl":
                cur_mat = " ".join(w[1:])
            elif w[0] == "f":
                r = [ref(x) for x in w[1:]]
                g = group()
                for k in range(1, len(r) - 1):
                    g["tris"].append((r[0], r[k], r[k + 1]))
            elif w[0] == "mtllib":
                name = None
                with open(os.path.join(base, " ".join(w[1:]))) as m:
                    for ml in m:
                        mw = ml.split()
                        if not mw:
                            continue
                        if mw[0] == "newmtl":
                            name = " ".join(mw[1:])
                            materials[name] = {"Kd": (1.0, 1.0, 1.0)}
                        elif mw[0] == "Kd" and name:
                            materials[name]["Kd"] = tuple(float(x) for x in mw[1:4])
                        elif mw[0] == "map_Kd" and name:
                            materials[name]["map_Kd"] = " ".join(mw[1:])
    return {"objects": [o for o in objects if o["groups"]], "v": v, "vt": vt, "vn": vn, "materials": materials, "base": base}


def obj_to_gltf(path, out_gltf):
    o = read_obj(path)
    doc = {"asset": {"version": "2.0", "generator": "rac-engine tools/cook/models.py"}, "scene": 0,
           "scenes": [{"nodes": []}], "nodes": [], "meshes": [], "accessors": [], "bufferViews": [], "buffers": []}
    buf = bytearray()
    mat_index, images = {}, {}

    def view(data, target=None):
        while len(buf) % 4:
            buf.append(0)
        doc["bufferViews"].append({"buffer": 0, "byteOffset": len(buf), "byteLength": len(data)})
        if target:
            doc["bufferViews"][-1]["target"] = target
        buf.extend(data)
        return len(doc["bufferViews"]) - 1

    def acc(values, n, ctype, kind, target, minmax=False):
        fmt = "f" if ctype == 5126 else "I"
        data = b"".join(struct.pack("<%d%s" % (n, fmt), *x) if n > 1 else struct.pack("<" + fmt, x) for x in values)
        a = {"bufferView": view(data, target), "componentType": ctype, "count": len(values), "type": kind}
        if minmax:
            a["min"] = [min(x[c] for x in values) for c in range(n)]
            a["max"] = [max(x[c] for x in values) for c in range(n)]
        doc["accessors"].append(a)
        return len(doc["accessors"]) - 1

    def material(name):
        if name is None:
            return None
        if name not in mat_index:
            m = o["materials"].get(name, {"Kd": (1.0, 1.0, 1.0)})
            pbr = {"baseColorFactor": list(m["Kd"]) + [1.0], "metallicFactor": 0.0, "roughnessFactor": 1.0}
            tex = m.get("map_Kd")
            if tex:
                if tex not in images:
                    with open(os.path.join(o["base"], tex), "rb") as f:
                        data = f.read()
                    doc.setdefault("images", []).append({"mimeType": "image/png", "bufferView": view(data), "name": tex})
                    doc.setdefault("textures", []).append({"source": len(doc["images"]) - 1})
                    images[tex] = len(doc["textures"]) - 1
                pbr["baseColorTexture"] = {"index": images[tex]}
            doc.setdefault("materials", []).append({"name": name, "pbrMetallicRoughness": pbr})
            mat_index[name] = len(doc["materials"]) - 1
        return mat_index[name]

    for obj in o["objects"]:
        prims = []
        for g in obj["groups"]:
            corners, index, pos, uv, nrm = {}, [], [], [], []
            has_uv = all(c[1] is not None for t in g["tris"] for c in t)
            has_n = all(c[2] is not None for t in g["tris"] for c in t)
            for t in g["tris"]:
                for c in t:
                    key = (c[0], c[1] if has_uv else None, c[2] if has_n else None)
                    if key not in corners:
                        corners[key] = len(pos)
                        pos.append(tuple(f32(x) for x in from_game(o["v"][c[0]])))
                        if has_uv:
                            u, w = o["vt"][c[1]]
                            uv.append((f32(u), f32(1.0 - w)))
                        if has_n:
                            nrm.append(tuple(f32(x) for x in from_game(o["vn"][c[2]])))
                    index.append(corners[key])
            attrs = {"POSITION": acc(pos, 3, 5126, "VEC3", 34962, minmax=True)}
            if has_uv:
                attrs["TEXCOORD_0"] = acc(uv, 2, 5126, "VEC2", 34962)
            if has_n:
                attrs["NORMAL"] = acc(nrm, 3, 5126, "VEC3", 34962)
            prim = {"attributes": attrs, "indices": acc(index, 1, 5125, "SCALAR", 34963), "mode": 4}
            mi = material(g["material"])
            if mi is not None:
                prim["material"] = mi
            prims.append(prim)
        doc["meshes"].append({"name": obj["name"], "primitives": prims})
        doc["nodes"].append({"name": obj["name"], "mesh": len(doc["meshes"]) - 1})
        doc["scenes"][0]["nodes"].append(len(doc["nodes"]) - 1)
    doc["buffers"].append({"byteLength": len(buf), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(buf)).decode()})
    with open(out_gltf, "w") as f:
        json.dump(doc, f, indent=1)
        f.write("\n")


def triangles(path):
    """An OBJ's triangles as ((x, y, z), (u, v) or None, material) per corner, float32: what two files must share."""
    o = read_obj(path)
    out = []
    for obj in o["objects"]:
        for g in obj["groups"]:
            for t in g["tris"]:
                out.append(tuple((tuple(f32(x) for x in o["v"][c[0]]),
                                  tuple(f32(x) for x in o["vt"][c[1]]) if c[1] is not None else None,
                                  g["material"]) for c in t))
    return out


def main(argv):
    cmd = argv[1] if len(argv) > 1 else ""
    if cmd == "import" and len(argv) == 4:
        gltf_to_obj(argv[2], argv[3])
        return 0
    if cmd == "export" and len(argv) == 4:
        obj_to_gltf(argv[2], argv[3])
        return 0
    print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
