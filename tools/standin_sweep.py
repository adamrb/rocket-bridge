#!/usr/bin/env python3
"""Map which reply delays the board accepts.

With the stand-in forced on (it answers although the display is there), places
every reply at a chosen delay after the end of the board's request and counts
the board's retries (#miss rows) at each delay, from the day's capture log.
Stops and hands back to the display if a step gets more than --stop misses.

Usage: standin_sweep.py HOST START_US END_US STEP_US [--secs 8] [--stop 12] [--log captures/DAY.log]
"""
import argparse
import datetime
import re
import subprocess
import sys
import time

IMAGE = "ghcr.io/esphome/esphome:2026.9.0"


def call(host, action, **kw):
    cmd = ["docker", "run", "--rm", "--network", "host", "-v", ".:/config", "-w", "/config", "--entrypoint",
           "python3", IMAGE, "tools/bridge_call.py", host, action] + [f"{k}={v}" for k, v in kw.items()]
    subprocess.run(cmd, check=True, capture_output=True)


def rows_since(log, pos):
    with open(log, errors="ignore") as f:
        f.seek(pos)
        data = f.read()
        return data.splitlines(), f.tell()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("host")
    ap.add_argument("start", type=int)
    ap.add_argument("end", type=int)
    ap.add_argument("step", type=int)
    ap.add_argument("--secs", type=float, default=8)
    ap.add_argument("--stop", type=int, default=12)
    ap.add_argument("--slack", type=int, default=300, help="a reply more than this late past its delay is dropped")
    ap.add_argument("--log", default=f"captures/{datetime.date.today()}.log")
    a = ap.parse_args()

    call(a.host, "timing_raw", seconds=0)
    call(a.host, "standin_window", min_us=a.start, max_us=a.start + a.slack)
    call(a.host, "standin_force", enable="true")
    time.sleep(3)
    try:
        for d in range(a.start, a.end + 1, a.step):
            call(a.host, "standin_window", min_us=d, max_us=d + a.slack)
            time.sleep(1.5)
            pos = open(a.log, "rb").seek(0, 2)
            call(a.host, "timing_raw", seconds=int(a.secs) + 1)
            time.sleep(a.secs + 1.5)
            rows, _ = rows_since(a.log, pos)
            n = {"poll": 0, "status": 0}
            retry = {"poll": 0, "status": 0}
            lats = []
            stuck = late = 0
            for r in rows:
                if "#board stuck" in r:
                    stuck += 1
                m = re.search(r"standin_late=(\d+)", r)
                if m:
                    late += int(m.group(1))
                m = re.search(r"#x (?!before).*?cls=(poll|status) (?:lat_us=([\d.-]+))?.*retry=(\d)", r)
                if not m:
                    continue
                n[m.group(1)] += 1
                retry[m.group(1)] += int(m.group(3))
                if m.group(2):
                    lats.append(float(m.group(2)))
            lats.sort()
            lat = f"{lats[0]:.0f}/{lats[len(lats) // 2]:.0f}/{lats[-1]:.0f}" if lats else "-"
            print(f"delay={d} lat_us={lat} poll={n['poll']} poll_retry={retry['poll']} status={n['status']} "
                  f"status_retry={retry['status']} late={late} stuck={stuck}", flush=True)
            if stuck or retry["poll"] + retry["status"] > a.stop:
                print("stopping: too many misses", flush=True)
                break
    finally:
        call(a.host, "standin_force", enable="false")
        call(a.host, "standin_window", min_us=0, max_us=400)


if __name__ == "__main__":
    sys.exit(main())
