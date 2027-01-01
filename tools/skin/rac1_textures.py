"""Read RAC1's setup output, using the MRP renderer's palette and texture IDs."""
import struct
from pathlib import Path

PARTS = {
    "ratchet": {"body": "14e3ea5766389479", "gear": "e968945d2d9fbd6c", "belt": "716f98ec1a7af7f1"},
    "clank": {"back": "74fb09cd39135adc", "playable": "368f0441571e098a"},
}


def decode(width, height, palette, indices):
    # CSM1 swaps bits 3 and 4 of the palette index. Hash GS words BEFORE
    # converting the GS alpha to the range used by PNG and rac::skin.
    colours = [palette[i ^ 24 if i & 24 in (8, 16) else i] for i in range(256)]
    value = 14695981039346656037
    for word in (width, height):
        value = ((value ^ word) * 1099511628211) & 0xffffffffffffffff
    for index in indices:
        value = ((value ^ colours[index]) * 1099511628211) & 0xffffffffffffffff
    rgba = [struct.pack("<I", c & 0xffffff | min(255, (c >> 24) * 255 // 128) << 24) for c in colours]
    return f"{value:016x}", b"".join(rgba[i] for i in indices)


def read_table(path, wanted):
    # src/formats/moby_mrp.cpp, write_textures. Only mip zero is skinned.
    with path.open("rb") as f:
        def read(size):
            data = f.read(size)
            if len(data) != size:
                raise ValueError(f"Incomplete texture table in {path}. Run setup again.")
            return data

        magic, version, count = struct.unpack("<4sII", read(12))
        if (magic, version) != (b"MRPT", 1):
            raise ValueError(f"Unknown texture format in {path}. Check the RAC1 setup version.")
        for _ in range(count):
            _, w, h, *palette, levels = struct.unpack("<260I", read(1040))
            for level in range(levels):
                size, = struct.unpack("<I", read(4))
                if level or not (0 < w <= 256 and 0 < h <= 256 and w * h <= size):
                    f.seek(size, 1)
                    continue
                key, rgba = decode(w, h, palette, read(w * h))
                if key == wanted:
                    return w, h, rgba
                f.seek(size - w * h, 1)


# Ratchet's body and trousers have a few other pixels, and so another hash, on the European 2.00 disc.
# A skin keeps the first name: the game takes either.
LATER_DISC = {
    "14e3ea5766389479": "16b2c5cfe0914d13",
    "e968945d2d9fbd6c": "18f0468205781547",
}


def original(assets, key):
    root = Path(assets) / "generated" / "mrp" / "moby"
    tables = sorted(root.glob("level*/textures.mrpt"))
    if not tables:
        raise ValueError("Choose the RAC1 assets folder containing generated/mrp/moby. Run setup first.")
    for name in filter(None, (key, LATER_DISC.get(key))):
        for path in tables:
            result = read_table(path, name)
            if result:
                return result
    raise ValueError(f"Texture {key} missing. Check the disc edition and run RAC1 setup again.")


def regions(part, key, width, height):
    if part in PARTS["ratchet"]:
        # The region masks follow each texture's own layout. Sample at pixel centres.
        from make_recipe import load_rgba
        w, h, rgba = load_rgba(Path(__file__).with_name("masks") / (key + ".mask.png"))
        xs = [(2*x + 1) * w // (2*width) for x in range(width)]
        return bytes(rgba[4 * (y*w + x)] for row in range(height)
                     for y in [(2*row + 1) * h // (2*height)] for x in xs)

    # Hand drawn boxes on the high LOD UV layouts of classes 601 and 87.
    # Coordinates on a 256-square atlas, right and bottom exclusive.
    # 1 hardware, 2 head, 3 socket, 4 trim, 5 lower panels, 6 side plates.
    mask = bytearray([1]) * (width * height)

    def box(region, left, top, right, bottom):
        x0, x1 = left * width // 256, right * width // 256
        for y in range(top * height // 256, bottom * height // 256):
            mask[y*width+x0:y*width+x1] = bytes([region]) * (x1-x0)

    box(2, 0, 0, 122, 110)
    box(3, 87, 28, 120, 67)
    box(4, 201, 0, 256, 49)
    box(4, 214, 69, 249, 134)
    box(5, 43, 194, 149, 253)
    box(6, 64, 128, 100, 193)
    box(6, 130, 142, 159, 190)
    if part == "back":
        box(4, 125, 53, 185, 71)
        box(5, 151, 201, 187, 246)
        box(6, 157, 140, 198, 199)
    else:
        box(6, 124, 0, 182, 77)
        box(4, 0, 112, 62, 146)
        box(5, 3, 154, 49, 208)
        box(5, 151, 200, 187, 251)
    return bytes(mask)
