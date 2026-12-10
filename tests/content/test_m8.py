#!/usr/bin/env python3
"""tests/content/test_m8.py - step M8's engine side end to end, without the game (docs/modding.md, section 4, M8): a mod
made from the player's RAC3 disc (read only) with an edited level and a texture table, cooked by rac::content's ToolCooker,
then read back the way the rac3 patch (tests/build/rac3/m8-content.patch) has the game read it:

    - the level's gameplay sectors through SectorOverlay unpack to the edited file (and only the mod's level changes);
    - the texture table through ContentFs: the mod's file wins and is byte-identical to the one it was exported from.

    python3 tests/content/test_m8.py <content_tool> <rac3 assets dir (its iso/rac3-ntsc-u.iso, generated/mrp)> <scratch dir>
"""
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.normpath(os.path.join(HERE, "..", "..", "tools"))
sys.path.insert(0, os.path.join(TOOLS, "cook"))
import rac3_gameplay as g  # noqa: E402

LEVEL = 1
STEP = ("gameplay", "1")  # (rac3's step: its inputs the mod's gameplay/, its version)
TABLE = "mrp/world/level1/textures_tie.mrpt"


def run(*args):
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True)
    print(r.stdout, end="")
    if r.returncode != 0:
        raise SystemExit(f"FAIL: {' '.join(map(str, args))}: exit {r.returncode}\n{r.stderr}")
    return r.stdout


def main(argv):
    if len(argv) != 4:
        print(__doc__.strip().split("\n\n")[-1], file=sys.stderr)
        return 2
    tool, assets, scratch = argv[1], argv[2], argv[3]
    iso = os.path.join(assets, "iso", "rac3-ntsc-u.iso")
    shutil.rmtree(scratch, ignore_errors=True)
    mod, build = os.path.join(scratch, "mod"), os.path.join(scratch, "build", "mod")

    # the mod: level 1 with its first moby moved 2 units along x; level 1's tie textures exported as they are
    doc = g.to_doc(g.wad_decompress(g.level_gameplay_packed(iso, LEVEL)), LEVEL)
    moby = next(r for k, i, r in g.instances(doc) if k == "moby")
    moby["position"][0] += 2.0
    os.makedirs(os.path.join(mod, "gameplay"))
    with open(os.path.join(mod, "gameplay", "level01.json"), "w") as f:
        json.dump(doc, f)
    table_dir = os.path.join(mod, "textures", TABLE[:-len(".mrpt")])
    run(sys.executable, os.path.join(TOOLS, "cook", "textures.py"), "export", os.path.join(assets, "generated", TABLE), table_dir)

    # cooked by ToolCooker, each step's build usable
    run(tool, "cook", "rac3-gameplay", mod, build, assets, TOOLS, *STEP)
    run(tool, "cook", "textures", mod, build, assets, TOOLS)

    # the gameplay file as the game reads it: through the overlay, the edited one; without the mod, the disc's
    first, count = g.gameplay_place(iso, LEVEL)
    got = os.path.join(scratch, "read.bin")
    assert "a mod's" in run(tool, "read", iso, first, count, got, build)
    with open(got, "rb") as f:
        edited = g.wad_decompress(f.read())
    want = g.from_doc(doc)
    assert edited == want, "the overlay's sectors unpack to the edited file"
    original = g.wad_decompress(g.level_gameplay_packed(iso, LEVEL))
    diff = [i for i in range(len(want)) if want[i] != original[i]]
    assert 0 < len(diff) <= 4, f"the edit changed only the moby's x ({len(diff)} bytes)"
    assert "the disc's" in run(tool, "read", iso, first, count, got, os.path.join(scratch, "build", "none"))
    with open(got, "rb") as f:
        assert g.wad_decompress(f.read()) == original, "without the mod, the disc's file"
    other_first, other_count = g.gameplay_place(iso, 28)
    assert "the disc's" in run(tool, "read", iso, other_first, other_count, got, build), "another level: the disc's"

    # a patch made from another disc: refused, the disc's read; then the mod's source edited: its build is old
    orig = os.path.join(build, "sectors", "%08x.orig" % first)
    with open(orig) as f:
        stamp = f.read()
    with open(orig, "w") as f:
        f.write("fnv1a64 0123456789abcdef\n")
    out = run(tool, "read", iso, first, count, got, build)
    assert "made from another disc" in out and "the disc's" in out, "a patch whose disc differs is refused"
    with open(orig, "w") as f:
        f.write(stamp)
    moby["position"][0] += 1.0
    with open(os.path.join(mod, "gameplay", "level01.json"), "w") as f:
        json.dump(doc, f)
    r = subprocess.run([tool, "check", "rac3-gameplay", mod, build, *STEP], capture_output=True, text=True)
    assert "the mod's files changed since its build" in r.stdout and r.returncode == 1, r.stdout
    # a file larger unpacked than the disc's: refused unless asked for
    big = json.loads(json.dumps(doc))
    blk = next(rg for rg in big["regions"] if rg.get("instances") == "moby")
    blk["records"].append(json.loads(json.dumps(blk["records"][0])))
    try:
        g.gameplay_sectors(iso, big)
        raise SystemExit("FAIL: a file larger unpacked was placed")
    except ValueError as e:
        assert "more than the disc's" in str(e)
    g.gameplay_sectors(iso, big, larger_unpacked=True)

    # the texture table as the game looks it up: the mod's, byte-identical to the one exported
    out = run(tool, "resolve", os.path.join(assets, "generated"), "textures", TABLE, build).splitlines()
    assert out[-1] == "mod" and os.path.samefile(out[-2], os.path.join(build, "textures", TABLE)), out
    with open(out[-2], "rb") as a, open(os.path.join(assets, "generated", TABLE), "rb") as b:
        assert a.read() == b.read(), "the cooked table is the exported one, byte for byte"
    print(f"test_m8: level {LEVEL}'s edit read through the overlay ({len(diff)} bytes changed, sectors {first:#x}+{count}), "
          f"{TABLE} through the content file system: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
