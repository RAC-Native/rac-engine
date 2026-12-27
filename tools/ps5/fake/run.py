#!/usr/bin/env python3
"""A game built with toolchain.cmake, run as an app of the PS5 (README.md): sandbox.c around it, /app0 a folder.

run.py <program> <app folder> <id> <disc image> <work folder> [--seconds N] [--pad <script>] [--pictures N] [NAME=value...]

The app folder is the launcher's (dist/ps5/PPSA99402): its games/<id> is seen in the work folder's app0/games, files by links, so
nothing there is changed; app0/data stays from one run to the next, as on the console. --pictures: what is
shown each N seconds, in the work folder (shown_<second>.ppm). NAME=value: env.txt's lines.
The exit is 0 when the game ended by itself and asked for the launcher with status 0. What the console would have refused is printed.
"""
import argparse, os, pathlib, struct, subprocess, sys, time

here = pathlib.Path(__file__).resolve().parent
# (asked for and done without: the games take the answer "not there")
KNOWN = ("not-there",)


def tree(source, to):
    for folder, _, files in os.walk(source, followlinks=True):
        at = to / os.path.relpath(folder, source)
        at.mkdir(parents=True, exist_ok=True)
        for f in files:
            if not (at / f).exists():
                (at / f).unlink(missing_ok=True)
                (at / f).symlink_to(os.path.join(folder, f))


def display(folder):
    """An X11 display of our own, its picture in a file of the folder"""
    r, w = os.pipe()
    x = subprocess.Popen(["Xvfb", "-displayfd", str(w), "-screen", "0", "640x360x24", "-nolisten", "tcp", "-fbdir", str(folder)], pass_fds=[w], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.close(w)
    return x, ":" + os.read(r, 16).decode().strip()


def picture(folder, to):
    """What the display shows, as a PPM (the file of Xvfb: an XWD, its header big-endian)"""
    d = (folder / "Xvfb_screen0").read_bytes()
    h = struct.unpack(">25I", d[:100])
    w, high, line, at = h[4], h[5], h[12], h[0] + 12 * h[19]
    rows = bytearray()
    for y in range(high):
        row = d[at + y * line : at + y * line + w * 4]
        rgb = bytearray(w * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = row[2::4], row[1::4], row[0::4]
        rows += rgb
    to.write_bytes(b"P6 %d %d 255\n" % (w, high) + rows)


def run(program, app, id, iso, work, seconds=120, pad="", env=(), pictures=0.0):
    root = pathlib.Path(work).resolve() / "app0"
    data = root / "data" / id
    data.mkdir(parents=True, exist_ok=True)
    (root / "isos").mkdir(exist_ok=True)
    tree(pathlib.Path(app) / "games" / id, root / "games" / id)
    image = root / "isos" / f"{id}.iso"
    image.unlink(missing_ok=True)
    image.symlink_to(pathlib.Path(iso).resolve())
    (data / "launch.txt").write_text(f"{id.upper()}_ISO=/app0/isos/{id}.iso\n")
    (data / "env.txt").write_text("".join(e + "\n" for e in env))
    box, report, after = root.parent / "sandbox.so", root.parent / "report.txt", root / "next.txt"
    if not box.exists() or box.stat().st_mtime < (here / "sandbox.c").stat().st_mtime:
        subprocess.run(["cc", "-std=gnu11", "-O2", "-fPIC", "-shared", str(here / "sandbox.c"), "-o", str(box), "-ldl", "-lpthread"], check=True)
    report.unlink(missing_ok=True), after.unlink(missing_ok=True)
    screen, name = display(root.parent)
    e = {k: v for k, v in os.environ.items() if k in ("PATH", "PS5_FAKE_SIZE", "LP_NUM_THREADS", "LD_LIBRARY_PATH", "VK_ICD_FILENAMES", "VK_DRIVER_FILES", "LANG")}
    e |= {"LD_PRELOAD": str(box), "PS5_FAKE_ROOT": str(root), "PS5_FAKE_REPORT": str(report), "PS5_FAKE_PAD": pad, "DISPLAY": name}
    began = time.time()
    for old in root.parent.glob("shown_*.ppm"):
        old.unlink()
    p = subprocess.Popen([str(pathlib.Path(program).resolve()), "--launcher"], cwd="/", env=e, stdin=subprocess.DEVNULL)
    code, taken = None, 0
    try:
        while code is None and time.time() - began < seconds:
            time.sleep(0.05)
            code = p.poll()
            if pictures and code is None and time.time() - began >= (taken + 1) * pictures:
                taken += 1
                picture(root.parent, root.parent / f"shown_{round(taken * pictures):04}.ppm")
    finally:
        if code is None:
            p.kill(), p.wait()
        screen.terminate(), screen.wait()
    lines = report.read_text(errors="replace").splitlines() if report.exists() else []
    return {"code": code, "next": after.read_text().strip() if after.exists() else "", "report": lines, "log": data / "game.txt", "seconds": time.time() - began}


def show(r):
    print(f"{r['seconds']:.0f} s, " + ("stopped by the time given" if r["code"] is None else f"exit {r['code']}") + f", then: {r['next'] or '(nothing)'}")
    for l in r["report"]:
        if not l.startswith(KNOWN):
            print("  " + l)


if __name__ == "__main__":
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for n in ("program", "app", "id", "iso", "work"):
        a.add_argument(n)
    a.add_argument("--seconds", type=float, default=120)
    a.add_argument("--pad", default="")
    a.add_argument("--pictures", type=float, default=0)
    a.add_argument("env", nargs="*")
    o = a.parse_intermixed_args()
    r = run(o.program, o.app, o.id, o.iso, o.work, o.seconds, o.pad, o.env, o.pictures)
    show(r)
    print(r["log"])
    sys.exit(0 if r["next"].endswith("--status=0") else 1)
