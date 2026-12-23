#!/usr/bin/env python3
"""tools/editor/edit_link.py - the editor's side of the game's edit mode (docs/editor.md, "The in-game edit mode").

A game started with `--edit [port]` listens on 127.0.0.1 and prints "[edit] token <token>" and "[edit] listening on
127.0.0.1:<port>"; it is held before its first game frame. GameLink connects, gives the token (the game lets go a client
that does not), sends requests (one JSON object a line) and reads the answers and the game's events (lines with "event"):

    link = GameLink(port_from_log(log))      (the port a game printed, its token with it)
    link.request("hello")                    -> {"ok": true, "game": "rac1", "frame": 0, ...}
    link.request("play", until="level")      (held again at the first frame after a level's start)
    link.wait_event("paused")
    link.request("entities")["entities"]     (held only)
    link.request("step", n=10); link.wait_event("paused")
    link.request("quit")

    python3 tools/editor/edit_link.py <port>:<token> <cmd> [key=value ...]     one request, its answer printed
    python3 tools/editor/edit_link.py <the game's log> <cmd> [key=value ...]   the same, the port and the token from its log
"""
import json
import socket
import sys
import time


class Port(int):
    """A game's port, with the token it printed (None: a game from before there was one)."""
    token = None


class GameLink:
    def __init__(self, port, host="127.0.0.1", timeout=120.0, token=None):
        self.sock = socket.create_connection((host, int(port)), timeout=timeout)
        token = token or getattr(port, "token", None)
        if token:
            self.sock.sendall((token + "\n").encode())
        self.buf = b""
        self.events = []

    def _line(self):
        while b"\n" not in self.buf:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("the game closed the link (it ended, or the token is not its own)")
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
    """The port a game printed in its log ("[edit] listening on 127.0.0.1:<port>"), waiting for it: a Port, with its token."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            with open(path, "rb") as f:
                token = None
                for line in f.read().decode("utf-8", "replace").splitlines():
                    if line.startswith("[edit] token "):
                        token = line.split()[2]
                    if line.startswith("[edit] listening on 127.0.0.1:"):
                        port = Port(line.split(":")[-1].split()[0])
                        port.token = token
                        return port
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
    port, _, token = argv[1].partition(":")
    link = GameLink(int(port), token=token) if port.isdigit() else GameLink(port_from_log(argv[1], timeout=5.0))
    print(json.dumps(link.request(argv[2], **args), indent=1))
    link.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
