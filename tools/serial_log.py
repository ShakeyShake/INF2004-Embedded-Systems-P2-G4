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


def find_port(fixed):
    if fixed:
        return fixed if os.path.exists(fixed) else None
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    return ports[0] if ports else None


def open_port(port):
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
    attrs = termios.tcgetattr(fd)
    attrs[0] = attrs[1] = attrs[3] = 0
    attrs[2] |= termios.CREAD | termios.CLOCAL
    attrs[4] = attrs[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    return fd


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1])
    fixed = sys.argv[2] if len(sys.argv) > 2 else None
    port = find_port(fixed)
    if not port:
        sys.exit("no pico found - is the micro-usb cable plugged into the pico?")
    out.parent.mkdir(parents=True, exist_ok=True)
    fd = open_port(port)
    print(f"logging {port} -> {out}   (ctrl-c to stop)\n")
    with open(out, "a") as f:
        try:
            while True:
                try:
                    ready, _, _ = select.select([fd, sys.stdin], [], [], 0.05)
                    if sys.stdin in ready:
                        typed = sys.stdin.readline()
                        if typed:
                            os.write(fd, typed.strip().encode() + b"\r")
                            f.write(f"> {typed.strip()}\n")
                    if fd not in ready:
                        continue
                    chunk = os.read(fd, 4096)
                except OSError:
                    # pico reset or unplugged - usb port vanishes, wait for it to come back
                    os.close(fd)
                    msg = "\n--- pico disconnected (reset or unplugged), waiting ---\n"
                    sys.stdout.write(msg)
                    f.write(msg)
                    f.flush()
                    while True:
                        time.sleep(0.5)
                        port = find_port(fixed)
                        if port:
                            try:
                                fd = open_port(port)
                                break
                            except OSError:
                                continue
                    msg = f"--- reconnected {port} ---\n"
                    sys.stdout.write(msg)
                    f.write(msg)
                    continue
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
            try:
                os.close(fd)
            except OSError:
                pass


if __name__ == "__main__":
    main()
