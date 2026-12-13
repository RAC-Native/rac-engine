#!/usr/bin/env python3
"""The smoke run (docs/testing.md, tier T1): a game played by its pad script at real settings, judged on fixed limits, not on
an older build's output.

  smoke.py <scenario.json> --game-dir <repo> --out <dir> [--bin <path>] [--baseline <result.json>] [--lock-wait <s>]
  smoke.py <scenario.json> --judge <dir>      judge again the files of an earlier run (no game started)

A scenario (tools/smoke/scenarios/*.json): "game", "bin", "args", "env", "frames", "play_from" (the first host frame of play),
"limits", "sentinels" (regular expressions no log line may match), "expect" (ones some line must match), "known" (check -> why: a
failure reported, not blocking). In bin, args and env: {game} the repository, {out} the run's directory, {frames}; {file:<path>}
a file's text. "pictures": checks on the run's screenshots (pictures.py); "variants": the scenario played again with other
"env", to compare with. "links": symbolic links made in the run's directory, where the game runs. Paths in the scenario are relative to {game}.

Each check is PASS, FAIL, KNOWN (fails, listed in "known"), or NOT MEASURED. The verdict: FAIL when a check fails; NOT RUN when the
game did not get to its play frames; INCOMPLETE when nothing fails but a check could not be measured; else PASS. Exit code: 0 only
for PASS, 1 FAIL, 2 NOT RUN, 3 INCOMPLETE. Linux only (systemd scopes, /proc).
"""
import argparse
import csv
import fcntl
import glob
import hashlib
import json
import os
import re
import signal
import subprocess
import sys
import time

TICK = os.sysconf("SC_CLK_TCK")
PAGE_KB = os.sysconf("SC_PAGE_SIZE") // 1024
GAMES = {"rac1-native", "rac2-native", "rac2-boot", "rac3-native", "deadlocked-nati"}  # (comm: 15 characters at most)
LOCK = os.path.expanduser("~/.rac-heavy.lock")  # (the PC's: every game run and heavy build of every session holds it)


def play_waits():
    """a play session (a *-play.service of systemd's) waits or runs: it goes first, as in ~/progetti/rac-tools/heavy-flock"""
    r = subprocess.run(["systemctl", "--user", "list-units", "--no-legend", "--plain", "--state=active,activating", "*-play.service"],
                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    return any(not line.startswith("rac1-after-play") for line in r.stdout.splitlines())


def procs():
    """pid -> (comm, its parent, its CPU seconds so far, its resident KB)"""
    out = {}
    for d in glob.glob("/proc/[0-9]*/stat"):
        try:
            s = open(d).read()
        except OSError:
            continue
        a, b = s.index("("), s.rindex(")")
        f = s[b + 2:].split()
        out[int(s[:a])] = (s[a + 1:b], int(f[1]), (int(f[11]) + int(f[12])) / TICK, int(f[21]) * PAGE_KB)
    return out


def tree(ps, root):
    """root and its descendants"""
    mine, grew = {root}, True
    while grew:
        more = {p for p, v in ps.items() if v[1] in mine} - mine
        mine |= more
        grew = bool(more)
    return mine


def expand(text, names):
    text = re.sub(r"\{file:([^}]*)\}", lambda m: open(os.path.join(names["game"], m.group(1))).read().strip(), text)
    for k, v in names.items():
        text = text.replace("{%s}" % k, str(v))
    return text


def take_turn(a):
    """the PC's lock, held until the runner ends"""
    lock = open(LOCK, "a")
    signal.signal(signal.SIGALRM, lambda *_: not_run("the lock not free after %d s" % a.lock_wait))
    signal.alarm(a.lock_wait)
    while True:
        while play_waits():
            time.sleep(3)
        fcntl.flock(lock, fcntl.LOCK_EX)  # (blocking: in the queue with the others' flock, not behind them all)
        if not play_waits():
            break
        fcntl.flock(lock, fcntl.LOCK_UN)  # (the play came while this waited: the turn is its)
    signal.alarm(0)
    t = time.time()
    while {v[0] for v in procs().values()} & GAMES:  # (a game started without the lock)
        if time.time() - t > 300:
            not_run("a game without the lock still runs: " + ", ".join(sorted({v[0] for v in procs().values()} & GAMES)))
        time.sleep(2)
    return lock


def run(sc, a):
    """the scenario, then its variants ("variants": name -> {"env"}, each in <out>/<name>), in one turn of the PC's"""
    lock = take_turn(a)
    play(sc, a, a.out)
    for name, v in sc.get("variants", {}).items():
        play(dict(sc, env=dict(sc["env"], **v["env"])), a, os.path.join(a.out, name))
    lock.close()


def play(sc, a, out):
    """the game once; its log, frames.csv and memory.csv in out, and what the runner saw in run.json"""
    os.makedirs(out, exist_ok=True)
    for f in ("log", "frames.csv", "memory.csv", "run.json", "result.json"):
        if os.path.exists(os.path.join(out, f)):
            os.remove(os.path.join(out, f))
    for f in glob.glob(os.path.join(glob.escape(out), "shot_*.ppm")):  # (an earlier run's pictures must not be judged as this one's)
        os.rename(f, os.path.join(out, "old_" + os.path.basename(f)))
    names = {"game": os.path.abspath(a.game_dir), "out": os.path.abspath(out), "frames": sc["frames"]}
    binary = os.path.abspath(a.bin) if a.bin else os.path.join(names["game"], sc["bin"])
    env = dict(os.environ, **{k: expand(v, names) for k, v in sc["env"].items()})
    unit = "rac-smoke-%d" % os.getpid()
    limit = sc.get("seconds", 600)
    cmd = ["systemd-run", "--user", "--scope", "--quiet", "--collect", "--unit=" + unit, "-p", "MemoryMax=8G",
           "-p", "MemorySwapMax=0", "-p", "RuntimeMaxSec=%d" % limit, "--", binary] + [expand(x, names) for x in sc["args"]]
    for d in sc.get("dirs", []):
        os.makedirs(expand(d, names), exist_ok=True)
    for name, to in sc.get("links", {}).items():
        path = os.path.join(out, name)
        if os.path.islink(path):
            os.remove(path)
        os.symlink(expand(to, names), path)
    built = provenance(names["game"], binary)  # (now: builds hold the lock too)
    t0 = time.time()
    busy, games, last = [], set(), procs()
    with open(os.path.join(out, "log"), "w") as log, open(os.path.join(out, "memory.csv"), "w") as mem:
        mem.write("seconds,frame,rss_mb\n")
        p = subprocess.Popen(cmd, cwd=expand(sc.get("cwd", "{out}"), names), env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            while p.poll() is None:
                time.sleep(1)
                now = procs()
                mine = tree(now, p.pid)
                # the other processes' CPU in this second, in cores; another game running
                busy.append(sum(v[2] - last[q][2] for q, v in now.items() if q not in mine and q in last))
                games |= {v[0] for q, v in now.items() if q not in mine and v[0] in GAMES}
                last = now
                rss = sum(now[q][3] for q in mine if q in now) / 1024
                if rss > 0:
                    mem.write("%.1f,%d,%.1f\n" % (time.time() - t0, frames_so_far(out), rss))
                    mem.flush()
        finally:
            subprocess.run(["systemctl", "--user", "kill", "--signal=KILL", unit + ".scope"], stderr=subprocess.DEVNULL)
            p.wait()
    info = {"binary": binary, **built, "exit": p.returncode, "seconds": round(time.time() - t0, 1),
            "others_cpu": round(sum(busy) / max(1, len(busy)), 2), "other_games": sorted(games)}
    json.dump(info, open(os.path.join(out, "run.json"), "w"), indent=1)


def not_run(why):
    print("smoke: %s\nSMOKE: NOT RUN" % why)
    sys.exit(2)


def git(d, *args):
    return subprocess.run(["git", "-C", d, *args], capture_output=True, text=True).stdout.strip()


def provenance(game, binary):
    """what the binary is: its hash and time, the repository's commit, the engine's, and an engine the build took in its place"""
    cache, override = os.path.join(os.path.dirname(binary), "CMakeCache.txt"), None
    if os.path.exists(cache):
        m = re.search(r"^RAC_ENGINE_DIR:[A-Z]*=(.*)$", open(cache, errors="replace").read(), re.M)
        override = m.group(1) if m else ""
    with open(binary, "rb") as f:
        sha = hashlib.file_digest(f, "sha1").hexdigest()[:12]
    engine = override or os.path.join(game, "engine")
    there = os.path.isdir(engine)
    committed = git(game, "log", "-1", "--format=%ct") or 0
    return {"sha1": sha, "older_than_commit": os.path.getmtime(binary) < int(committed), "built": time.strftime("%F %T", time.localtime(os.path.getmtime(binary))),
            "commit": git(game, "rev-parse", "--short", "HEAD"), "changed": bool(git(game, "status", "--porcelain", "-uno")),
            "engine": git(engine, "rev-parse", "--short", "HEAD") if there else None,
            "engine_changed": bool(git(engine, "status", "--porcelain", "-uno")) if there else None, "engine_override": override}


def frames_so_far(out):
    """the last whole row's host frame in frames.csv (the game's buffer makes it late by a few rows)"""
    try:
        with open(os.path.join(out, "frames.csv"), "rb") as f:
            f.seek(0, 2)
            f.seek(max(0, f.tell() - 16384))
            rows = f.read().split(b"\n")
        return int(rows[-2].split(b",")[0])
    except (OSError, IndexError, ValueError):
        return 0


def slope(points):
    """least squares, MB per 1,000 frames"""
    n = len(points)
    mx, my = sum(x for x, _ in points) / n, sum(y for _, y in points) / n
    d = sum((x - mx) ** 2 for x, _ in points)
    return 1000 * sum((x - mx) * (y - my) for x, y in points) / d if d else 0.0


def judge(sc, a):
    info = json.load(open(os.path.join(a.out, "run.json")))
    lim, start = sc["limits"], sc["play_from"]
    text = open(os.path.join(a.out, "log"), errors="replace").read().replace("\0", "")
    checks = {}

    def check(name, ok, said, value=None):
        checks[name] = {"result": "NOT MEASURED" if ok is None else "PASS" if ok else "FAIL", "said": said, "value": value}

    clock = sc.get("frame_clock", "csv")  # ("time": a game with no profiler CSV, its frames taken from the run's time)
    frames = []
    try:
        for r in csv.DictReader(open(os.path.join(a.out, "frames.csv"), errors="replace")):
            try:
                if int(r["frame"]) >= start:
                    frames.append(float(r["period_ms"]) / max(1, int(r["steps"])))
            except (TypeError, ValueError):
                continue  # (a last row cut short)
    except OSError:
        pass
    wanted = sc["frames"] - start
    mem = [(int(r["frame"]), float(r["rss_mb"]), float(r["seconds"])) for r in csv.DictReader(open(os.path.join(a.out, "memory.csv")))]
    if clock == "time":
        mem = [(int(sc["frames"] * m[2] / info["seconds"]), m[1], m[2]) for m in mem]
        started = info["exit"] == 0 or info["seconds"] >= 30  # (an end by itself after that is the game's fault, not a run that did not start)
        check("ran", info["exit"] == 0, "exit %d in %.0f s (frames estimated from the time)" % (info["exit"], info["seconds"]))
    else:
        started = bool(frames)
        check("ran", info["exit"] == 0 and len(frames) >= 0.95 * wanted,
              "exit %d, %d of %d play frames in %.0f s" % (info["exit"], len(frames), wanted, info["seconds"]))

    quiet = info["others_cpu"] <= lim.get("others_cpu", 1.5) and not info["other_games"]
    if "frame_ms" not in lim:
        pass  # (a memory run: its speed is not judged, so it needs no quiet PC)
    elif not frames:
        check("speed", None, "no play frames")
    else:
        frames.sort()
        good = 100 * sum(1 for x in frames if x <= lim["frame_ms"]) / len(frames)
        said = "%.1f %% of the game's frames within %.1f ms (limit %g %%), median %.1f, p99 %.1f ms" % (
            good, lim["frame_ms"], lim["frames_within"], frames[len(frames) // 2], frames[int(0.99 * (len(frames) - 1))])
        if not quiet:
            said += "; the PC was busy: others %.1f cores%s" % (info["others_cpu"], "".join(", " + g for g in info["other_games"]))
        check("speed", good >= lim["frames_within"] if quiet else None, said, round(good, 2))

    play = [m for m in mem if m[0] >= start]
    tail = [m for m in play if m[0] >= start + 2 * wanted / 3]
    if play:
        peak = max(m[1] for m in mem)
        check("memory peak", peak <= lim["rss_mb"], "%.0f MB (limit %g)" % (peak, lim["rss_mb"]), round(peak))
    else:
        check("memory peak", None, "no play samples")
    if "growth_mb" not in lim:
        pass  # (a short run, or one that changes level)
    elif len({m[0] for m in tail}) >= 5:
        g = slope([m[:2] for m in tail])
        check("memory growth", g <= lim["growth_mb"], "%.0f MB per 1,000 frames in the last third (limit %g)" % (g, lim["growth_mb"]), round(g, 1))
    else:
        check("memory growth", None, "%d samples in the last third" % len(tail))

    bad = [l for l in text.split("\n") for s in sc["sentinels"] if re.search(s, l)]
    check("log", not bad, "%d warning lines%s" % (len(bad), ": " + bad[0][:140] if bad else ""))
    missing = [s for s in sc.get("expect", []) if not re.search(s, text, re.M)]
    check("expected lines", not missing, "missing: " + "; ".join(missing) if missing else "all there")

    for name, c in sc.get("pictures", {}).items():
        import pictures  # (numpy: only where a scenario has pictures)
        other = os.path.join(a.out, c.get("against", ""), "run.json")
        if not os.path.exists(other) or json.load(open(other)).get("sha1") != info.get("sha1"):
            check(name, None, "the run it is compared with is not there, or is another binary's")
        else:
            check(name, *pictures.judge(a.out, c))

    base = json.load(open(a.baseline))["checks"] if a.baseline else {}
    worse = {"speed": -1, "memory peak": 1, "memory growth": 1}  # (the sign that is worse)
    for name, c in checks.items():
        if c["result"] == "FAIL" and name in sc.get("known", {}):
            c["result"], c["said"] = "KNOWN", c["said"] + "; known: " + sc["known"][name]
            b = base.get(name, {}).get("value")
            if b is not None and name in worse and (c["value"] - b) * worse[name] > lim["tolerance"][name]:
                c["result"], c["said"] = "FAIL", c["said"] + "; worse than the accepted run's %g" % b
    results = {c["result"] for c in checks.values()}
    verdict = "NOT RUN" if not started else "FAIL" if "FAIL" in results else "INCOMPLETE" if "NOT MEASURED" in results else "PASS"
    json.dump({"scenario": sc["name"], "verdict": verdict, "run": info, "checks": checks}, open(os.path.join(a.out, "result.json"), "w"), indent=1)
    print("smoke %s, %s %s at %s%s, engine %s%s" % (sc["name"], os.path.basename(info["binary"]), info.get("sha1"), info["commit"],
          " (changed)" if info.get("changed") else "", info.get("engine"), " (changed)" if info.get("engine_changed") else ""))
    if info.get("older_than_commit"):
        print("  NOTE: built %s, before the tree's commit %s was made: the binary may not hold it" % (info["built"], info["commit"]))
    if info.get("engine_override") is None:
        print("  NOTE: no CMakeCache.txt beside the binary: its engine is not known for sure")
    elif info["engine_override"]:
        print("  NOTE: built with RAC_ENGINE_DIR=%s, not the pinned engine: not the state of the branch" % info["engine_override"])
    for name, c in checks.items():
        print("  %-15s %-12s %s" % (name, c["result"], c["said"]))
    print("SMOKE: " + verdict)
    return {"PASS": 0, "FAIL": 1, "NOT RUN": 2, "INCOMPLETE": 3}[verdict]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("scenario")
    ap.add_argument("--game-dir", default=".")
    ap.add_argument("--out")
    ap.add_argument("--bin")
    ap.add_argument("--baseline")
    ap.add_argument("--judge")
    ap.add_argument("--lock-wait", type=int, default=3600)
    a = ap.parse_args()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))  # (so that the game is ended with the runner)
    sc = json.load(open(a.scenario))
    sc.setdefault("name", os.path.basename(a.scenario)[:-5])
    if a.judge:
        a.out = a.judge
    elif not a.out:
        ap.error("--out or --judge")
    else:
        run(sc, a)
    sys.exit(judge(sc, a))


if __name__ == "__main__":
    main()
