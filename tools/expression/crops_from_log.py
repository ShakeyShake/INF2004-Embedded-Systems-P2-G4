#!/usr/bin/env python3
"""CROP lines from a xiao log -> 96x96 grey pngs (raw, before equalize).

    python3 tools/expression/crops_from_log.py logs/xiao_expr3.log out_dir

each png is named <n>_<label>.png with the label from the EXPR line that
follows it. needs numpy + opencv (laptop only).
"""
import sys
from pathlib import Path

import cv2
import numpy as np


def main():
    log, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    pending = None
    n = 0
    for line in log.read_text(errors="replace").splitlines():
        if line.startswith("CROP "):
            parts = line.split()
            if len(parts) == 3 and len(parts[2]) == 96 * 96 * 2:
                pending = np.frombuffer(bytes.fromhex(parts[2]), np.uint8).reshape(96, 96)
        elif line.startswith("EXPR: face=1") and pending is not None:
            label = line.split("label=")[1].split()[0]
            cv2.imwrite(str(out / f"{n:04d}_{label}.png"), pending)
            n += 1
            pending = None
    print(f"{n} crops -> {out}")


if __name__ == "__main__":
    main()
