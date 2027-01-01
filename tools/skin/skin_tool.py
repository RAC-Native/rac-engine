#!/usr/bin/env python3
"""Painted RAC1 PNGs to a local mod or a contribution recipe. Opens Tk by default."""
import argparse
import os
from pathlib import Path

from painting import LEGEND, NOTE, encode, export, preview, save_original
from rac1_textures import PARTS


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=Path(os.getenv("RAC1_ASSETS", "assets")))
    parser.add_argument("--character", choices=PARTS, default="ratchet")
    parser.add_argument("--part", action="append", help="Ratchet: body (default), gear, belt. Clank: back (default), playable")
    parser.add_argument("--original-out", type=Path, help="save a PNG for painting")
    parser.add_argument("--painted", type=Path, action="append", help="repeat with --part to include more textures")
    parser.add_argument("--mask", action="append", help="one per painting, use - for built-in")
    parser.add_argument("--preview", type=Path, help="new folder for local comparison pictures")
    parser.add_argument("--mod", type=Path, help="new mod folder, e.g. mods/my-skin")
    parser.add_argument("--recipe", type=Path, help="new contribution folder, e.g. export/my-skin")
    parser.add_argument("--name", default="")
    parser.add_argument("--author", default="")
    parser.add_argument("--eyes", default="", help="Clank eye pulse, e.g. #3aa0ff")
    args = parser.parse_args(argv)
    choices = PARTS[args.character]
    parts = args.part or [next(iter(choices))]
    if len(set(parts)) != len(parts) or not set(parts) <= choices.keys():
        parser.error("Choose distinct parts from " + ", ".join(choices))
    if not (args.painted or args.mod or args.recipe or args.preview or args.original_out):
        from skin_window import run
        run(args, parts[0])
        return
    try:
        if args.original_out:
            if len(parts) != 1:
                parser.error("--original-out saves one part at a time")
            save_original(args.assets, args.character, parts[0], args.original_out)
            print("Local original saved to", args.original_out)
            if not (args.painted or args.mod or args.recipe or args.preview):
                return
        masks = args.mask or ["-"] * len(parts)
        if len(args.painted or []) != len(parts) or len(masks) != len(parts):
            parser.error("Give one --painted PNG per part and, if using --mask, one mask per part.")
        previews = []
        for part, path, mask in zip(parts, args.painted, masks):
            p = preview(args.assets, args.character, part, path, None if mask == "-" else mask)
            previews.append(p)
            print(part, p.key, p.summary())
        print(NOTE)
        if args.preview:
            args.preview.mkdir(parents=True)
            for part, p in zip(parts, previews):
                for label, image in p.pictures().items():
                    (args.preview / f"{part}-{label}.png").write_bytes(encode(*image))
            print("Local previews in", args.preview, LEGEND)
        for folder, local in ((args.mod, True), (args.recipe, False)):
            if folder:
                export(folder, local, args.character, previews, args.name, args.author, args.eyes)
                print("Local mod in" if local else "Recipe in", folder)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
