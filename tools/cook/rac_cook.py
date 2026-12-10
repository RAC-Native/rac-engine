#!/usr/bin/env python3
"""tools/cook/rac_cook.py - the asset converters as cooker steps: what the engine's ToolCooker (rac/content/cook_tools.h)
runs for a mod (docs/modding.md, section 4, "L2"). Each step reads its part of the mod's folder and writes its part of the
build; it prints nothing the caller needs (the engine discards its output) and writes what it did to <build>/<step>.log.

    python3 tools/cook/rac_cook.py textures <mod dir> <build dir>
        every <mod>/textures/<name>/ (a folder textures.py exported: its textures.json and PNGs) -> <build>/textures/<name>.mrpt
    python3 tools/cook/rac_cook.py models <mod dir> <build dir>
        every <mod>/models/<name>.gltf or .glb -> <build>/models/<name>.obj with its .mtl and PNG textures

Exit code 0 when every input cooked; 1 when one failed (its line in the log says why; the others are still cooked).
"""
import os
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import models  # noqa: E402
import textures  # noqa: E402


def cook_textures(mod, build, log):
    src = os.path.join(mod, "textures")
    bad = 0
    names = sorted(n for n in os.listdir(src) if os.path.isfile(os.path.join(src, n, "textures.json"))) if os.path.isdir(src) else []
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


def cook_models(mod, build, log):
    src = os.path.join(mod, "models")
    bad = 0
    names = sorted(n for n in os.listdir(src) if n.lower().endswith((".gltf", ".glb"))) if os.path.isdir(src) else []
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


STEPS = {"textures": cook_textures, "models": cook_models}


def main(argv):
    if len(argv) != 4 or argv[1] not in STEPS:
        print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
        return 2
    step, mod, build = argv[1], argv[2], argv[3]
    os.makedirs(build, exist_ok=True)
    log = []
    try:
        bad, n = STEPS[step](mod, build, log)
        log.append(f"{step}: {n - bad} of {n} cooked")
    except Exception:
        bad = 1
        log.append(f"{step}: failed:\n{traceback.format_exc()}")
    with open(os.path.join(build, step + ".log"), "w") as f:
        f.write("\n".join(log) + "\n")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
