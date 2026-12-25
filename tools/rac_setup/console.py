"""The setup's lines. The launcher reads "[n/N] step" for its progress (rac-native-launcher src/main/games.ts, runJob)."""
import os
import sys


class Tolerant:
    """An output that may go away: with its console closed (Windows: WinError 233) or its reader gone, what is printed is lost
    and the work goes on."""

    def __init__(self, stream):
        self._stream = stream

    def write(self, text):
        try:
            return self._stream.write(text)
        except (OSError, ValueError):
            return len(text)

    def flush(self):
        try:
            self._stream.flush()
        except (OSError, ValueError):
            pass

    def isatty(self):
        try:
            return self._stream.isatty()
        except (OSError, ValueError):
            return False

    def __getattr__(self, name):
        return getattr(self._stream, name)


def tolerate_lost_console():
    for name in ("stdout", "stderr"):
        stream = getattr(sys, name)
        if stream is None:  # (Windows, a program without a console)
            setattr(sys, name, open(os.devnull, "w", encoding="utf-8"))
        elif not isinstance(stream, Tolerant):
            try:  # (a disc image's path may have letters the console's code page has not)
                stream.reconfigure(errors="backslashreplace")
            except (AttributeError, OSError, ValueError):
                pass
            setattr(sys, name, Tolerant(stream))


def color(code, text):
    use = sys.stdout.isatty() and os.environ.get("NO_COLOR") is None
    return f"\033[{code}m{text}\033[0m" if use else text


def step(n, total, msg):
    print("\n" + color("1;36", f"[{n}/{total}] {msg}"), flush=True)


def say(msg):
    print(f"[setup] {msg}", flush=True)


def ok(msg):
    print(color("32", f"  OK  {msg}"), flush=True)


def warn(msg):
    print(color("33", f"  !   {msg}"), flush=True)


def fail(msg):
    print(color("1;31", f"  ERROR  {msg}"), flush=True)
    sys.exit(1)


def ask(question, default):
    """A yes / no question; False when there is no one to answer it (the launcher closes stdin)."""
    if sys.stdin is None or not sys.stdin.isatty():
        return False
    try:
        reply = input(f"  {question} {'[Y/n]' if default else '[y/N]'} ").strip().lower()
    except (EOFError, KeyboardInterrupt):
        print()
        return False
    return default if not reply else reply.startswith("y")
