"""Serial bridge for the LOCKINA self-test console.

Logs everything the board prints (with PC timestamps) to a file and to
stdout, and sends each new line appended to a command file. This lets a
script or a second terminal drive the menu while the log keeps running:

    python tools/serial_bridge.py --port COM12 --log logs/selftest.log
    echo s6 >> logs/selftest.cmd        (from another terminal)

If the port disappears (USB unplugged, brown-out, reboot) it logs
"BRIDGE: port lost" and reopens it when it comes back.
Stop with Ctrl+C, after --seconds, or by creating the --stop-file.
"""
import argparse
from pathlib import Path
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / ".tools"))
import serial  # noqa: E402


def stamp():
    return time.strftime("%H:%M:%S")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("--port", required=True)
    parser.add_argument("--log", required=True, help="output log file")
    parser.add_argument("--cmd-file", help="file whose new lines are sent "
                        "(default: the log path with .cmd)")
    parser.add_argument("--stop-file", help="stop when this file exists "
                        "(default: the log path with .stop)")
    parser.add_argument("--seconds", type=float, default=0,
                        help="stop after this long; 0 = no limit")
    args = parser.parse_args()

    log_path = Path(args.log)
    log_path.parent.mkdir(parents=True, exist_ok=True)
    cmd_path = Path(args.cmd_file) if args.cmd_file else log_path.with_suffix(".cmd")
    stop_path = Path(args.stop_file) if args.stop_file else log_path.with_suffix(".stop")
    cmd_path.touch()
    stop_path.unlink(missing_ok=True)
    cmd_offset = cmd_path.stat().st_size  # only lines added from now on

    deadline = time.monotonic() + args.seconds if args.seconds else None
    port = None
    pending = b""
    with open(log_path, "a", encoding="utf-8", buffering=1) as log:
        def emit(text):
            line = f"{stamp()} {text}"
            log.write(line + "\n")
            print(line, flush=True)

        emit(f"BRIDGE: start port={args.port} commands={cmd_path}")
        try:
            while deadline is None or time.monotonic() < deadline:
                if stop_path.exists():
                    emit("BRIDGE: stop file found")
                    break
                if port is None:
                    try:
                        port = serial.Serial(args.port, 115200, timeout=0.05,
                                             write_timeout=2)
                        emit("BRIDGE: port open")
                    except serial.SerialException:
                        time.sleep(0.5)
                        continue
                try:
                    data = port.read(port.in_waiting or 1)
                    if data:
                        pending += data
                        while b"\n" in pending:
                            raw, pending = pending.split(b"\n", 1)
                            emit(raw.decode("utf-8", errors="replace").rstrip("\r"))
                    size = cmd_path.stat().st_size
                    if size > cmd_offset:
                        with open(cmd_path, "rb") as cmds:
                            cmds.seek(cmd_offset)
                            new = cmds.read()
                        cmd_offset = size
                        for cmd in new.decode("utf-8", errors="replace").splitlines():
                            cmd = cmd.strip()
                            if cmd:
                                emit(f">>> {cmd}")
                                port.write(cmd.encode("ascii", errors="replace") + b"\r\n")
                except (serial.SerialException, OSError) as exc:
                    emit(f"BRIDGE: port lost ({exc.__class__.__name__})")
                    try:
                        port.close()
                    except Exception:
                        pass
                    port = None
        except KeyboardInterrupt:
            emit("BRIDGE: stopped by Ctrl+C")
        finally:
            if port is not None:
                port.close()
            emit("BRIDGE: end")


if __name__ == "__main__":
    main()
