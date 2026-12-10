#!/usr/bin/env python3
"""tools/cook/textures.py - textures out of the games' formats into PNG files and back (docs/modding.md, section 4, "L2":
the cooker's first converters). The format here: MRPT, rac1-native-game's texture asset, which rac3's setup also writes
for its levels (rac3-native-game src/formats/mrp_textures.h):

    u32 "MRPT", u32 version 1, u32 count; per texture: u32 index, u32 width, u32 height, 256 u32 palette words (the GS's
    CSM1 order, alpha 0..0x80), u32 mips, per mip: u32 size, its T8 indices (width >> m by height >> m)

`export` writes one indexed PNG per texture (an entry that is not a picture of its size, as rac1's armor files' 0 x 0 ones,
is kept in textures.json as its bytes) (its palette in index order, CSM1 undone; alpha 0..0x80 as 0..255) and a
textures.json listing them in the file's order. Each PNG also keeps, in chunks of its own that paint programs skip, the
palette words as stored and the smaller mips, with a checksum of what the picture shows: `import` uses them when the
picture is unchanged, so an exported file imported again is the same file byte for byte. A picture edited (in any
program that keeps it indexed or saves RGB / RGBA with at most 256 colours) is read from its pixels: the palette from its
colours, the smaller mips made from it by taking every other pixel (a mip of another size than the original's is refused).

    python3 tools/cook/textures.py export <file.mrpt> <dir>     the textures as PNG files and dir/textures.json
    python3 tools/cook/textures.py import <dir> <file.mrpt>     the folder back into an MRPT file
    python3 tools/cook/textures.py check <file.mrpt> [...]      each file through PNG and back, byte for byte
"""
import json
import os
import struct
import sys
import tempfile
import zlib

import png

MAGIC = 0x5450524d
CHUNK_PALETTE = b"raCp"   # the 1024 bytes of palette words as the file has them
CHUNK_MIPS = b"raCm"      # u32 count, then per mip from 1: u32 size, the indices
CHUNK_CHECK = b"raCk"     # crc32 of PLTE + tRNS + the shown indices when exported


def csm1(i):
    """The GS's CSM1 order: a 256-colour palette's entries 8..15 and 16..23 of each 32 swapped (bits 3 and 4)."""
    return (i & ~0x18) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)


def read_mrpt(data):
    magic, version, count = struct.unpack_from("<3I", data, 0)
    if magic != MAGIC or version != 1:
        raise ValueError("not an MRPT file, version 1")
    p, out = 12, []
    for _ in range(count):
        index, w, h = struct.unpack_from("<3I", data, p)
        palette = data[p + 12:p + 12 + 1024]
        mips_n = struct.unpack_from("<I", data, p + 12 + 1024)[0]
        p += 12 + 1024 + 4
        mips = []
        for _ in range(mips_n):
            size = struct.unpack_from("<I", data, p)[0]
            mips.append(data[p + 4:p + 4 + size])
            p += 4 + size
        out.append({"index": index, "width": w, "height": h, "palette": palette, "mips": mips})
    if p != len(data):
        raise ValueError(f"MRPT: {len(data) - p} bytes after the last texture")
    return out


def write_mrpt(textures):
    out = bytearray(struct.pack("<3I", MAGIC, 1, len(textures)))
    for t in textures:
        out += struct.pack("<3I", t["index"], t["width"], t["height"]) + t["palette"] + struct.pack("<I", len(t["mips"]))
        for m in t["mips"]:
            out += struct.pack("<I", len(m)) + m
    return bytes(out)


def shown_palette(stored):
    """(PLTE bytes, tRNS bytes) in index order from the palette words as stored."""
    plte, trns = bytearray(), bytearray()
    for i in range(256):
        r, g, b, a = stored[4 * csm1(i):4 * csm1(i) + 4]
        plte += bytes((r, g, b))
        trns.append(min(255, a * 2))
    return bytes(plte), bytes(trns)


def stored_palette(plte, trns):
    """The palette words, as the game stores them, from a picture's colours in index order."""
    words = bytearray(1024)
    for i in range(256):
        r, g, b = plte[3 * i:3 * i + 3] if 3 * i + 3 <= len(plte) else (0, 0, 0)
        a = trns[i] if i < len(trns) else 255
        words[4 * csm1(i):4 * csm1(i) + 4] = bytes((r, g, b, (a + 1) // 2))
    return bytes(words)


def texture_png(t):
    plte, trns = shown_palette(t["palette"])
    w, h = t["width"], t["height"]
    mip0 = t["mips"][0]
    rows = [mip0[y * w:(y + 1) * w] for y in range(h)]
    mips = struct.pack("<I", len(t["mips"]) - 1) + b"".join(struct.pack("<I", len(m)) + m for m in t["mips"][1:])
    check = struct.pack("<I", zlib.crc32(plte + trns + mip0) & 0xffffffff)
    return png.write(w, h, rows, 3, plte, trns, ((CHUNK_PALETTE, t["palette"]), (CHUNK_MIPS, mips), (CHUNK_CHECK, check)))


def indexed(info):
    """(indices, PLTE, tRNS) of a picture: as it is when indexed, else its colours made a palette (256 at most)."""
    if info["type"] == 3:
        return b"".join(info["rows"]), info["palette"], info["trns"] or b""
    colours, idx = {}, bytearray()
    for row in png.rgba_rows(info):
        for i in range(0, len(row), 4):
            c = row[i:i + 4]
            if c not in colours:
                if len(colours) == 256:
                    raise ValueError("a texture of more than 256 colours: reduce it to 256 (indexed) first")
                colours[c] = len(colours)
            idx.append(colours[c])
    pal = sorted(colours, key=colours.get)
    return bytes(idx), b"".join(c[:3] for c in pal), bytes(c[3] for c in pal)


def texture_from_png(data, entry):
    info = png.read(data)
    w, h = info["width"], info["height"]
    if (w, h) != (entry["width"], entry["height"]):
        raise ValueError(f"texture {entry['index']}: {w} x {h}, the original is {entry['width']} x {entry['height']}")
    mip0, plte, trns = indexed(info)
    ch = info["chunks"]
    same = (info["type"] == 3 and CHUNK_CHECK in ch and CHUNK_PALETTE in ch and CHUNK_MIPS in ch and
            struct.unpack("<I", ch[CHUNK_CHECK])[0] == zlib.crc32(plte + trns + mip0) & 0xffffffff)
    if same:  # unchanged: the palette and the mips as the file had them
        palette, mips, m = ch[CHUNK_PALETTE], [mip0], ch[CHUNK_MIPS]
        n, p = struct.unpack_from("<I", m, 0)[0], 4
        for _ in range(n):
            size = struct.unpack_from("<I", m, p)[0]
            mips.append(m[p + 4:p + 4 + size])
            p += 4 + size
    else:  # edited: the palette from its colours, the mips from it (every other pixel)
        palette, mips = stored_palette(plte, trns), [mip0]
        for k in range(1, entry["mips"]):
            pw, ph, prev = max(w >> (k - 1), 1), max(h >> (k - 1), 1), mips[-1]
            mw, mh = max(w >> k, 1), max(h >> k, 1)
            mips.append(bytes(prev[min(2 * y, ph - 1) * pw + min(2 * x, pw - 1)] for y in range(mh) for x in range(mw)))
    if len(mips) != entry["mips"]:
        raise ValueError(f"texture {entry['index']}: {len(mips)} mips, the original has {entry['mips']}")
    return {"index": entry["index"], "width": w, "height": h, "palette": palette, "mips": mips}


def export(mrpt_path, out_dir):
    with open(mrpt_path, "rb") as f:
        textures = read_mrpt(f.read())
    os.makedirs(out_dir, exist_ok=True)
    listing = []
    for k, t in enumerate(textures):
        e = {"index": t["index"], "width": t["width"], "height": t["height"], "mips": len(t["mips"])}
        if t["mips"] and t["width"] * t["height"] == len(t["mips"][0]) and t["width"] > 0:
            e["png"] = f"{k:04}_{t['index']}.png"
            with open(os.path.join(out_dir, e["png"]), "wb") as f:
                f.write(texture_png(t))
        else:  # (no data in this file, or not a picture of its size, as rac1's armor files' 0 x 0 entries: kept as bytes)
            e["palette"] = t["palette"].hex()
            if t["mips"]:
                e["data"] = [m.hex() for m in t["mips"]]
        listing.append(e)
    with open(os.path.join(out_dir, "textures.json"), "w") as f:
        json.dump({"format": "rac-textures", "version": 1, "source": "MRPT 1", "textures": listing}, f, indent=1)
        f.write("\n")
    return len(textures)


def import_dir(in_dir):
    with open(os.path.join(in_dir, "textures.json")) as f:
        doc = json.load(f)
    if doc.get("format") != "rac-textures" or doc.get("version") != 1:
        raise ValueError("not a rac-textures folder, version 1")
    out = []
    for e in doc["textures"]:
        if "png" in e:
            with open(os.path.join(in_dir, e["png"]), "rb") as f:
                out.append(texture_from_png(f.read(), e))
        else:
            out.append({"index": e["index"], "width": e["width"], "height": e["height"],
                        "palette": bytes.fromhex(e["palette"]), "mips": [bytes.fromhex(m) for m in e.get("data", [])]})
    return write_mrpt(out)


def main(argv):
    cmd = argv[1] if len(argv) > 1 else ""
    if cmd == "export" and len(argv) == 4:
        print(f"{export(argv[2], argv[3])} textures")
        return 0
    if cmd == "import" and len(argv) == 4:
        data = import_dir(argv[2])
        with open(argv[3], "wb") as f:
            f.write(data)
        return 0
    if cmd == "check" and len(argv) >= 3:
        bad = 0
        for path in argv[2:]:
            with open(path, "rb") as f:
                data = f.read()
            with tempfile.TemporaryDirectory() as tmp:
                n = export(path, tmp)
                ok = import_dir(tmp) == data
            bad += 0 if ok else 1
            print(f"{path}: {n} textures: {'byte-identical' if ok else 'DIFFERS'}")
        return 0 if bad == 0 else 1
    print(__doc__.strip().split("\n\n")[-1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
