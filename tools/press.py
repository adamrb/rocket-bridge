#!/usr/bin/env python3
"""Press a display button through the bridge and check the board reacted.

Needs aioesphomeapi and PyYAML; the ESPHome container has both. From the
repo root:

  docker run --rm --network host -v "$PWD":/config -w /config \\
    --entrypoint python3 ghcr.io/esphome/esphome:2026.9.0 tools/press.py \\
    --host DEVICE_IP KEY PAGE [--claim PAGE] [--expect VP=VALUE ...] [--timeout S]

KEY and PAGE are as in docs/protocol.md (0x0001 2 = open brew settings
from the home page). --claim reports another page in the reply (eco 0x0009
on 4, standby 0x000A on 23). --expect waits for the board to write VALUE to
VP (e.g. 0x0085=5 for "switched to page 5", 0x1103=97) and exits 1 if it
doesn't within --timeout; the check reads the recorder's capture, so the
rocket-tap-recorder service must be running. The API key is
api_encryption_key from secrets.yaml. --host defaults to $ROCKET_HOST.
"""

import argparse
import asyncio
import functools
import os
import pathlib
import sys
import tempfile
import time

import yaml
from aioesphomeapi import APIClient

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import decode  # noqa: E402

SECRETS = ROOT / "secrets.yaml"


def api_key():
    key = (yaml.safe_load(SECRETS.read_text()) or {}).get("api_encryption_key")
    if not key:
        raise SystemExit("api_encryption_key not found in secrets.yaml")
    return str(key)


def capture():
    files = sorted(decode.CAPTURES.glob("*.log"))
    if not files:
        raise SystemExit("no capture files; is rocket-tap-recorder running?")
    return files[-1]


@functools.lru_cache(maxsize=4)
def capture_header(path):
    """Frame header from the capture's last greeting or #header line
    (read once per run: it doesn't change while a press is checked)."""
    found = None
    with open(path, errors="replace") as f:
        for line in f:
            if "dwin_tap hello" in line or "#header" in line:
                for part in line.split():
                    if part.startswith("header="):
                        try:
                            found = bytes.fromhex(part[len("header="):])
                        except ValueError:
                            pass
    return found if found and len(found) == 2 else None


def frames_since(path, offset):
    """Frames in what the recorder appended after byte `offset`, following
    it into later daily files (a press can span midnight)."""
    with open(path, "rb") as f:
        f.seek(offset)
        new = f.read()
    for later in sorted(decode.CAPTURES.glob("*.log")):
        if later.name > path.name:
            new += later.read_bytes()
    with tempfile.NamedTemporaryFile("wb", suffix=".log", delete=False) as t:
        t.write(new)
    try:
        # Bad-CRC frames are in the capture for diagnostics; never treat one
        # as evidence of what the board did. The suffix rarely contains the
        # greeting, so pass on the header the capture announced.
        return [e for e in decode.events([t.name], header=capture_header(path)) if e[0] == "frame" and e[3].crc_ok]
    finally:
        os.unlink(t.name)


def last_page(path):
    """Page the display reported in its latest key-poll reply."""
    size = path.stat().st_size
    for ev in reversed(frames_since(path, max(0, size - 20000))):
        _, _, label, f = ev
        if label == "d_minus" and f.kind == "read-data" and f.vp == 0x1000 and len(f.words) >= 2:
            return f.words[1]
    return None


def written(frames, vp):
    """Every value the board wrote to `vp` in these frames."""
    out = []
    for _, _, label, f in frames:
        if label == "d_plus" and f.kind == "write" and f.vp <= vp < f.vp + len(f.words):
            out.append(f.words[vp - f.vp])
    return out


def expectation(s):
    vp, val = s.split("=")
    return int(vp, 0), int(val, 0)


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default=os.environ.get("ROCKET_HOST"), help="device IP or name")
    ap.add_argument("key", type=lambda s: int(s, 0))
    ap.add_argument("page", type=lambda s: int(s, 0))
    ap.add_argument("--claim", type=lambda s: int(s, 0))
    ap.add_argument("--expect", type=expectation, action="append", default=[])
    ap.add_argument("--timeout", type=float, default=2.0)
    args = ap.parse_args()
    if not args.host:
        raise SystemExit("--host (or ROCKET_HOST) is required")

    path = capture()
    now_page = last_page(path)
    if now_page != args.page:
        raise SystemExit(f"display is on page {now_page}, not {args.page}; not pressing")
    offset = path.stat().st_size

    client = APIClient(args.host, 6053, None, noise_psk=api_key())
    await client.connect(login=True)
    try:
        _, services = await client.list_entities_services()
        name = "press_key" if args.claim is None else "press_key_as"
        svc = next((s for s in services if s.name == name), None)
        if svc is None:
            raise SystemExit(f"{name} action not found on the device")
        data = {"key": args.key, "page": args.page}
        if args.claim is None:
            data["count"] = 1
        else:
            data["claim"] = args.claim
        res = client.execute_service(svc, data)
        if asyncio.iscoroutine(res):  # async in newer aioesphomeapi
            await res
        await asyncio.sleep(0.3)  # let the request go out before disconnecting
    finally:
        await client.disconnect()
    claim = "" if args.claim is None else f" as page {args.claim}"
    print(f"pressed key=0x{args.key:04X} on page {args.page}{claim}")

    if not args.expect:
        return
    deadline = time.monotonic() + args.timeout
    while True:
        frames = frames_since(path, offset)
        missing = [(vp, val) for vp, val in args.expect if val not in written(frames, vp)]
        if not missing:
            print("  ok: " + ", ".join(f"0x{vp:04X}={val}" for vp, val in args.expect))
            return
        if time.monotonic() > deadline:
            for vp, val in missing:
                seen = written(frames, vp)
                print(f"  FAIL: board never wrote 0x{vp:04X}={val} (saw {seen[-5:] or 'nothing'})")
            raise SystemExit(1)
        await asyncio.sleep(0.2)


asyncio.run(main())
