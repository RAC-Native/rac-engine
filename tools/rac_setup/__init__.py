"""rac_setup: the games' setup, shared (docs/setup.md). A game's tools/setup.py brings engine/ to the release it pins
(tools/engine_fetch.py, a file each game carries: this package is not there before it), then describes itself to setup.Setup:
its numbers and names in tools/setup.json, its own steps as methods.

    console.py   the lines the player and the launcher read
    disc.py      the disc image: which game it is, its files, its link in assets/iso
    system.py    the tools and libraries the build needs, and how many jobs the computer can take
    update.py    --update: the new sources (git or GitHub's source zip), the setup of them, the previous version put back
    win_dlls.py  the DLLs a Windows program needs, beside it
    windows/     the private MSYS2 setup.cmd uses (toolchain.ps1)
    game_files/  the files every game carries unchanged (game_files.py copies and checks them)
"""
