#!/usr/bin/env python3
"""Puts a game's program in the launcher's PS5 app: install.py <PS5_Vulkan> <the linked program> <the app> <id> [<path in the
game's folder>=<file or folder>...]. The program is signed as homebrew loaders take it (fake-signed). NEW_APP=1: the app is a folder
to copy over the one on the console, with nothing else in it."""
import os
import pathlib
import shutil
import subprocess
import sys

root, program, app, game = pathlib.Path(sys.argv[1]), sys.argv[2], pathlib.Path(sys.argv[3]), sys.argv[4]
tool = root / "build/runtime-shim/ps5-native-tool"
if not os.environ.get("NEW_APP") and not (app / "eboot.bin").is_file():
    sys.exit(f"{app}: not the launcher's app (rac-native-launcher's ps5/build.sh makes it)")
folder = app / "games" / game
folder.mkdir(parents=True, exist_ok=True)
out = folder / f"{game}.bin"
subprocess.run([tool, "self", "--sign", "--in", program, "--out", out, "--magic", "0x1D3D154F"], check=True, stdout=subprocess.DEVNULL)
subprocess.run([tool, "self", "--inspect", "--file", out], check=True, stdout=subprocess.DEVNULL)
for a in sys.argv[5:]:
    to, source = a.split("=", 1)
    source = pathlib.Path(source)
    (folder / to).parent.mkdir(parents=True, exist_ok=True)
    if source.is_dir():
        shutil.copytree(source, folder / to, dirs_exist_ok=True, ignore=shutil.ignore_patterns(".DS_Store"))
    else:
        shutil.copyfile(source, folder / to)
print(f"built: {folder}")
