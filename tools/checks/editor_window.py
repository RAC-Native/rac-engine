#!/usr/bin/env python3
"""The editor's window and the game's, side by side on a display of their own (Xvfb), driven as a person does: the editor's
buttons, the mouse and the keys in the game's window (XTEST). What the headless check (arena_acceptance.py editmode, its
*_session legs) cannot show: the windowed game started without any of the debug switches, the pointer's way to the gizmo, the
view flown by hand, and both windows following each other (docs/editor.md, E5).

    python3 tools/checks/editor_window.py --game <rac1 checkout> --assets <a private copy of its assets> --out <dir>

Needs Xvfb, libX11, libXtst and Pillow. The player's own settings are not read nor written: the game gets a configuration
folder of its own in --out."""
import argparse
import ctypes
import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
sys.path[:0] = [os.path.join(TOOLS, "editor"), os.path.join(TOOLS, "cook")]

import edit_link  # noqa: E402
import rac3_gameplay  # noqa: E402

BAD = 0


def say(good, text):
    global BAD
    BAD += not good
    print(("ok    " if good else "FAIL  ") + text, flush=True)


class X:
    """The display: windows by their title, the pointer and the keys (XTEST)."""

    def __init__(self, name):
        self.x = x = ctypes.CDLL("libX11.so.6")
        self.t = ctypes.CDLL("libXtst.so.6")
        x.XOpenDisplay.restype = ctypes.c_void_p
        x.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
        x.XDefaultRootWindow.restype = ctypes.c_ulong
        x.XQueryTree.argtypes = [ctypes.c_void_p, ctypes.c_ulong] + [ctypes.c_void_p] * 4
        x.XFetchName.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(ctypes.c_char_p)]
        x.XFree.argtypes = [ctypes.c_void_p]
        x.XGetGeometry.argtypes = [ctypes.c_void_p, ctypes.c_ulong] + [ctypes.c_void_p] * 7
        x.XMoveWindow.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int]
        x.XSetInputFocus.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_ulong]
        x.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
        x.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
        self.t.XTestFakeMotionEvent.argtypes = [ctypes.c_void_p] + [ctypes.c_int] * 3 + [ctypes.c_ulong]
        self.t.XTestFakeButtonEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        self.t.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        self.d = x.XOpenDisplay(name.encode())
        self.root = x.XDefaultRootWindow(self.d)

    def windows(self):
        r, p, n = ctypes.c_ulong(), ctypes.c_ulong(), ctypes.c_uint()
        kids = ctypes.POINTER(ctypes.c_ulong)()
        self.x.XQueryTree(self.d, self.root, ctypes.byref(r), ctypes.byref(p), ctypes.byref(kids), ctypes.byref(n))
        out = []
        for i in range(n.value):
            name = ctypes.c_char_p()
            if self.x.XFetchName(self.d, kids[i], ctypes.byref(name)) and name.value:
                out.append((kids[i], name.value.decode("utf-8", "replace")))
        if n.value:
            self.x.XFree(kids)
        return out

    def rect(self, w):
        r = ctypes.c_ulong()
        v = [ctypes.c_int(), ctypes.c_int()] + [ctypes.c_uint() for _ in range(4)]
        self.x.XGetGeometry(self.d, w, ctypes.byref(r), *[ctypes.byref(k) for k in v])
        return [k.value for k in v[:4]]

    def place(self, w, x, y):
        self.x.XMoveWindow(self.d, w, x, y)
        self.x.XSetInputFocus(self.d, w, 1, 0)
        self.x.XSync(self.d, 0)

    def move(self, x, y):
        self.t.XTestFakeMotionEvent(self.d, -1, int(round(x)), int(round(y)), 0)
        self.x.XSync(self.d, 0)

    def button(self, b, down):
        self.t.XTestFakeButtonEvent(self.d, b, int(down), 0)
        self.x.XSync(self.d, 0)

    def key(self, sym, down):
        self.t.XTestFakeKeyEvent(self.d, self.x.XKeysymToKeycode(self.d, sym), int(down), 0)
        self.x.XSync(self.d, 0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", required=True)
    ap.add_argument("--assets", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--display", default=":97")
    a = ap.parse_args()
    a.game, a.assets, a.out = (os.path.abspath(p) for p in (a.game, a.assets, a.out))
    shutil.rmtree(os.path.join(a.out, "window"), ignore_errors=True)
    top = os.path.join(a.out, "window")
    os.makedirs(os.path.join(top, "config"))
    for k in [k for k in os.environ if k.startswith("RAC1_")] + ["WAYLAND_DISPLAY"]:  # (no debug switch, no other display)
        os.environ.pop(k, None)
    os.environ.update(DISPLAY=a.display, XDG_CONFIG_HOME=os.path.join(top, "config"), XDG_SESSION_TYPE="x11",
                      PULSE_SERVER="unix:/nonexistent", PIPEWIRE_REMOTE="none")  # (silent: no sound server)
    server = subprocess.Popen(["Xvfb", a.display, "-screen", "0", "2560x1080x24", "+extension", "GLX"],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(2)
    ed = None
    try:
        import tkinter as tk
        from PIL import ImageGrab
        import rac_editor
        x = X(a.display)
        doc = os.path.join(top, "level00.json")
        data = rac3_gameplay.wad_decompress(rac3_gameplay.rac1_gameplay_packed(a.assets, 0))
        with open(doc, "w") as f:
            json.dump(rac3_gameplay.to_doc(data, 0, "rac1"), f, indent=1)
        root = tk.Tk()
        rac1 = (a.assets, 0, os.path.join(top, "mods", "level00-edit"), a.game)
        ed = rac_editor.Editor(root, doc, rac1=rac1, session=rac_editor.session_of(doc, a.game, None, rac1))
        session = ed.session
        session.prefix = ["systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=6G", "-p", "MemorySwapMax=0", "-p", "RuntimeMaxSec=900"]

        def run(seconds=0.0, until=None, limit=300):
            t0 = time.time()
            while time.time() - t0 < (limit if until else seconds):
                root.update()
                if until and until():
                    return True
                time.sleep(0.01)
            return until is None

        def picture(name):
            ImageGrab.grab(xdisplay=a.display).save(os.path.join(top, name + ".png"))

        def ask(cmd, **k):
            return session.link.request(cmd, **k)

        def listing():
            return {e["id"]: e for e in ask("entities")["entities"] if e["id"] and e.get("state", 0) >= 0}

        run(1.0)
        ed.game_open()
        say(run(until=lambda: session.state in ("held", "off")) and session.state == "held",
            f"the game's window opened held on the level, without a debug switch ({session.state})")
        mine = {w for w, n in x.windows() if "editor" in n.lower()}
        game = [(w, n) for w, n in x.windows() if w not in mine and x.rect(w)[2] > 300 and "tk" not in n.lower()]
        print("      windows:", x.windows(), flush=True)
        w = game[0][0]
        x.place(w, 1250, 0)
        run(2.0)
        left, upper, width, height = x.rect(w)
        view = ask("camera")
        o = ask("overlay")
        say(view.get("pos") is not None and o["pictures"] > 0, f"the first view is the game's own camera: {view}")
        picture("1-open")

        # an object chosen in the editor: selected in the game, Find turns the view to it
        ent = next(e for e in ed.entities if e.kind == "moby" and e.record["class"] == 1060 and e.record["uid"] == 100)
        gid = session.game_id(ent)
        ed.select(ent)
        ed.game_find()
        run(1.0)
        view, o = ask("camera"), ask("overlay")
        say(o["lines"] and ask("mouse").get("selected") == [gid], f"chosen in the editor: {gid} selected in the game, Find turned the view")
        picture("2-found")

        def pixel(p):
            """Where a place is on the screen, in the game's window."""
            q = edit_link.view_point(view["pos"], view["yaw"], view["pitch"], 60.0, view["picture"]["aspect"], p)
            return left + (q[0] + 1) / 2 * width, upper + (1 - q[1]) / 2 * height

        # the empty view clicked: nothing selected; the object clicked: selected, and in the editor too
        g = listing()[gid]
        x.move(left + 4, upper + 4)
        run(0.2)
        x.button(1, True), run(0.2), x.button(1, False), run(0.5)
        none = ask("mouse").get("selected")
        x.move(*pixel(g["sphere"][:3]))
        run(0.3)
        x.button(1, True), run(0.2), x.button(1, False), run(0.8)
        got = ask("mouse").get("selected")
        say(got == [gid] and none != [gid] and ed.selected is not None and session.key(ed.selected) == session.key(ent),
            f"clicked in the game's window: {none} then {got}, the editor's selection the same object")

        # its z arrow dragged up
        ray = edit_link.view_ray(view["yaw"], view["pitch"], 60.0, 1.0, 0.0, 0.0)
        size = 0.12 * sum((g["pos"][k] - view["pos"][k]) * ray[k] for k in range(3))
        hold = [g["pos"][0], g["pos"][1], g["pos"][2] + 0.6 * size]
        was = next(e for e in ed.model.entities() if session.key(e) == session.key(ent)).position()
        x.move(*pixel(hold))
        run(0.3)
        x.button(1, True), run(0.3)
        for i in range(1, 11):
            x.move(*pixel([hold[0], hold[1], hold[2] + 0.15 * i]))
            run(0.05)
        run(0.3)
        x.button(1, False), run(0.8)
        now = next(e for e in ed.model.entities() if session.key(e) == session.key(ent)).position()
        there = listing()[gid]["pos"]
        up, gone = now[2] - was[2], there[2] - g["pos"][2]
        say(abs(up - 1.5) < 0.1 and abs(gone - up) < 0.01 and max(abs(now[k] - was[k]) for k in (0, 1)) < 1e-3,
            f"its z arrow dragged by the mouse: {up:.3f} up in the editor, {gone:.3f} in the game (1.5 asked)")
        picture("3-dragged")

        # the view turned with the right button and flown with W
        before = ask("camera")
        x.move(left + width / 2, upper + height / 2)
        run(0.3)
        x.button(3, True), run(0.2)
        x.move(left + width / 2 + 100, upper + height / 2)
        run(0.3)
        x.key(0x77, True), run(0.5), x.key(0x77, False), run(0.2)
        x.button(3, False), run(0.5)
        after = ask("camera")
        turned = (after["yaw"] - before["yaw"] + 180) % 360 - 180
        flown = sum((p - q) ** 2 for p, q in zip(after["pos"], before["pos"])) ** 0.5
        say(abs(turned + 20) < 1.0 and 3 < flown < 15, f"the view turned {turned:.1f} degrees by the right button, flown {flown:.1f} units with W")

        # an arrow key's move in the editor: seen in the game; Reload: the level as it is now
        ed.select(next(e for e in ed.entities if session.key(e) == session.key(ent)))
        ed.raise_by(1.0)
        run(0.5)
        shown = listing()[gid]["pos"][2] - there[2]
        say(abs(shown - 1.0) < 0.01, f"raised by 1 in the editor: {shown:.3f} in the game's window")
        ed.undo(), run(0.3)
        z1, m1 = listing()[gid]["pos"][2] - there[2], ed.selected.position()[2] - now[2]
        ed.undo(), run(0.3)
        z2, m2 = listing()[gid]["pos"][2] - g["pos"][2], ed.selected.position()[2] - was[2]
        ed.redo(), run(0.3), ed.redo(), run(0.3)
        z3, m3 = listing()[gid]["pos"][2] - there[2], ed.selected.position()[2] - now[2]
        say(max(map(abs, (z1, m1, z2, m2, z3 - 1, m3 - 1))) < 0.01 and ed.selected is not None,
            f"undone twice (the editor's move, then the one made in the game) and redone: off by {z1:.4f}, {z2:.4f}, {z3 - 1:.4f} in the game")
        x.place(w, 1250, 0)
        for sym, way, off in ((0x7A, "Ctrl+Z", -1.0), (0x79, "Ctrl+Y", 0.0)):
            x.key(0xFFE3, True), x.key(sym, True), run(0.3), x.key(sym, False), x.key(0xFFE3, False), run(0.5)
            z4 = listing()[gid]["pos"][2] - there[2] - 1 - off
            say(abs(z4) < 0.01, f"{way} in the game's window: off by {z4:.4f}")
        want = next(e for e in ed.model.entities() if session.key(e) == session.key(ent)).position()[2]
        pid = session.proc.pid
        ed.game_reload()
        ok = run(until=lambda: session.state in ("held", "off")) and session.state == "held"
        run(1.0)
        z = listing()[gid]["pos"][2] if ok else 0.0
        say(ok and session.proc.pid == pid and abs(z - want) < 0.01, f"Reload: the same game, the object at z {z:.3f} (the editor's {want:.3f})")
        picture("4-reloaded")

        # Play, Hold
        f0 = ask("hello")["frame"]
        ed.game_play()
        run(2.0)
        x.move(*pixel(g["sphere"][:3])), x.button(1, True), run(0.2), x.button(1, False)
        picture("5-playing")
        ed.game_play()
        run(0.5)
        f1 = ask("hello")["frame"]
        say(f1 - f0 > 20 and session.state == "held", f"Play ran {f1 - f0} frames, Hold stopped it")

        # the game's window closed from the editor
        log = session.log
        ed.close()
        ed = None
        with open(log, "rb") as f:
            text = f.read().decode("utf-8", "replace")
        say("debug tools on" not in text, "the game ran as a player's: no debug tools")
    finally:
        if ed is not None:
            print("      the game's log:", ed.session.log, flush=True)
            ed.close()
        server.terminate()
        server.wait()
    print(f"editor_window: {'all checks passed' if not BAD else str(BAD) + ' checks failed'}; pictures in {top}", flush=True)
    return 1 if BAD else 0


if __name__ == "__main__":
    sys.exit(main())
