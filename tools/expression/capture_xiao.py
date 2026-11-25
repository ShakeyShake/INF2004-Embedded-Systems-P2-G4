#!/usr/bin/env python3
"""record xiao face crops for retraining, one expression per run. laptop only.

the xiao must run a build with EXPR_DUMP_CROPS 1 (xiao/src/expression.c):
every face frame then prints a CROP line (96x96 raw grey, hex) and an EXPR
line. this saves both to logs/xiao_<label>_<session>.log, the file name
train_xiao.py reads the label from.

    python tools/expression/capture_xiao.py COM5 happy demo1
    python tools/expression/capture_xiao.py COM5 neutral demo1 --target 80

stops at --target crops or on Ctrl+C. running again with the same label and
session appends. needs: pip install pyserial
"""
import argparse
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent.parent
LABELS = ("happy", "neutral", "upset")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("port", help="the XIAO's serial port, e.g. COM5")
    ap.add_argument("label", choices=LABELS)
    ap.add_argument("session", help="short name for this place/lighting, e.g. demo1")
    ap.add_argument("--target", type=int, default=60, help="crops to record (default 60)")
    ap.add_argument("--baud", type=int, default=115200)
    args = ap.parse_args()

    out = ROOT / "logs" / f"xiao_{args.label}_{args.session}.log"
    out.parent.mkdir(parents=True, exist_ok=True)
    before = 0
    if out.exists():
        before = sum(1 for line in out.read_text(errors="replace").splitlines()
                     if line.startswith("CROP "))

    port = serial.Serial()
    port.port, port.baudrate, port.timeout = args.port, args.baud, 0.5
    # the xiao's usb serial resets on dtr/rts changes - keep both low
    port.dtr = False
    port.rts = False
    port.open()

    if before >= args.target:
        print(f"{out} already has {before} crops (target {args.target}) - nothing to do")
        return
    print(f"recording {args.label.upper()} -> {out}  ({before} already there)")
    print("hold the expression, move a little: distance, head turn, tilt. Ctrl+C stops.")
    crops, last_label, buf = 0, "-", b""
    started = time.monotonic()
    try:
        with out.open("a", encoding="utf-8", errors="replace") as f:
            # --target is the total for this label and session, so a stopped
            # run can be resumed and still ends at the same count
            while before + crops < args.target:
                buf += port.read(4096)
                *lines, buf = buf.split(b"\n")
                for raw in lines:
                    line = raw.decode("utf-8", "replace").rstrip("\r")
                    if line.startswith("CROP "):
                        crops += 1
                        f.write(line + "\n")
                    elif line.startswith("EXPR: face="):
                        f.write(line + "\n")
                        if "label=" in line:
                            last_label = line.split("label=")[1].split()[0]
                f.flush()
                sys.stdout.write(f"\r  {before + crops:3d} / {args.target} crops   model now says: {last_label:8s}"
                                 f"   {time.monotonic() - started:5.0f} s ")
                sys.stdout.flush()
                if crops == 0 and time.monotonic() - started > 15:
                    sys.stdout.write("\n  no CROP lines yet: is EXPR_DUMP_CROPS 1 flashed and a face in view?\n")
                    started = time.monotonic()
    except KeyboardInterrupt:
        pass
    finally:
        port.close()
    print(f"\nsaved {crops} new crops ({before + crops} total) to {out}")


if __name__ == "__main__":
    main()
