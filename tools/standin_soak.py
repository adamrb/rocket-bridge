#!/usr/bin/env python3
"""Let the stand-in answer the board for hours, in standby, and count what the board misses.

The display stays connected but is ignored (forced stand-in). Every reply goes
out between MIN_US and MAX_US after the end of the request (0 and 400 are the
normal values; MIN_US > 0 places the replies at that delay). The run ends, and
the display gets the line back, when the time is up, the machine leaves standby
(page other than 1), a key is pressed on the display, or the board gets stuck.

Usage: standin_soak.py HOST MIN_US MAX_US HOURS [--log captures/DAY.log]
Prints one line per 10 minutes and a summary: exchanges, replies held back for
being late, the board's retries, and the delay of each reply the board missed.
"""
import argparse
import datetime
import re
import sys
import time

from standin_sweep import call


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("host")
    ap.add_argument("min_us", type=int)
    ap.add_argument("max_us", type=int)
    ap.add_argument("hours", type=float)
    ap.add_argument("--log", default="")
    ap.add_argument("--wait-standby", type=float, default=0,
                    help="first wait up to this many minutes for the machine to have been in standby for 5 minutes")
    a = ap.parse_args()

    def log_path():
        return a.log or f"captures/{datetime.date.today()}.log"

    if a.wait_standby:
        deadline = time.time() + a.wait_standby * 60
        since = None
        while True:
            page = None
            for r in open(log_path(), errors="ignore").readlines()[-400:]:
                m = re.search(r"#timing cls=\w+ src=\w page=(-?\d+)", r)
                if m:
                    page = m.group(1)
            since = (since or time.time()) if page == "1" else None
            if since and time.time() - since >= 300:
                break
            if time.time() > deadline:
                print("the machine did not go to standby in time")
                return 1
            time.sleep(20)
    call(a.host, "standin_window", min_us=a.min_us, max_us=a.max_us)
    call(a.host, "standin_force", enable="true")
    path = log_path()
    pos = open(path, "rb").seek(0, 2)
    start = time.time()
    n = {"poll": 0, "status": 0}
    late = misses = 0
    missed = []       # (time, class, delay of the reply the board did not take, or None if none was sent)
    before = []
    why = "time up"
    next_print = start + 600
    try:
        while time.time() - start < a.hours * 3600:
            time.sleep(10)
            if log_path() != path:  # midnight
                path, pos = log_path(), 0
            with open(path, errors="ignore") as f:
                f.seek(pos)
                rows = f.read().splitlines()
                pos = f.tell()
            stop = False
            for r in rows:
                if time.time() - start < 15:
                    continue  # the switch itself costs a retry or two
                m = re.search(r"#timing cls=(poll|status) src=(\w) page=(-?\d+) mixed=\d n=(\d+)", r)
                if m:
                    if m.group(2) == "s":
                        n[m.group(1)] += int(m.group(4))
                    if m.group(3) != "1":
                        why, stop = f"page {m.group(3)}", True
                m = re.search(r"standin_late=(\d+) forced=(\d)", r)
                if m:
                    late += int(m.group(1))
                    if m.group(2) == "0":
                        why, stop = "force ended on the device", True
                # A retry (the first "#x after" row, retry=1, at time M): the
                # exchange the board missed is the one 200 ms before it, among
                # the "#x before" rows. None there: the bridge sent no reply
                # (held back as late).
                m = re.search(r"#x before ms=(\d+) cls=(\w+) (?:lat_us=([\d.-]+))?", r)
                if m:
                    before.append((int(m.group(1)), m.group(2), m.group(3)))
                    del before[:-40]
                if "#miss" in r:
                    misses += 1
                m = re.search(r"#x after ms=(\d+) cls=(\w+) .*retry=1", r)
                if m:
                    at, cls = int(m.group(1)), m.group(2)
                    hit = [b for b in before if b[1] == cls and 190 <= at - b[0] <= 210]
                    missed.append((r.split()[0][11:19], cls, hit[-1][2] if hit else None))
                    before.append((at, cls, re.search(r"lat_us=([\d.-]+)", r).group(1) if "lat_us=" in r else None))
                if "#board stuck" in r:
                    why, stop = "BOARD STUCK", True
                if "force_standin=0 (key" in r:
                    why, stop = "key on the display", True
            if time.time() > next_print:
                next_print += 600
                print(f"{time.strftime('%H:%M')} poll={n['poll']} status={n['status']} late={late} misses={misses}",
                      flush=True)
            if stop:
                break
    finally:
        call(a.host, "standin_force", enable="false")
        call(a.host, "standin_window", min_us=0, max_us=400)
    hours = (time.time() - start) / 3600
    print(f"ended: {why} after {hours:.2f} h; window {a.min_us}-{a.max_us} us; poll={n['poll']} status={n['status']} "
          f"held back late={late} board retries={misses}")
    real = [m for m in missed if m[2]]
    print(f"retries after a reply the bridge held back or could not measure: {len(missed) - len(real)}; "
          f"after a reply that was on the wire: {len(real)}")
    for when, cls, lat in real:
        print(f"  {when} missed {cls} reply at {lat} us")

if __name__ == "__main__":
    sys.exit(main())
