#!/usr/bin/env python3
"""The smoke runner's judge on made-up runs (no game): each planted defect must fail its own check, and only that one."""
import json
import os
import subprocess
import sys
import tempfile

SMOKE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tools/smoke/smoke.py")


def verdict(known=None, base=None, ms=10.0, slow=0, growth=0.0, rss=1000.0, log="fine\n", code=0, frames=3000, others=0.1, games=()):
    with tempfile.TemporaryDirectory() as d:
        sc = {"frames": 3000, "play_from": 0, "sentinels": ["VUID-"], "expect": ["fine"], "known": known or {},
              "limits": {"frame_ms": 16.7, "frames_within": 99, "rss_mb": 3000, "growth_mb": 20, "others_cpu": 1.5,
                         "tolerance": {"speed": 3, "memory peak": 200, "memory growth": 30}}}
        json.dump(sc, open(d + "/sc.json", "w"))
        json.dump({"binary": "x", "commit": "x", "exit": code, "seconds": 1, "others_cpu": others, "other_games": list(games)}, open(d + "/run.json", "w"))
        with open(d + "/frames.csv", "w") as f:
            f.write("frame,period_ms,steps\n" + "".join("%d,%f,1\n" % (i, 30 if i < slow else ms) for i in range(frames)))
        with open(d + "/memory.csv", "w") as f:
            f.write("seconds,frame,rss_mb\n" + "".join("%d,%d,%f\n" % (i, i * 50, rss + growth * i * 50 / 1000) for i in range(60)))
        open(d + "/log", "w").write(log)
        cmd = [sys.executable, "-B", SMOKE, d + "/sc.json", "--judge", d]
        if base:
            json.dump({"checks": base}, open(d + "/base.json", "w"))
            cmd += ["--baseline", d + "/base.json"]
        rc = subprocess.run(cmd, capture_output=True, text=True).returncode
        r = json.load(open(d + "/result.json"))
        assert (rc == 0) == (r["verdict"] == "PASS"), (rc, r["verdict"])
        return r["verdict"], sorted(k for k, c in r["checks"].items() if c["result"] != "PASS")


CASES = [
    ("a good run", {}, ("PASS", [])),
    ("slow frames", {"slow": 60}, ("FAIL", ["speed"])),
    ("a leak", {"growth": 70}, ("FAIL", ["memory growth"])),
    ("too much memory", {"rss": 4000}, ("FAIL", ["memory peak"])),
    ("a warning line", {"log": "fine\nVUID-1\n"}, ("FAIL", ["log"])),
    ("a crash", {"code": 139, "frames": 1500}, ("FAIL", ["ran"])),
    ("nothing ran", {"code": 1, "frames": 0}, ("NOT RUN", ["ran", "speed"])),
    ("a busy PC", {"others": 4.0}, ("INCOMPLETE", ["speed"])),
    ("another game", {"games": ["rac3-native"]}, ("INCOMPLETE", ["speed"])),
    ("a known leak", {"growth": 70, "known": {"memory growth": "bug"}}, ("PASS", ["memory growth"])),
    ("a known leak, worse", {"growth": 170, "known": {"memory growth": "bug"}, "base": {"memory growth": {"value": 70}}}, ("FAIL", ["memory growth"])),
]
bad = 0
for name, given, want in CASES:
    got = verdict(**given)
    bad += got != want
    print("%-20s %s %s" % (name, "ok" if got == want else "WRONG", got))
sys.exit(1 if bad else 0)
