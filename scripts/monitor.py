"""Read the USB test console. Requires pyserial (or project-local .tools)."""
import argparse
from pathlib import Path
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / ".tools"))
import serial
from serial.tools import list_ports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", help="COM port; auto-selects a single Pico")
    parser.add_argument("--seconds", type=float, default=0,
                        help="Stop after this many seconds; 0 waits for Ctrl+C")
    parser.add_argument("--command", choices=["h", "s", "d", "w", "r", "o"],
                        default="h")
    args = parser.parse_args()
    if args.seconds < 0:
        parser.error("--seconds must be nonnegative")
    port = args.port
    if not port:
        ports = [p.device for p in list_ports.comports() if p.vid == 0x2E8A]
        if len(ports) != 1:
            parser.error("Specify --port; detected Pico ports: " + repr(ports))
        port = ports[0]
    print(f"Opening {port} at 115200 baud. Ctrl+C stops monitoring.", flush=True)
    try:
        with serial.Serial(port, 115200, timeout=0.2, write_timeout=2) as console:
            time.sleep(0.5)
            console.write(args.command.encode("ascii"))
            deadline = time.monotonic() + args.seconds if args.seconds else None
            while deadline is None or time.monotonic() < deadline:
                text = console.read(console.in_waiting or 1)
                if text:
                    print(text.decode("utf-8", errors="replace"), end="", flush=True)
    except KeyboardInterrupt:
        print("\nMonitor stopped.")
    except serial.SerialException as exc:
        parser.exit(1, f"Serial connection failed: {exc}\n"
                    "Close other serial monitors and check the USB cable/port.\n")


if __name__ == "__main__":
    main()
