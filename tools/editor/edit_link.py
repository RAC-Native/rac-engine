#!/usr/bin/env python3
"""tools/editor/edit_link.py - the editor's side of the game's edit mode (docs/editor.md, "The in-game edit mode").

A game started with `--edit [port]` listens on 127.0.0.1 and prints "[edit] listening on 127.0.0.1:<port>"; it is held
before its first game frame. GameLink connects, sends requests (one JSON object a line) and reads the answers and the
game's events (lines with "event"):

    link = GameLink(port)
    link.request("hello")                    -> {"ok": true, "game": "rac1", "frame": 0, ...}
    link.request("play", until="level")      (held again at the first frame after a level's start)
    link.wait_event("paused")
    link.request("entities")["entities"]     (held only)
    link.request("step", n=10); link.wait_event("paused")
    link.request("quit")

    python3 tools/editor/edit_link.py <port> <cmd> [key=value ...]     one request, its answer printed
"""
import json
import socket
import sys
import time


class GameLink:
    def __init__(self, port, host="127.0.0.1", timeout=120.0):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.buf = b""
        self.events = []

    def _line(self):
        while b"\n" not in self.buf:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("the game closed the link")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return json.loads(line)

    def request(self, cmd, **args):
        """The game's answer to `cmd` (events that come before it are kept for wait_event)."""
        q = dict(args)
        q["cmd"] = cmd
        self.sock.sendall((json.dumps(q) + "\n").encode())
        while True:
            m = self._line()
            if "event" in m:
                self.events.append(m)
                continue
            return m

    def wait_event(self, name):
        """The next event `name` (one already received first)."""
        for i, e in enumerate(self.events):
            if e["event"] == name:
                return self.events.pop(i)
        while True:
            m = self._line()
            if m.get("event") == name:
                return m
            if "event" in m:
                self.events.append(m)

    def close(self):
        self.sock.close()


def port_from_log(path, timeout=4 * 3600.0):
    """The port a game printed in its log ("[edit] listening on 127.0.0.1:<port>"), waiting for it."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            with open(path, "rb") as f:
                for line in f.read().decode("utf-8", "replace").splitlines():
                    if line.startswith("[edit] listening on 127.0.0.1:"):
                        return int(line.split(":")[-1].split()[0])
        except FileNotFoundError:
            pass
        time.sleep(0.2)
    raise TimeoutError(f"no edit port in {path}")


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    args = {}
    for kv in argv[3:]:
        k, v = kv.split("=", 1)
        try:
            args[k] = json.loads(v)
        except ValueError:
            args[k] = v
    link = GameLink(int(argv[1]))
    print(json.dumps(link.request(argv[2], **args), indent=1))
    link.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
