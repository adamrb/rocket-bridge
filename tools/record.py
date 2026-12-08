#!/usr/bin/env python3
"""Record the dwin_tap stream to daily capture files, forever.

Each line from the device ("<label> <millis> <hex>") is written with the
host's wall-clock time in front:  <iso time> <label> <millis> <hex>
Files go to captures/YYYY-MM-DD.log. Reconnects on its own.

  record.py [--host rocket-bridge.local] [--port 6638] [--live] [--header C6A5]

--live also prints each decoded frame as it arrives, using the header the
device announces in its greeting unless --header forces one.
"""

from __future__ import annotations

import argparse
import datetime as dt
import pathlib
import socket
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from dwin import DEFAULT_HEADER, Framer, parse_header  # noqa: E402

CAPTURES = pathlib.Path(__file__).resolve().parent.parent / "captures"


def run(host: str, port: int, live: bool, header: bytes | None = None) -> None:
    CAPTURES.mkdir(exist_ok=True)
    framers: dict[str, Framer] = {}
    current = header or DEFAULT_HEADER
    device_header: bytes | None = None  # as announced by the device
    last_path = None
    while True:
        try:
            with socket.create_connection((host, port), timeout=15) as s:
                # The device sends "#tick" every 30 s even when the machine is
                # off, so 70 s of nothing means the link is dead (e.g. the
                # device rebooted for an OTA and forgot this connection).
                s.settimeout(70)
                # A device that restarts without closing the connection (a
                # power glitch) would otherwise go unnoticed for those 70 s
                # and the rows of its new boot would be lost. Keepalive
                # probes find it within about 8 s.
                s.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
                if hasattr(socket, "TCP_KEEPIDLE"):
                    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPIDLE, 2)
                    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPINTVL, 2)
                    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPCNT, 3)
                print(f"connected to {host}:{port}", flush=True)
                stream = s.makefile("r", encoding="ascii", errors="replace")
                for line in stream:
                    if not line.endswith("\n"):
                        # Connection dropped mid-row; a partial row would
                        # corrupt the capture format, so drop it.
                        break
                    if line.startswith("#tick"):
                        continue
                    now = dt.datetime.now().astimezone()
                    path = CAPTURES / f"{now:%Y-%m-%d}.log"
                    stamp = now.isoformat(timespec="milliseconds")
                    with path.open("a") as f:
                        # The greeting carries its own header; anything else
                        # (data, #inject markers) needs it repeated.
                        if path != last_path and device_header and not line.startswith("# dwin_tap hello"):
                            # New day mid-connection: repeat the header so
                            # this file decodes on its own.
                            f.write(f"{stamp} #header header={device_header.hex().upper()}\n")
                        f.write(f"{stamp} {line}")
                    last_path = path
                    if line.startswith("# dwin_tap hello"):
                        # New connection greeting: follow the device's header
                        # unless one was forced, and restart framing.
                        device_header = parse_header(line) or device_header
                        if device_header and not header:
                            current = device_header
                        framers.clear()
                    elif live:
                        parts = line.split()
                        try:
                            label, _, hexdata = parts
                            data = bytes.fromhex(hexdata)
                        except ValueError:
                            continue
                        fr = framers.setdefault(label, Framer(current))
                        for frame in fr.feed(data):
                            print(f"{now:%H:%M:%S.%f}"[:-3], f"{label:<8}", frame.describe(), flush=True)
        except socket.timeout:
            # Dead link (no ticks): reconnect straight away, no backoff, so
            # nothing the machine says in the meantime is missed.
            print(f"no data or ticks from {host}:{port} for 70 s, reconnecting", flush=True)
            continue
        except OSError as e:
            print(f"connection to {host}:{port} failed: {e}", flush=True)
        else:
            # The device closed the connection (reboot, OTA, newer client).
            print(f"{host}:{port} closed the connection", flush=True)
        time.sleep(2)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="rocket-bridge.local")
    ap.add_argument("--port", type=int, default=6638)
    ap.add_argument("--live", action="store_true")
    ap.add_argument("--header", type=bytes.fromhex, help="force the frame header for --live, e.g. C6A5")
    args = ap.parse_args()
    run(args.host, args.port, args.live, args.header)


if __name__ == "__main__":
    main()
