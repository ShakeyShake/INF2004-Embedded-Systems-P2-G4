"""Request one Telegram text from the standalone XIAO diagnostic over USB."""

import argparse
import re
import time

import serial
from serial.tools.list_ports import comports


def run(port_name, timeout):
    matches = [
        port for port in comports()
        if port.vid == 0x303A and port.pid == 0x1001
        and (port_name is None or port.device.casefold() == port_name.casefold())
    ]
    if len(matches) != 1:
        print("Connect the XIAO by USB and specify its current COM port if needed.")
        return 2

    requested = False
    waiting_for_wifi = False
    deadline = time.monotonic() + timeout
    try:
        with serial.Serial(matches[0].device, 115200, timeout=0.25, write_timeout=2) as port:
            print(f"Waiting for standalone diagnostic on {port.port}.", flush=True)
            while time.monotonic() < deadline:
                line = port.readline().decode("utf-8", errors="replace").strip()
                if line == "TG_TEST WAITING_FOR_IPV4" and not waiting_for_wifi:
                    waiting_for_wifi = True
                    print("XIAO is waiting for a hotspot IP address.", flush=True)
                elif line == "TG_TEST READY" and not requested:
                    print("XIAO has an IP. Supplying current UTC for one text message.", flush=True)
                    requested = True
                    port.write(f"TEST {int(time.time())}\n".encode("ascii"))
                elif re.fullmatch(r"TG_TEST HTTP -?\d+ ERROR 0x[0-9a-fA-F]+", line):
                    print(line, flush=True)
                elif match := re.fullmatch(r"TG_TEST RESULT ([A-Z_]+)", line):
                    print(match[1], flush=True)
                    return 0 if requested and match[1] == "TELEGRAM_ACCEPTED" else 1
    except (OSError, serial.SerialException):
        print("The XIAO serial connection was unavailable or interrupted.")
    if requested:
        print("Delivery is unconfirmed. Check the configured chat before running another test.")
    else:
        print("No text request was issued. Check Wi-Fi and the flashed environment.")
    return 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", help="XIAO serial port, such as COM7")
    parser.add_argument("--timeout", type=float, default=65, help="Test window in seconds")
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    return run(args.port, args.timeout)


if __name__ == "__main__":
    raise SystemExit(main())
