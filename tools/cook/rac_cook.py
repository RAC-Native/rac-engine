#!/usr/bin/env python3
"""tools/cook/rac_cook.py - the asset converters as cooker steps: what the engine's ToolCooker (rac/content/cook_tools.h)
runs for a mod (docs/modding.md, section 4, "L2"). Each step reads its part of the mod's folder and writes its part of the
build; it prints nothing the caller needs (the engine discards its output) and writes what it did to <build>/<step>.log.

    python3 tools/cook/rac_cook.py textures <mod dir> <build dir> [<data root>]
        every <mod>/textures/<path>/ (a folder textures.py exported: its textures.json and PNGs) -> <build>/textures/<path>.mrpt:
        the path the game looks the file up by under its textures subtree (rac3: mrp/world/level1/textures_tie)
    python3 tools/cook/rac_cook.py models <mod dir> <build dir> [<data root>]
        every <mod>/models/<path>.gltf or .glb -> <build>/models/<path>.obj with its .mtl and PNG textures
    python3 tools/cook/rac_cook.py rac3-gameplay <mod dir> <build dir> <data root>
        every <mod>/gameplay/*.json (rac3_gameplay.py's documents) -> <build>/sectors/<first sector>.bin, the disc's sectors
        it replaces (rac::content's SectorOverlay): the disc <data root>/iso/rac3-ntsc-u.iso, or $RAC3_ISO

Exit code 0 when every input cooked; 1 when one failed (its line in the log says why; the others are still cooked).
"""
import os
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import models  # noqa: E402
import textures  # noqa: E402


def tree(src, keep):
    """The paths under `src` ('/' separators, sorted) that `keep(full path)` takes."""
    out = []
    for d, dirs, files in os.walk(src):
        dirs.sort()
        for n in dirs + files:
            full = os.path.join(d, n)
            if keep(full):
                out.append(os.path.relpath(full, src).replace(os.sep, "/"))
    return sorted(out)


def cook_textures(mod, build, log, data_root=None):
    src = os.path.join(mod, "textures")
    bad = 0
    names = tree(src, lambda p: os.path.isfile(os.path.join(p, "textures.json"))) if os.path.isdir(src) else []
    for name in names:
        out = os.path.join(build, "textures", name + ".mrpt")
        try:
            data = textures.import_dir(os.path.join(src, name))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "wb") as f:
                f.write(data)
            log.append(f"textures/{name}: {len(textures.read_mrpt(data))} textures -> textures/{name}.mrpt")
        except Exception as e:  # (the step goes on with the others; the log names the one that failed)
            bad += 1
            log.append(f"textures/{name}: not cooked: {e}")
    return bad, len(names)


def cook_models(mod, build, log, data_root=None):
    src = os.path.join(mod, "models")
    bad = 0
    names = tree(src, lambda p: os.path.isfile(p) and p.lower().endswith((".gltf", ".glb"))) if os.path.isdir(src) else []
    for name in names:
        stem = os.path.splitext(name)[0]
        out = os.path.join(build, "models", stem + ".obj")
        try:
            os.makedirs(os.path.dirname(out), exist_ok=True)
            models.gltf_to_obj(os.path.join(src, name), out)
            log.append(f"models/{name}: {len(models.triangles(out))} triangles -> models/{stem}.obj")
        except Exception as e:
            bad += 1
            log.append(f"models/{name}: not cooked: {e}")
    return bad, len(names)


def cook_rac3_gameplay(mod, build, log, data_root=None):
    import json
    import rac3_gameplay
    src = os.path.join(mod, "gameplay")
    names = tree(src, lambda p: os.path.isfile(p) and p.endswith(".json")) if os.path.isdir(src) else []
    iso = os.environ.get("RAC3_ISO") or os.path.join(data_root or "", "iso", "rac3-ntsc-u.iso")
    bad = 0
    for name in names:
        try:
            with open(os.path.join(src, name)) as f:
                doc = json.load(f)
            first, data = rac3_gameplay.gameplay_sectors(iso, doc)
            out = os.path.join(build, "sectors", "%08x.bin" % first)
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "wb") as f:
                f.write(data)
            log.append(f"gameplay/{name}: level {doc['level']} -> sectors/{first:08x}.bin ({len(data) // 2048} sectors)")
        except Exception as e:
            bad += 1
            log.append(f"gameplay/{name}: not cooked: {e}")
    return bad, len(names)


STEPS = {"textures": cook_textures, "models": cook_models, "rac3-gameplay": cook_rac3_gameplay}


def main(argv):
    if len(argv) not in (4, 5) or argv[1] not in STEPS:
        print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
        return 2
    step, mod, build = argv[1], argv[2], argv[3]
    os.makedirs(build, exist_ok=True)
    log = []
    try:
        bad, n = STEPS[step](mod, build, log, argv[4] if len(argv) == 5 else None)
        log.append(f"{step}: {n - bad} of {n} cooked")
    except Exception:
        bad = 1
        log.append(f"{step}: failed:\n{traceback.format_exc()}")
    with open(os.path.join(build, step + ".log"), "w") as f:
        f.write("\n".join(log) + "\n")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
