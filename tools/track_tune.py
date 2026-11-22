#!/usr/bin/env python3
"""tracking sensitivity tuner - pairs with the lockina_track_tune firmware.

    python3 tools/track_tune.py capture /dev/cu.usbmodem1101 logs/record1.log
    python3 tools/track_tune.py score   logs/record1.log            # current settings
    python3 tools/track_tune.py sweep   logs/record1.log [more.log]  # try ~3000 settings
    python3 tools/track_tune.py live    logs/live1.log              # score a live run
    python3 tools/track_tune.py synth   logs/fake.log               # fake recording, pipeline check

needs a host C compiler (cc). no pip packages.
"""
import itertools
import os
import platform
import random
import re
import subprocess
import sys
import termios
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# per-platform name - a binary built on another os in a shared folder won't run here
BIN = ROOT / "build-host" / f"track_replay-{platform.system()}-{platform.machine()}"

# step name -> what good tracking looks like there
HOLD = {"still", "typing", "fidget", "small_shift"}      # any move is a false move
FOLLOW = {"shift_left", "shift_right", "back_centre", "return"}
TOL_DEG = 4.0          # final heading this close to the person = on target
HOLD_TOL_DEG = 10.0    # radar wobbles +-10 deg on a seated person - inside this, don't move
FALSE_MOVE = 10.0      # one false move costs as much as 10 s of lag
MISS = 15.0            # never followed a real shift

# what to do in each step, mirrors steps[] in pico/apps/track_tune/main.c.
# printed by capture so the terminal works as the instruction screen too
STEP_TEXT = {
    "still": ("SIT STILL", "Sit centred. Read or look at the desk.", 20),
    "typing": ("TYPE", "Type or write normally.", 20),
    "fidget": ("FIDGET", "Lean back, stretch, look around. Stay seated.", 20),
    "small_shift": ("SMALL SHIFT", "Shift your chair ~10 cm to YOUR left. Stay there.", 15),
    "shift_left": ("SHIFT LEFT", "Move your chair ~30 cm to YOUR left. Sit still.", 15),
    "shift_right": ("SHIFT RIGHT", "Move ~30 cm to YOUR right of centre. Sit still.", 20),
    "back_centre": ("BACK TO CENTRE", "Move back to the centre. Sit still.", 15),
    "walk_away": ("STEP AWAY", "Step sideways out of view. No need to leave.", 10),
    "return": ("COME BACK", "Come back and sit centred.", 15),
}
STEP_ORDER = list(STEP_TEXT)

GRID = {
    # radar on the head (2026-11-13 onwards): arming + settle decide most of it
    "deadband": [150],            # only used when deadband_mm is 0
    "deadband_mm": [60, 90, 130],
    "deadband_min": [50],
    "confirm": [2, 3],
    "period": [400, 700],
    "gate": [0, 100],
    "follow": [0, 30],
    "arm": [0, 2000, 4000, 6000],
    "settle": [400, 700, 1000],
    "min_mm": [250, 350, 500],
}
# fast + spread both lost every sweep on real logs - kept off. live=0 so a live log
# replays as raw data (head motion simulated) instead of its recorded decisions
FIXED = {"lock": 1500, "follow_ms": 3000, "fast": 0, "spread": 0, "live": 0}


def build():
    srcs = [ROOT / "tools/track_replay.c", ROOT / "pico/apps/base_demo/tracker.c"]
    if BIN.exists() and all(BIN.stat().st_mtime > s.stat().st_mtime for s in srcs):
        return
    BIN.parent.mkdir(exist_ok=True)
    cc = os.environ.get("CC", "cc")
    subprocess.run([cc, "-std=c99", "-O2", "-Wall", "-I", str(ROOT / "pico/apps/base_demo"),
                    "-I", str(ROOT / "pico/components/mmwave/include"),
                    *map(str, srcs), "-o", str(BIN), "-lm"], check=True)


def check_log(log):
    text = Path(log).read_text()
    if "\nR " not in text:
        reason = "aborted" if "aborted" in text else "never got a radar reading"
        sys.exit(f"{log}: no radar data in this log ({reason}). record it again - "
                 "the tuner screen's bottom line must be green (radar ... fps) before you press A")


def replay(log, **params):
    args = [str(BIN), str(log)] + [f"{k}={v}" for k, v in params.items()]
    out = subprocess.run(args, check=True, capture_output=True, text=True).stdout
    segs = []
    for line in out.splitlines():
        p = line.split()
        if p and p[0] == "SEG":
            segs.append(dict(name=p[2], moves=int(p[3]), first_ms=int(p[4]),
                             final=int(p[5]) / 10, truth=int(p[6]) / 10, n=int(p[7]),
                             start=int(p[8]) / 10))
    return segs


def score(segs):
    total, rows = 0.0, []
    for s in segs:
        err = abs(s["final"] - s["truth"]) if s["n"] else 0.0
        if s["name"] in HOLD:
            # if the person wasn't where the head pointed when the step began, one move
            # to reach them is correct - only the extras are false
            needed = 1 if s["n"] and abs(s["truth"] - s["start"]) > HOLD_TOL_DEG else 0
            false = max(0, s["moves"] - needed)
            pen = FALSE_MOVE * false + (2 * max(0.0, err - HOLD_TOL_DEG) if needed else 0.0)
            verdict = "ok" if false == 0 else f"{false} false move(s)"
            if needed:
                verdict += f" (1 move needed, off by {err:.1f} deg)"
        elif s["name"] in FOLLOW and s["n"]:
            lag = s["first_ms"] / 1000 if s["first_ms"] >= 0 else None
            needed = abs(s["truth"]) > TOL_DEG or s["name"] in ("shift_left", "shift_right")
            if lag is None and needed and err > TOL_DEG:
                pen, verdict = MISS + err, "never followed"
            else:
                # more than 2 moves to get there = visible stepping, the head looks nervous
                pen = 2 * max(0.0, err - TOL_DEG) + (lag or 0.0) + max(0, s["moves"] - 2)
                verdict = f"lag {lag:.1f}s" if lag is not None else "no move needed"
                verdict += f", off by {err:.1f} deg"
        else:
            pen, verdict = 0.0, "-"
        total += pen
        rows.append((s["name"], s["moves"], s["truth"], s["final"], pen, verdict))
    return total, rows


def print_rows(rows):
    print(f"  {'step':12s} {'moves':>5s} {'person':>7s} {'head':>6s} {'cost':>6s}  verdict")
    for name, moves, truth, final, pen, verdict in rows:
        print(f"  {name:12s} {moves:5d} {truth:6.1f}° {final:5.1f}° {pen:6.1f}  {verdict}")


def cmd_score(logs, live=False, **params):
    build()
    for log in logs:
        check_log(log)
    grand = 0.0
    for log in logs:
        total, rows = score(replay(log, live=int(live), **params))
        grand += total
        print(f"{log}: cost {total:.1f} (lower is better)")
        print_rows(rows)
    return grand


def cmd_sweep(logs):
    build()
    for log in logs:
        check_log(log)
    base = sum(score(replay(l, live=0))[0] for l in logs)
    keys = list(GRID)
    results = []
    combos = list(itertools.product(*GRID.values()))
    t0 = time.time()
    for i, values in enumerate(combos):
        params = dict(zip(keys, values))
        results.append((sum(score(replay(l, **FIXED, **params))[0] for l in logs), params))
        if i % 300 == 0:
            print(f"  {i}/{len(combos)} ...", file=sys.stderr)
    results.sort(key=lambda r: r[0])
    print(f"\n{len(combos)} settings in {time.time() - t0:.0f} s. current settings cost {base:.1f}\n")
    print(f"  {'cost':>6s}  " + "  ".join(f"{k:>8s}" for k in keys))
    for cost, p in results[:10]:
        print(f"  {cost:6.1f}  " + "  ".join(f"{p[k]:8d}" for k in keys))
    best = results[0][1]
    # ties are common - among the top costs prefer the calmest settings (bigger deadband, more confirm)
    near = [p for c, p in results if c <= results[0][0] + 0.5]
    best = max(near, key=lambda p: (p["confirm"], p["deadband_mm"], p["deadband"]))
    print("\nsuggested lockina_config.h:")
    print(f"  #define TRACK_DEADBAND_DDEG      {best['deadband']}")
    print(f"  #define TRACK_CONFIRM_WINDOWS    {best['confirm']}U")
    print(f"  #define TRACK_PERIOD_MS          {best['period']}U")
    print(f"  #define TRACK_MOTION_ARM_MS      {best['arm']}U")
    print(f"  #define SETTLE_MS                {best['settle']}U")
    print(f"  #define MIN_RANGE_MM             {best['min_mm']}")
    print(f"  #define TRACK_DEADBAND_MM        {best['deadband_mm']}")
    print(f"  #define TRACK_DEADBAND_MIN_DDEG  {best['deadband_min']}")
    print(f"  #define TRACK_GATE_DDEG          {best['gate']}")
    print(f"  #define TRACK_FOLLOW_UP_DDEG     {best['follow']}")
    print("\nbreakdown for the suggestion:")
    for log in logs:
        print_rows(score(replay(log, **FIXED, **best))[1])


def cmd_capture(port, out):
    """raw serial read, no pyserial - stops at the E line"""
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(port, os.O_RDONLY | os.O_NOCTTY)
    attrs = termios.tcgetattr(fd)
    attrs[0] = attrs[1] = attrs[3] = 0                   # raw: no echo, no line editing
    attrs[2] |= termios.CREAD | termios.CLOCAL
    attrs[4] = attrs[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    print(f"logging {port} -> {out}. press A (record) or B (live) on the robot. ctrl-c to stop")
    buf = b""
    steps = 0
    readings = 0
    step_name, step_end, last_left = None, 0.0, None
    with open(out, "w") as f:
        try:
            while True:
                chunk = os.read(fd, 4096)
                now = time.monotonic()
                # live countdown on one line - the radar sends ~11 lines/s so this ticks
                if step_name and now < step_end:
                    left = int(step_end - now) + 1
                    if left != last_left:
                        last_left = left
                        idx = STEP_ORDER.index(step_name) if step_name in STEP_ORDER else -1
                        tail = ""
                        if left <= 5 and 0 <= idx < len(STEP_ORDER) - 1:
                            tail = f"   next: {STEP_TEXT[STEP_ORDER[idx + 1]][1]}"
                        print(f"\r    {left:2d} s left{tail}\033[K", end="", flush=True)
                if not chunk:
                    time.sleep(0.01)
                    continue
                buf += chunk
                *lines, buf = buf.split(b"\n")
                for raw in lines:
                    line = raw.decode(errors="replace").rstrip("\r")
                    f.write(line + "\n")
                    if line.startswith("R "):
                        readings += 1
                    elif line.startswith("S "):
                        if steps and readings == 0:
                            print("\n    WARNING: no radar readings in that step - is the radar plugged in?")
                        steps += 1
                        readings = 0
                        step_name = line.split()[-1]
                        title, what, secs = STEP_TEXT.get(step_name, (step_name, "", 0))
                        step_end, last_left = now + secs, None
                        print(f"\n\n  STEP {steps}/9  {title}\n  >>> {what}")
                    elif line.startswith("X "):
                        print("\n  robot says:", line[2:])
                    elif line.startswith("C "):
                        mode = "live" if "mode=live" in line else "record"
                        print(f"\n  run started ({mode}). get ready - step 1 starts in 5 s:")
                        print(f"  >>> {STEP_TEXT['still'][1]}")
                    elif line.startswith("E "):
                        step_name = None
                        if "no_radar" in line:
                            print("\n  run stopped: the radar stopped sending data. check its cable, then start again")
                        elif "aborted" in line:
                            print("\n  run aborted (A pressed). start again with A, or ctrl-c to quit")
                            steps = 0
                            continue
                        else:
                            print("\n\n  run finished - log saved to", out)
                        return
        except KeyboardInterrupt:
            print("\nstopped")
        finally:
            os.close(fd)


def cmd_synth(out):
    """fake user: noisy seated bearings, arm flicks, a second person, the 9 steps"""
    rnd = random.Random(1)
    plan = [("still", 40, 0, 0.6), ("typing", 40, 0, 1.2), ("fidget", 40, 0, 4.0),
            ("small_shift", 25, -6, 0.8), ("shift_left", 25, -20, 0.8),
            ("shift_right", 30, 18, 0.8), ("back_centre", 25, 0, 0.8),
            ("walk_away", 20, None, 0), ("return", 25, 0, 0.8)]
    lines = ["C mode=record deadband=100 confirm=2 period=500 min_samples=4 settle=250 "
             "fast=0 spread=0 gate=0 lock=0 sign=1 offset=0 limit=300 min_mm=300 "
             "max_mm=2500 speed_min=5 return=10000 return_on=1 deg_s=90 on_head=0"]
    t, prev = 1000, 0.0
    import math
    for idx, (name, secs, deg, jitter) in enumerate(plan):
        lines.append(f"S {t} {idx} {name}")
        end = t + secs * 1000
        while t < end:
            frac = min(1.0, (t - (end - secs * 1000)) / 3000)   # 3 s to physically move
            tgt = []
            if deg is not None:
                d = prev + (deg - prev) * frac + rnd.gauss(0, jitter)
                if name == "fidget" and rnd.random() < 0.15:
                    d += rnd.choice([-15, 15])                   # leaning / arm out
                y = 700 + rnd.randint(-30, 30)
                x = int(y * math.tan(math.radians(d)))
                moving_now = frac < 1.0 and deg != prev
                tgt.append((x, y, 30 if moving_now else rnd.choice([0, 0, 0, 12]), 1))
            if rnd.random() < 0.1:                                # someone walking behind
                tgt.append((rnd.randint(-900, 900), 2000, 60, 1))
            tgt += [(0, 0, 0, 0)] * (3 - len(tgt))
            fields = " ".join(f"{x} {y} {v} {p}" for x, y, v, p in tgt[:3])
            lines.append(f"R {t} {fields} 0")
            t += 90
        if deg is not None:
            prev = deg
    lines.append(f"E {t}")
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    Path(out).write_text("\n".join(lines) + "\n")
    print(f"wrote {out} ({len(lines)} lines)")


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    cmd, args = sys.argv[1], sys.argv[2:]
    if cmd == "capture":
        cmd_capture(args[0], args[1])
    elif cmd == "score":
        logs = [a for a in args if "=" not in a]
        params = dict(a.split("=") for a in args if "=" in a)
        cmd_score(logs, **{k: int(v) for k, v in params.items()})
    elif cmd == "sweep":
        cmd_sweep(args)
    elif cmd == "live":
        cmd_score(args, live=True)
    elif cmd == "synth":
        cmd_synth(args[0])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
