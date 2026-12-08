#!/usr/bin/env python3
"""Decode dwin_tap captures.

  decode.py [FILES...] [--since HH:MM] [--until HH:MM] [--header 5AA5] MODE

Modes:
  --summary   per line: bytes, good/bad frames, commands, likely direction
  --vps       table of every VP address seen: count, distinct values, last value
  --changes   timeline of VP value changes only (the phase-2 mapping view)
  --frames    every frame
  --mark TEXT append a marker line to today's capture ("set brew 93", ...)

Default FILES = today's capture. Default mode = --summary. The frame header
comes from the device greeting in the capture; --header overrides it.
"""

from __future__ import annotations

import argparse
import collections
import datetime as dt
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from dwin import DEFAULT_HEADER, SYSTEM_VPS, Framer, parse_header  # noqa: E402

CAPTURES = pathlib.Path(__file__).resolve().parent.parent / "captures"


def events(paths, since=None, until=None, header=None):
    """Yield ('frame', time, label, frame), ('mark', time, text) and, at the
    end, ('skipped', label, bytes) in capture order."""
    framers: dict[str, Framer] = {}
    last_seen: dict[str, dt.datetime] = {}
    current = header or DEFAULT_HEADER
    skipped = collections.Counter()

    def wanted(t):
        return not (since and t.time() < since or until and t.time() > until)

    def retire():
        for label, fr in framers.items():
            for frame in fr.drain():
                t = frame.when or last_seen[label]
                if wanted(t):
                    yield ("frame", t, label, frame)
            skipped[label] += fr.skipped
        framers.clear()

    for path in paths:
        with open(path, errors="replace") as f:
            for line in f:
                parts = line.rstrip("\n").split(" ", 4)
                if len(parts) < 2:
                    continue
                try:
                    when = dt.datetime.fromisoformat(parts[0])
                except ValueError:
                    continue
                if parts[1] == "#":
                    # A greeting starts a new connection: finish the old one's
                    # framers and adopt its header unless --header forced one.
                    yield from retire()
                    advertised = parse_header(line)
                    if advertised and not header:
                        current = advertised
                    continue
                if parts[1] == "#header":
                    # Written at the top of each daily file by record.py; same
                    # connection, so framing carries on.
                    advertised = parse_header(line)
                    if advertised and not header and advertised != current:
                        yield from retire()
                        current = advertised
                    continue
                # Bytes outside the window still go to the framers, so a frame
                # split across the boundary reassembles; frames are filtered
                # by their own start time instead.
                if parts[1] in ("#mark", "#inject"):
                    if wanted(when):
                        text = " ".join(parts[2:])
                        yield ("mark", when, text if parts[1] == "#mark" else "inject " + text)
                    continue
                if parts[1].startswith("#") or len(parts) != 4:
                    continue
                _, label, _millis, hexdata = parts
                try:
                    data = bytes.fromhex(hexdata)
                except ValueError:
                    continue
                fr = framers.setdefault(label, Framer(current))
                last_seen[label] = when
                for frame in fr.feed(data, when):
                    if wanted(frame.when):
                        yield ("frame", frame.when, label, frame)
    yield from retire()
    for label, n in skipped.items():
        yield ("skipped", label, n)


def vp_name(vp):
    name = SYSTEM_VPS.get(vp)
    return f"{vp:04X}" + (f" {name}" if name else "")


def cells(f):
    """Per-address view of a frame: [(vp, word), ...]. A write of n words at
    VP v sets v, v+1, ... v+n-1, and overlapping writes must not hide changes."""
    return [(f.vp + i, w) for i, w in enumerate(f.words)]


def summary(evs):
    stats = collections.defaultdict(collections.Counter)
    for ev in evs:
        if ev[0] == "frame":
            _, _, label, f = ev
            s = stats[label]
            s["frames"] += 1
            s["good" if f.crc_ok else "bad"] += 1
            if f.crc_ok:
                s[f.kind] += 1
        elif ev[0] == "skipped":
            stats[ev[1]]["skipped_bytes"] = ev[2]
    for label, s in sorted(stats.items()):
        print(f"{label}: {dict(s)}")
        # The board writes VPs and issues read requests; the display answers
        # with read data (also how touch keys upload) and write acks.
        to_display = s["write"] + s["read-req"]
        to_board = s["read-data"] + s["ack"]
        if to_display > to_board:
            print("  -> looks like board -> display (VP writes / read requests)")
        elif to_board:
            print("  -> looks like display -> board (key uploads / read replies / acks)")


def vps(evs):
    seen = {}
    for ev in evs:
        if ev[0] != "frame" or not ev[3].crc_ok or ev[3].vp is None:
            continue
        _, when, label, f = ev
        for vp, word in cells(f):
            key = (label, f.kind, vp)
            rec = seen.setdefault(key, {"count": 0, "values": collections.Counter()})
            rec["count"] += 1
            rec["values"][word] += 1
            rec["last"] = (when, word)
    print(f"{'line':<8} {'kind':<9} {'vp':<16} {'n':>6} {'distinct':>8}  last value")
    for (label, kind, vp), rec in sorted(seen.items(), key=lambda kv: (kv[0][0], kv[0][2], kv[0][1])):
        when, word = rec["last"]
        print(
            f"{label:<8} {kind:<9} {vp_name(vp):<16} {rec['count']:>6} {len(rec['values']):>8}"
            f"  {word:04X} ({word})  @{when:%H:%M:%S}"
        )


def changes(evs):
    last = {}
    for ev in evs:
        if ev[0] == "mark":
            print(f"{ev[1]:%H:%M:%S.%f}"[:-3], "=" * 8, ev[2])
            continue
        if ev[0] != "frame" or not ev[3].crc_ok or ev[3].vp is None:
            continue
        _, when, label, f = ev
        stamp = f"{when:%H:%M:%S.%f}"[:-3]
        if f.kind != "write":
            # Display->board frames are events (key presses, read replies):
            # always show them whole.
            vals = " ".join(f"{w:04X}" for w in f.words)
            print(stamp, f"{label:<8} {f.kind:<9} {vp_name(f.vp):<16} {vals}")
            continue
        for vp, word in cells(f):
            key = (label, vp)
            old = last.get(key)
            if old == word:
                continue
            last[key] = word
            old_s = f"{old:04X}" if old is not None else "(new)"
            late = "  (recovered late)" if f.recovered else ""
            print(stamp, f"{label:<8} {'write':<9} {vp_name(vp):<16} {old_s} -> {word:04X}  [{word}]{late}")


def frames(evs):
    for ev in evs:
        if ev[0] == "mark":
            print(f"{ev[1]:%H:%M:%S.%f}"[:-3], "=" * 8, ev[2])
        elif ev[0] == "frame":
            _, when, label, f = ev
            print(f"{when:%H:%M:%S.%f}"[:-3], f"{label:<8}", f.describe(), f.raw.hex(" ").upper())


def mark(text):
    CAPTURES.mkdir(exist_ok=True)
    now = dt.datetime.now().astimezone()
    with (CAPTURES / f"{now:%Y-%m-%d}.log").open("a") as f:
        f.write(f"{now.isoformat(timespec='milliseconds')} #mark {text}\n")
    print(f"marked {now:%H:%M:%S}: {text}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("files", nargs="*")
    ap.add_argument("--since", type=dt.time.fromisoformat)
    ap.add_argument("--until", type=dt.time.fromisoformat)
    ap.add_argument("--header", type=bytes.fromhex, help="frame header as hex, e.g. 5AA5")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--summary", action="store_true")
    g.add_argument("--vps", action="store_true")
    g.add_argument("--changes", action="store_true")
    g.add_argument("--frames", action="store_true")
    g.add_argument("--mark", metavar="TEXT")
    args = ap.parse_args()
    if args.mark:
        return mark(args.mark)
    paths = args.files or [CAPTURES / f"{dt.date.today():%Y-%m-%d}.log"]
    evs = events(paths, args.since, args.until, args.header)
    if args.vps:
        vps(evs)
    elif args.changes:
        changes(evs)
    elif args.frames:
        frames(evs)
    else:
        summary(evs)


if __name__ == "__main__":
    main()
