#!/usr/bin/env python3
"""game_files.py: the files every game carries unchanged (game_files/), copied into a game or checked against its own.

    python3 engine/tools/rac_setup/game_files.py check [<the game's folder>]   exit 1, naming them, when some differ
    python3 engine/tools/rac_setup/game_files.py copy  [<the game's folder>]

They are what a setup needs before engine/ is there: setup.sh, setup.cmd, tools/engine_fetch.py, tools/windows/engine.ps1.
"""
import os
import shutil
import sys

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "game_files")


def files():
    return sorted(os.path.relpath(os.path.join(d, f), HERE).replace(os.sep, "/") for d, _, fs in os.walk(HERE) for f in fs
                  if "__pycache__" not in d)


def content(path):
    try:
        with open(path, "rb") as f:
            return f.read().replace(b"\r\n", b"\n")  # (a .cmd's line endings are the checkout's)
    except OSError:
        return None


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[1] not in ("check", "copy"):
        sys.exit(__doc__)
    root = sys.argv[2] if len(sys.argv) == 3 else "."
    differ = [f for f in files() if content(os.path.join(HERE, f)) != content(os.path.join(root, f))]
    for f in differ:
        if sys.argv[1] == "copy":
            os.makedirs(os.path.dirname(os.path.join(root, f)), exist_ok=True)
            shutil.copy(os.path.join(HERE, f), os.path.join(root, f))
        print(f"{'copied' if sys.argv[1] == 'copy' else 'differs from the engine' + chr(39) + 's'}: {f}")
    return 1 if differ and sys.argv[1] == "check" else 0


if __name__ == "__main__":
    sys.exit(main())
