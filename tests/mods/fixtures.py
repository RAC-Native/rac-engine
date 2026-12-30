"""Generate temporary, synthetic pack entries only."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib


def chunk(name, data):
    return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))


def pixel(rgb):
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(b"\0" + rgb)) + chunk(b"IEND", b""))


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    folder = root / "mods/Alpha/TeXtUrEs/scus-97199/REPLACEMENTS/art"
    folder.mkdir(parents=True)
    base = "1843f2bc81b059d0-de5f15ab6daf7941-00001553"
    chain = "f91b009d5d0947cd-de5f15ab6daf7941-00001553"
    (folder / (base + ".PnG")).write_bytes(pixel(b"\x11\x22\x33"))
    small = "6187eb9089b0ed55-de5f15ab6daf7941-00000cdb"
    (folder / (small + ".png")).write_bytes(pixel(b"\x11\x22\x33"))
    region = "de5f15ab6daf7941-de5f15ab6daf7941-r32x32-00001993"
    (folder / (region + ".png")).write_bytes(pixel(b"\x11\x22\x33"))
    (folder / (chain + ".dds")).write_bytes(b"bad")
    with zipfile.ZipFile(root / "mods/SCUS-97199.ZIP", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("Replacements/" + chain + ".PNG", pixel(b"\x44\x55\x66"))
        z.writestr("Replacements/" + base + ".png", pixel(b"\x77\x88\x99"))
        z.writestr("../6187eb9089b0ed55-de5f15ab6daf7941-00000cd3.png", pixel(b"\x11\x11\x11"))
    (root / "mods/SCES-51607.zip").write_bytes(b"wrong game")
    (root / "mods/SCES-50916.zip").write_bytes(b"bad zip")
    subprocess.run([sys.argv[1]], cwd=root, check=True)
    # One good entry, one malformed entry and no other texture.
    single = root / "single" / "SCUS-97199" / "replacements"
    single.mkdir(parents=True)
    (single / (chain + ".png")).write_bytes(b"truncated")
    subprocess.run([sys.argv[1], "broken"], cwd=root, check=True)
    (single / (chain + ".png")).unlink()
    rgb = b"\x66\x77\x88"
    (single / (base + ".png")).write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1024, 1024, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress((b"\0" + rgb * 1024) * 1024)) + chunk(b"IEND", b""))
    subprocess.run([sys.argv[1], "one"], cwd=root, check=True)
