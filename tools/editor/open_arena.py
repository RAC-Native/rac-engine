"""Open a personal copy of the installed Night Arena."""
import argparse
import json
from pathlib import Path
import shutil
import tempfile


def private_copy(mods):
    source = mods / "night-arena"
    target = mods / "my-arena"
    level = target / "level" / "level.txt"
    if target.exists() or target.is_symlink():
        if target.is_symlink() or level.resolve() != level or not level.is_file():
            raise ValueError(f"Cannot safely open {level}. Your copy has been left alone.")
        return level
    if not (source / "level" / "level.txt").is_file():
        raise ValueError(f"Night Arena is missing from {mods}. Run the game's setup first.")
    with tempfile.TemporaryDirectory(dir=mods, prefix=".copy-") as tmp:
        staged = Path(tmp) / target.name
        shutil.copytree(source, staged, ignore=shutil.ignore_patterns(".bundled-mod"))
        manifest = staged / "mod.json"
        info = json.loads(manifest.read_text(encoding="utf-8"))
        info["name"] = "My Arena"
        info["level"]["id"] = target.name
        manifest.write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
        staged.rename(target)
    return level


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path, help="RAC1 game folder")
    parser.add_argument("--mods", type=Path, help="installed mods folder (default GAME/mods)")
    parser.add_argument("--exe", type=Path, help="game executable for Cook and Play")
    args = parser.parse_args()
    try:
        import tkinter as tk
        import rac_editor
    except ImportError:
        raise SystemExit("The editor needs Python 3 with Tk. Enable Tcl/Tk in Python setup or install python3-tk.")
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        raise SystemExit(f"Cannot open the Tk window. Start from a graphical desktop. {exc}")
    try:
        level = private_copy((args.mods or args.game / "mods").resolve())
        project = rac_editor.Project(args.game, args.game / "assets", level.parents[1], exe=args.exe)
        rac_editor.Editor(root, str(level), project=project)
    except (OSError, ValueError, KeyError) as exc:
        raise SystemExit(f"Cannot open Night Arena. {exc}")
    root.mainloop()


if __name__ == "__main__":
    main()
