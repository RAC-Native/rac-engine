"""tools/cook/png.py - PNG files with Python alone (zlib): what the asset tools write and read (docs/modding.md, section 4,
"L2"). Writes indexed (PLTE, tRNS) and RGB / RGBA images and keeps chunks of its own; reads 8-bit greyscale, RGB, RGBA,
grey + alpha and indexed images (1, 2, 4 or 8 bits), not interlaced (a paint program's "save as PNG" default).
"""
import struct
import zlib

SIGNATURE = b"\x89PNG\r\n\x1a\n"


def _chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)


def write(width, height, rows, colour_type, palette=None, trns=None, extra=()):
    """rows: `height` byte strings (indices for type 3; RGB 2; RGBA 6), filter 0. extra: (tag, data) chunks of our own
    (a lowercase first letter: ancillary, other programs skip them), written before IDAT."""
    out = SIGNATURE + _chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, colour_type, 0, 0, 0))
    if palette is not None:
        out += _chunk(b"PLTE", bytes(palette))
    if trns is not None:
        out += _chunk(b"tRNS", bytes(trns))
    for tag, data in extra:
        out += _chunk(tag, data)
    raw = b"".join(b"\x00" + r for r in rows)
    return out + _chunk(b"IDAT", zlib.compress(raw, 9)) + _chunk(b"IEND", b"")


def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else (b if pb <= pc else c)


def read(data):
    """{width, height, type, depth, rows (unfiltered, one byte string a row; indexed rows one byte an index whatever the
    depth), palette (bytes), trns (bytes), chunks {tag: data} of the ancillary chunks}."""
    if data[:8] != SIGNATURE:
        raise ValueError("not a PNG file")
    p, idat, info = 8, b"", {"palette": None, "trns": None, "chunks": {}}
    while p + 8 <= len(data):
        n = struct.unpack(">I", data[p:p + 4])[0]
        tag, body = data[p + 4:p + 8], data[p + 8:p + 8 + n]
        if zlib.crc32(tag + body) & 0xffffffff != struct.unpack(">I", data[p + 8 + n:p + 12 + n])[0]:
            raise ValueError(f"PNG chunk {tag!r}: its CRC is wrong")
        if tag == b"IHDR":
            w, h, depth, ctype, comp, filt, inter = struct.unpack(">IIBBBBB", body)
            if inter != 0 or comp != 0 or filt != 0:
                raise ValueError("an interlaced PNG (save it not interlaced)")
            info.update(width=w, height=h, depth=depth, type=ctype)
        elif tag == b"PLTE":
            info["palette"] = body
        elif tag == b"tRNS":
            info["trns"] = body
        elif tag == b"IDAT":
            idat += body
        elif tag == b"IEND":
            break
        elif tag[0:1].islower():
            info["chunks"][tag] = body
        p += 12 + n
    ctype, depth, w, h = info["type"], info["depth"], info["width"], info["height"]
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if channels is None or (ctype != 3 and depth != 8) or depth not in (1, 2, 4, 8):
        raise ValueError(f"a PNG of colour type {ctype}, depth {depth}: save it as 8-bit RGB(A) or indexed")
    stride = (w * channels * depth + 7) // 8
    bpp = max(1, channels * depth // 8)
    raw = zlib.decompress(idat)
    rows, prev = [], bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 0xff
            elif f == 2:
                line[i] = (line[i] + b) & 0xff
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 0xff
            elif f == 4:
                line[i] = (line[i] + _paeth(a, b, c)) & 0xff
            elif f != 0:
                raise ValueError(f"PNG filter {f}")
        prev = line
        if depth < 8:  # (indexed: one byte an index)
            per = 8 // depth
            mask = (1 << depth) - 1
            line = bytearray(((line[x // per] >> (8 - depth * (x % per + 1))) & mask) for x in range(w))
        rows.append(bytes(line))
    info["rows"] = rows
    return info


def rgba_rows(info):
    """Any image read() gives, as RGBA rows."""
    ctype, rows = info["type"], info["rows"]
    if ctype == 6:
        return rows
    out = []
    for r in rows:
        if ctype == 2:
            out.append(b"".join(r[i:i + 3] + b"\xff" for i in range(0, len(r), 3)))
        elif ctype == 0:
            out.append(b"".join(bytes((v, v, v, 255)) for v in r))
        elif ctype == 4:
            out.append(b"".join(bytes((r[i], r[i], r[i], r[i + 1])) for i in range(0, len(r), 2)))
        else:
            pal, trns = info["palette"], info["trns"] or b""
            out.append(b"".join(pal[3 * v:3 * v + 3] + bytes((trns[v] if v < len(trns) else 255,)) for v in r))
    return out
