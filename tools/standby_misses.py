#!/usr/bin/env python3
"""Count the board's missed replies in capture logs, by display page.

A board that misses a reply sends the same request again 200 ms later. In
normal traffic two status writes (VP 1010) are ~220 ms apart with a key poll
between them, so two status writes 190-210 ms apart with nothing between are
a retry. A run of retries is counted once. (The firmware's "#board repeat"
rows miss the runs where a temperature changes between the sends.)

Usage: standby_misses.py [--since HH:MM[:SS]] captures/2026-12-05.log ...
Prints, per page: status writes, hours on that page, retry runs, and the
start time and length of each run. Page 1 is standby, 2 the home page.
"""

import argparse
import collections


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--since", default="", help="skip rows before this time of day (first file)")
    ap.add_argument("logs", nargs="+")
    args = ap.parse_args()

    status = collections.Counter()
    millis = collections.Counter()
    runs = collections.defaultdict(list)  # page -> [(time, sends, wired)]
    page = None
    wired = "?"
    last_kind = None
    last_status_ms = None
    last_ms = None
    run = None  # [time, sends, page, wired]
    for n, path in enumerate(args.logs):
        with open(path, errors="ignore") as f:
            for line in f:
                p = line.split()
                if len(p) < 4:
                    continue
                if n == 0 and args.since and p[0][11:11 + len(args.since)] < args.since:
                    continue
                if p[1] == "#stat":
                    for word in p:
                        if word.startswith("wired="):
                            wired = word[6:]
                    continue
                if p[1] == "d_minus" and p[3].startswith("5AA50C83100003") and len(p[3]) >= 22:
                    page = int(p[3][18:22], 16)
                    continue
                if p[1] != "d_plus":
                    continue
                try:
                    ms = int(p[2])
                except ValueError:
                    continue
                if last_ms is not None and 0 <= ms - last_ms < 2000:
                    millis[page] += ms - last_ms
                last_ms = ms
                if p[3].startswith("5AA5238210"):
                    status[page] += 1
                    if last_kind == "status" and 190 <= ms - last_status_ms <= 210:
                        if run is None:
                            run = [p[0][:23], 2, page, wired]
                        else:
                            run[1] += 1
                    elif run is not None:
                        runs[run[2]].append(tuple(run))
                        run = None
                    last_kind = "status"
                    last_status_ms = ms
                else:
                    if run is not None:
                        runs[run[2]].append(tuple(run))
                        run = None
                    last_kind = "other"
    if run is not None:
        runs[run[2]].append(tuple(run))

    for pg in sorted(status, key=lambda v: -1 if v is None else v):
        hours = millis[pg] / 3600000
        got = runs.get(pg, [])
        rate = f"{len(got) / hours:.2f}/h" if hours > 0.05 else "-"
        print(f"page {pg}: {status[pg]} status writes, {hours:.2f} h, {len(got)} retry runs ({rate})")
        for when, sends, _, w in got:
            print(f"    {when}  {sends} sends  wired={w}")


if __name__ == "__main__":
    main()
