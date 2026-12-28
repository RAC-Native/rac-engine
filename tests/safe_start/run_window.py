#!/usr/bin/env python3
"""The question in its real window, driven with xdotool on an X display: xvfb-run -a python3 run_window.py <build dir>/ask_window [picture.png]
Each way a run may end, then what the next start does; the keyboard, the mouse and the window's close as answers."""
import ctypes
import os
import pathlib
import subprocess
import sys
import tempfile
import time

exe = str(pathlib.Path(sys.argv[1]).resolve())
picture = sys.argv[2] if len(sys.argv) > 2 else None
scratch = tempfile.mkdtemp(prefix="safe-start-")
env = dict(os.environ, XDG_CONFIG_HOME=scratch, RAC1_CRASH_DIR=scratch + "/reports", LC_ALL="it_IT.UTF-8", PATH=scratch + ":" + os.environ["PATH"])
for name in ("zenity", "kdialog"):  # (the crash's own message: nobody there to close it)
    pathlib.Path(scratch, name).write_text("#!/bin/sh\nexit 1\n")
    os.chmod(pathlib.Path(scratch, name), 0o755)
failed = 0
# (held for the whole run: Xvfb starts over when its last client leaves, and a program that starts just then finds no display)
xlib = ctypes.CDLL("libX11.so.6")
xlib.XOpenDisplay.restype = ctypes.c_void_p
connection = xlib.XOpenDisplay(None)


def x(*args):
    return subprocess.run(["xdotool", *map(str, args)], capture_output=True, text=True).stdout.split()


def window(name, seconds=5.0):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        found = x("search", "--onlyvisible", "--name", name)
        if found:
            time.sleep(0.25)
            return found[0]
        time.sleep(0.05)
    return None


def start(*args, **more):
    return subprocess.Popen([exe, *map(str, args)], env=dict(env, **more), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)


class ClientMessage(ctypes.Structure):
    _fields_ = [("type", ctypes.c_int), ("serial", ctypes.c_ulong), ("send_event", ctypes.c_int), ("display", ctypes.c_void_p), ("window", ctypes.c_ulong),
                ("message_type", ctypes.c_ulong), ("format", ctypes.c_int), ("data", ctypes.c_long * 5), ("room", ctypes.c_long * 24)]


def close(w):
    """WM_DELETE_WINDOW: what a desktop sends for Alt+F4 and for the window's X"""
    lib = ctypes.CDLL("libX11.so.6")
    lib.XOpenDisplay.restype = ctypes.c_void_p
    lib.XInternAtom.restype = ctypes.c_ulong
    lib.XInternAtom.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
    lib.XSendEvent.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_long, ctypes.c_void_p]
    lib.XCloseDisplay.argtypes = [ctypes.c_void_p]
    d = lib.XOpenDisplay(None)
    e = ClientMessage(type=33, window=int(w), message_type=lib.XInternAtom(d, b"WM_PROTOCOLS", 0), format=32)
    e.data[0] = lib.XInternAtom(d, b"WM_DELETE_WINDOW", 0)
    lib.XSendEvent(d, int(w), 0, 0, ctypes.byref(e))
    lib.XCloseDisplay(d)


def check(what, got, want):
    global failed
    ok = got == want
    failed += not ok
    print(("ok      " if ok else "FAILED  ") + what + ("" if ok else f": {got!r}, not {want!r}"), flush=True)


def ends(what, how, asks, **more):
    """A run that ends in this way (`how` drives it), then the next start: does it ask? Its answer: Enter, Start normally."""
    how()
    p = start()
    w = window("^Ratchet & Clank$", 1.5)
    check(what, "asks" if w else "starts", "asks" if asks else "starts")
    if w:
        x("windowfocus", "--sync", w, "key", "Return")
    check(what + ", the answer", p.communicate(timeout=10)[0].split()[-1], "normal")


def played(*args, act=None):
    p = start(*args)
    w = window("^the game$")
    if act:
        act(p, w)
    p.communicate(timeout=8)


ends("a run that ends by itself", lambda: played("play", 0.3), False)
ends("Alt+F4 or the window's X", lambda: played("play", 30, act=lambda p, w: close(w)), False)
ends("a crash after Alt+F4", lambda: played("close-crash", 30, act=lambda p, w: close(w)), False)
ends("SIGTERM (the desktop's log out)", lambda: played("play", 30, act=lambda p, w: p.terminate()), False)
ends("a crash", lambda: played("crash", 0.3), True)
ends("killed", lambda: played("kill", 0, act=lambda p, w: p.kill()), True)


def answer(what, act, want, again=False):
    played("crash", 0.2)
    p = start()
    w = window("^Ratchet & Clank$")
    x("windowfocus", "--sync", w)
    act(w)
    check(what, p.communicate(timeout=10)[0].split()[-1], want)
    p = start()
    w = window("^Ratchet & Clank$", 1.5)
    check(what + ", the next start", "asks" if w else "starts", "asks" if again else "starts")
    if w:
        x("windowfocus", "--sync", w, "key", "Return")
    p.communicate(timeout=10)


def click(w, px, py):
    x("mousemove", "--window", w, px, py, "sleep", "0.2", "click", 1)


def shot(w):
    x("key", "Down")
    time.sleep(0.3)
    if picture:
        subprocess.run(["import", "-window", w, picture], check=True)
    x("key", "space")


def held(w):
    """Down held while the mouse, on the first choice, moves by a pixel"""
    x("mousemove", "--window", w, 480, 270)
    time.sleep(0.2)
    x("keydown", "Down")
    time.sleep(0.1)
    x("mousemove_relative", 1, 0)
    time.sleep(0.6)
    x("keyup", "Down", "key", "Return")


answer("the keyboard: down, space", shot, "safe")
answer("the keyboard: down held, the mouse resting on the other choice", held, "safe")
answer("the mouse: Safe mode", lambda w: click(w, 400, 380), "safe")
answer("the mouse: Start normally", lambda w: click(w, 400, 260), "normal")
answer("the question closed", close, "left", again=True)

played("crash", 0.2)
check("SAFE_MODE=0", start(RAC1_SAFE_MODE="0").communicate(timeout=5)[0].split()[-1], "normal")
check("SAFE_MODE=1", start(RAC1_SAFE_MODE="1").communicate(timeout=5)[0].split()[-1], "safe")

# two windows of the game: the second starts while the first one runs
first = start("play", 30)
w = window("^the game$")
check("a second window of the game", start().communicate(timeout=5)[0].split()[-1], "normal")
close(w)
first.communicate(timeout=10)
left = list(pathlib.Path(scratch).glob("*/running/*"))
check("nothing left in the settings folder", left, [])
sys.exit(failed != 0)
