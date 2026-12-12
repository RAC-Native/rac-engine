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

    def poll(self):
        """The events come so far, without waiting (ConnectionError once the game has closed the link)."""
        import select
        while select.select([self.sock], [], [], 0)[0]:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("the game closed the link")
            self.buf += chunk
        while b"\n" in self.buf:
            m = self._line()
            if "event" in m:
                self.events.append(m)
        out, self.events = self.events, []
        return out

    def close(self):
        self.sock.close()


def port_from_log(path, timeout=4 * 3600.0):
    """The port a game printed in its log ("[edit] listening on 127.0.0.1:<port>"), waiting for it."""
    t0 = time.time()
    while True:
        try:
            with open(path, "rb") as f:
                for line in f.read().decode("utf-8", "replace").splitlines():
                    if line.startswith("[edit] listening on 127.0.0.1:"):
                        return int(line.split(":")[-1].split()[0])
        except FileNotFoundError:
            pass
        if time.time() - t0 >= timeout:
            raise TimeoutError(f"no edit port in {path}")
        time.sleep(0.2)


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


# ---- the edit view's maths (the editor's own; the game's is src/host/edit_mode.cpp's): docs/editor.md, E2 ----
def view_ray(yaw, pitch, fov, aspect, x, y):
    """The direction (length 1) through (x, y) in -1..1 of a view turned `yaw` degrees about +z from +x and `pitch` up."""
    import math
    cy, sy = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    cp, sp = math.cos(math.radians(pitch)), math.sin(math.radians(pitch))
    f, r, u = (cp * cy, cp * sy, sp), (sy, -cy, 0.0), (-sp * cy, -sp * sy, cp)
    t = math.tan(math.radians(fov) / 2)
    d = [f[k] + x * t * aspect * r[k] + y * t * u[k] for k in range(3)]
    n = math.sqrt(sum(v * v for v in d))
    return [v / n for v in d]


def view_point(pos, yaw, pitch, fov, aspect, p):
    """Where the point p falls in a view at `pos` (view_ray's): (x, y) in -1..1 (right, up), None behind the view."""
    import math
    cy, sy = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    cp, sp = math.cos(math.radians(pitch)), math.sin(math.radians(pitch))
    f, r, u = (cp * cy, cp * sy, sp), (sy, -cy, 0.0), (-sp * cy, -sp * sy, cp)
    v = [p[k] - pos[k] for k in range(3)]
    z = sum(v[k] * f[k] for k in range(3))
    if z <= 1e-6:
        return None
    t = math.tan(math.radians(fov) / 2)
    return (sum(v[k] * r[k] for k in range(3)) / (z * t * aspect), sum(v[k] * u[k] for k in range(3)) / (z * t))


def read_ppm(path):
    """A binary PPM (P6, 8 bits): (width, height, the rows' bytes, RGB)."""
    with open(path, "rb") as f:
        data = f.read()
    fields, i = [], 0
    while len(fields) < 4:
        while data[i:i + 1].isspace():
            i += 1
        if data[i:i + 1] == b"#":
            while data[i:i + 1] not in (b"\n", b""):
                i += 1
            continue
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        fields.append(data[i:j])
        i = j
    if fields[0] != b"P6" or int(fields[3]) != 255:
        raise ValueError(f"{path}: not an 8-bit P6")
    w, h = int(fields[1]), int(fields[2])
    return w, h, data[i + 1:i + 1 + w * h * 3]


def rail_point(origin, d, entity):
    """A rail as the entity a ray meets: its sphere at the one of its points the ray is most on (the game's pick does so)."""
    at = [dict(entity, kind="", sphere=list(p) + [entity["sphere"][3]]) for p in entity["points"]]
    at = [e for e in at if hit(origin, d, e) is not None]
    return min(at, key=lambda e: ray_score(origin, d, e)) if at else None


def hit(origin, d, entity):
    """Where the ray from `origin` along `d` meets an `entities` entry's shape (its box, else its sphere) from outside, None if
    not (or the origin is inside the sphere)."""
    import math
    if entity is not None and entity.get("kind") == "rail":
        entity = rail_point(origin, d, entity)
    if entity is None:
        return None
    if entity.get("hi"):
        t0, t1 = 0.0, 1e30
        for k in range(3):
            a, b = sorted((entity["pos"][k], entity["hi"][k]))
            if abs(d[k]) < 1e-12:
                if not a <= origin[k] <= b:
                    return None
                continue
            ta, tb = sorted(((a - origin[k]) / d[k], (b - origin[k]) / d[k]))
            t0, t1 = max(t0, ta), min(t1, tb)
            if t0 > t1:
                return None
        return t0
    s = entity.get("sphere")
    if not s or s[3] <= 0:
        return None
    oc = [origin[k] - s[k] for k in range(3)]
    b = sum(oc[k] * d[k] for k in range(3))
    c = sum(v * v for v in oc) - s[3] * s[3]
    if c <= 0:
        return None  # (the origin inside: the game takes it only when the ray meets nothing from outside)
    disc = b * b - c
    if disc < 0 or b > 0:
        return None
    return -b - math.sqrt(disc)


def ray_score(origin, d, entity):
    """How much the ray is on an entity: its centre's distance from the ray over its size (the game's pick takes the least)."""
    import math
    if entity.get("kind") == "rail":
        entity = rail_point(origin, d, entity) or entity
    if entity.get("hi"):
        c = [(a + b) / 2 for a, b in zip(entity["pos"], entity["hi"])]
        size = math.sqrt(sum(((b - a) / 2) ** 2 for a, b in zip(entity["pos"], entity["hi"])))
    else:
        c, size = entity["sphere"][:3], entity["sphere"][3]
    along = sum((c[k] - origin[k]) * d[k] for k in range(3))
    off = math.sqrt(sum((c[k] - origin[k] - along * d[k]) ** 2 for k in range(3)))
    return off / max(size, 1e-3)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
