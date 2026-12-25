"""The disc image. It is the player's: read, linked, never written, moved out of its folder or deleted."""
import os
import struct

SECTOR = 2048


def root_files(path):
    """The ISO9660 root directory's files: {name: (lba, size)}. ValueError when it is no such image."""
    with open(path, "rb") as f:
        f.seek(16 * SECTOR)
        pvd = f.read(SECTOR)
        if len(pvd) != SECTOR or pvd[1:6] != b"CD001":
            raise ValueError("not a disc image (ISO9660)")
        lba, size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
        f.seek(lba * SECTOR)
        d = f.read(size)
    out, o = {}, 0
    while o < len(d):
        n = d[o]
        if n == 0:  # (a record never crosses a sector: the rest of this one is empty)
            o = (o // SECTOR + 1) * SECTOR
            continue
        if n < 34 or o + n > len(d):
            raise ValueError("a damaged disc image (its directory)")
        name = d[o + 33:o + 33 + d[o + 32]].decode("ascii", "replace").split(";")[0]
        out[name] = (struct.unpack_from("<I", d, o + 2)[0], struct.unpack_from("<I", d, o + 10)[0])
        o += n
    return out


def read_file(path, lba, size):
    with open(path, "rb") as f:
        f.seek(lba * SECTOR)
        data = f.read(size)
    if len(data) != size:
        raise ValueError("the disc image ends too early: make it again from the disc")
    return data


def boot_elf(path):
    """(the boot ELF SYSTEM.CNF names, the root's files)."""
    files = root_files(path)
    if "SYSTEM.CNF" not in files:
        raise ValueError("no SYSTEM.CNF: not a PlayStation 2 disc")
    cnf = read_file(path, *files["SYSTEM.CNF"]).decode("ascii", "replace")
    for line in cnf.splitlines():
        key, _, value = line.partition("=")
        if key.strip() == "BOOT2" and "\\" in value:
            boot = value.split("\\", 1)[1].split(";")[0].strip()
            if boot not in files:
                raise ValueError(f"SYSTEM.CNF names {boot}, which is not on the disc")
            return boot, files
    raise ValueError("SYSTEM.CNF names no boot ELF")


def whole(path):
    """The boot ELF's name when the image has every sector its volume says it has, else None."""
    try:
        boot, _ = boot_elf(path)
        with open(path, "rb") as f:
            f.seek(16 * SECTOR + 80)
            sectors = struct.unpack("<I", f.read(4))[0]
        return boot if os.path.getsize(path) >= sectors * SECTOR else None
    except (OSError, ValueError, struct.error):
        return None


def same_content(a, b):
    """Whether two images are the same, byte for byte (read whole only when their sizes are the same)."""
    if os.path.getsize(a) != os.path.getsize(b):
        return False
    with open(a, "rb") as fa, open(b, "rb") as fb:
        while True:
            x, y = fa.read(1 << 22), fb.read(1 << 22)
            if x != y:
                return False
            if not x:
                return True


def link(src, dst):
    """A symbolic link to the image at dst; False where links cannot be made (Windows without the privilege): its path is then
    written in a file. An image of the player's own at dst is never deleted: it stays when it is this one, or the same (True: the game
    uses that one), and is renamed beside when it is another."""
    target = os.path.realpath(src)  # (the image itself: given the link it replaces, the link must not point at itself)
    if os.path.exists(dst) and not os.path.islink(dst):
        if os.path.samefile(src, dst):
            return True
        if same_content(src, dst):
            print(f"[setup] the same image is in the game's folder already: {dst} is used")
            return True
        n, (stem, ext) = 1, os.path.splitext(dst)
        while os.path.lexists(f"{stem}-{n}{ext}"):
            n += 1
        os.rename(dst, f"{stem}-{n}{ext}")
        print(f"[setup] {dst} is another disc image: kept as {stem}-{n}{ext}")
    if os.path.islink(dst):
        os.remove(dst)
    try:
        os.symlink(target, dst)
        return True
    except OSError:
        return False
