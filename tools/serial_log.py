#!/usr/bin/env python3
"""show and save everything the pico prints. ctrl-c to stop.
lines typed here go to the pico too (selftest menu: s3, stop, ...).

    python3 tools/serial_log.py logs/liv_check.log            # finds the pico
    python3 tools/serial_log.py logs/x.log /dev/cu.usbmodem1101

no pip packages.
"""
import glob
import os
import select
import sys
import termios
import time
from pathlib import Path


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1])
    ports = [sys.argv[2]] if len(sys.argv) > 2 else sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        sys.exit("no pico found - is the micro-usb cable plugged into the pico?")
    out.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(ports[0], os.O_RDWR | os.O_NOCTTY)
    attrs = termios.tcgetattr(fd)
    attrs[0] = attrs[1] = attrs[3] = 0
    attrs[2] |= termios.CREAD | termios.CLOCAL
    attrs[4] = attrs[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    print(f"logging {ports[0]} -> {out}   (ctrl-c to stop)\n")
    with open(out, "a") as f:
        try:
            while True:
                ready, _, _ = select.select([fd, sys.stdin], [], [], 0.05)
                if sys.stdin in ready:
                    typed = sys.stdin.readline()
                    if typed:
                        os.write(fd, typed.strip().encode() + b"\r")
                        f.write(f"> {typed.strip()}\n")
                if fd not in ready:
                    continue
                chunk = os.read(fd, 4096)
                if not chunk:
                    time.sleep(0.01)
                    continue
                text = chunk.decode(errors="replace").replace("\r", "")
                sys.stdout.write(text)
                sys.stdout.flush()
                f.write(text)
        except KeyboardInterrupt:
            print(f"\nstopped - saved to {out}")
        finally:
            os.close(fd)


if __name__ == "__main__":
    main()
