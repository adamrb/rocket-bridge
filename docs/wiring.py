#!/usr/bin/env python3
"""Draw the phase 1 wiring diagram (docs/wiring.svg).

Hand-placed coordinates; the wire list at the bottom is the authoritative
one and must match the README table.
"""

import sys
from pathlib import Path

# Default: the current wiring (phase 3, D- through the ESP). --phase1 draws
# the original listen-only tap.
PHASE1 = "--phase1" in sys.argv
# --proposed adds what is planned but not wired yet (wiring-proposed.svg): a
# third isolator reading board D- back, and an I2C tank level sensor.
# --readback draws only the first part of that (wiring-readback.svg): the
# seven read-back wires in colour, everything already built in grey.
READBACK = "--readback" in sys.argv and not PHASE1
PROPOSED = ("--proposed" in sys.argv or READBACK) and not PHASE1

W, H = (1620, 1600) if READBACK else (2000, 1740) if PROPOSED else (1600, 1640)
FONT = "Inter, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif"

RED, WHITE, GREEN, BLACK = "#e5484d", "#c9ced6", "#2f9e66", "#24292f"
ORANGE, BLUE, PURPLE, TEAL = "#f08c00", "#3b6fd8", "#8e4ec6", "#0f9aa8"
PINK = "#d6409f"  # machine-side 3.3 V from the AMS1117
NEW = "#e8590c"  # ESP -> board D- (phase 3)
LIME = "#5c940d"  # proposed: board D- read back
INK, MUTED, LINE, PANEL = "#1f2328", "#667085", "#d0d5dd", "#f6f7f9"

out = []


def add(s):
    out.append(s)


def text(x, y, s, size=15, weight=400, fill=INK, anchor="start"):
    add(f'<text x="{x}" y="{y}" font-size="{size}" font-weight="{weight}" '
        f'fill="{fill}" text-anchor="{anchor}">{s}</text>')


def box(x, y, w, h, fill="#ffffff", stroke=LINE, r=12, dash=None):
    d = f' stroke-dasharray="{dash}"' if dash else ""
    add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}" '
        f'stroke="{stroke}" stroke-width="1.5"{d}/>')


def wire(points, color, num=None, at=0, frac=0.5, width=5):
    """Polyline with a white halo so crossings read as over/under."""
    if READBACK and (num is None or int(num) < 22):
        color, num, width = "#d3d8df", None, 3  # already built: grey, no badge
    pts = " ".join(f"{x},{y}" for x, y in points)
    add(f'<polyline points="{pts}" fill="none" stroke="#ffffff" stroke-width="{width + 6}" '
        f'stroke-linejoin="round" stroke-linecap="round"/>')
    if color == WHITE:  # white wire: dark outline so it shows on white
        add(f'<polyline points="{pts}" fill="none" stroke="#8b929c" stroke-width="{width + 2}" '
            f'stroke-linejoin="round" stroke-linecap="round"/>')
    add(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="{width}" '
        f'stroke-linejoin="round" stroke-linecap="round"/>')
    if num is not None:
        (x1, y1), (x2, y2) = points[at], points[at + 1]
        bx, by = x1 + (x2 - x1) * frac, y1 + (y2 - y1) * frac
        badge(bx, by, num, color)


badges = []


def badge(x, y, n, color):
    badges.append((x, y, n, color))


def draw_badges():
    for x, y, n, color in badges:
        fg = INK if color == WHITE else "#ffffff"
        add(f'<circle cx="{x}" cy="{y}" r="13" fill="{color}" stroke="#ffffff" stroke-width="2.5"/>')
        if color == WHITE:
            add(f'<circle cx="{x}" cy="{y}" r="13" fill="none" stroke="#8b929c" stroke-width="1.5"/>')
        text(x, y + 5, n, 13, 700, fg, "middle")
    badges.clear()


def pin(x, y, label, color=INK, below=False, used=True, sub=None):
    fill = "#ffffff" if used else "#eef0f3"
    stroke = INK if used else "#b8bec7"
    add(f'<rect x="{x - 9}" y="{y - 9}" width="18" height="18" rx="3" fill="{fill}" '
        f'stroke="{stroke}" stroke-width="2"/>')
    add(f'<circle cx="{x}" cy="{y}" r="3.5" fill="{stroke}"/>')
    ty = y + 32 if below else y - 18
    text(x, ty, label, 13, 700 if used else 500, color if used else "#98a2b3", "middle")
    if sub:
        text(x, ty + (16 if below else -15), sub, 11, 500, MUTED, "middle")


def terminal(x, y, label, color):
    add(f'<rect x="{x - 18}" y="{y - 20}" width="36" height="40" rx="5" fill="#2e7d32" '
        f'stroke="#1b5e20" stroke-width="1.5"/>')
    add(f'<circle cx="{x}" cy="{y}" r="9" fill="#cfd8dc" stroke="#78909c" stroke-width="1.5"/>')
    add(f'<line x1="{x - 6}" y1="{y}" x2="{x + 6}" y2="{y}" stroke="#546e7a" stroke-width="2"/>')
    return label, color


# ---------------------------------------------------------------- canvas
add(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" '
    f'viewBox="0 0 {W} {H}" font-family="{FONT}">')
add(f'<rect width="{W}" height="{H}" fill="#ffffff"/>')

text(40, 52, "Rocket R58 display tap: phase 1 wiring (listen only)" if PHASE1 else
     "Rocket R58 bridge: the D- read-back, 7 new wires" if READBACK else
     "Rocket R58 bridge: PROPOSED wiring, adds a D- read-back and a tank level sensor" if PROPOSED else
     "Rocket R58 bridge: wiring with D- through the ESP (can press buttons)", 28, 700)
text(40, 82, "Machine OFF whenever you plug or unplug anything. Step A = wires 1 to 4 only. "
     "Step B = all 20 wires." if PHASE1 else
     "Grey is what is already built: leave it alone. Only the coloured wires 22 to 28 and isolator 3 are new. "
     "Machine OFF and unplugged while wiring." if READBACK else
     "Wires 1 to 21 are as built today. Wires 22 to 32 are new: isolator 3 lets the ESP see what really "
     "arrives at the board's D- pin; the level sensor stays on the ESP side." if PROPOSED else
     "Machine OFF while wiring. 20 wires, no wire 2: display D- goes into the ESP (wire 10) and the ESP "
     "drives board D- (wire 21).", 16, 500, MUTED)

# ---------------------------------------------------------------- zones
BARRIER = 640
add(f'<rect x="20" y="100" width="{W - 40}" height="{BARRIER - 100}" rx="16" fill="#fff7f5"/>')
add(f'<rect x="20" y="{BARRIER}" width="{W - 40}" height="{1215 - BARRIER}" rx="16" fill="#f5f8ff"/>')
add(f'<line x1="20" y1="{BARRIER}" x2="{W - 20}" y2="{BARRIER}" stroke="#d92d20" '
    f'stroke-width="2.5" stroke-dasharray="10 8"/>')
if READBACK:  # isolator 3 sits where the long labels go
    text(40, BARRIER - 12, "MACHINE SIDE", 14, 700, "#b42318")
    text(40, BARRIER + 26, "ESP SIDE", 14, 700, "#1d4ed8")
else:
    text(W - 40, BARRIER - 12, "MACHINE SIDE: powered by the machine's own 5 V", 14, 700, "#b42318", "end")
    text(W - 40, BARRIER + 26, "ESP SIDE: powered by the ESP's own USB-C charger", 14, 700, "#1d4ed8", "end")
    text(W - 40, BARRIER + 46, "Nothing crosses this line except through the isolator chips", 13, 500, MUTED, "end")

# ---------------------------------------------------------------- USB row
TY = {"V": 195, "D-": 245, "D+": 295, "G": 345}
TCOL = {"V": RED, "D-": WHITE, "D+": GREEN, "G": BLACK}
TNAME = {"V": "V (5V)", "D-": "D-", "D+": "D+", "G": "G (GND)"}

# machine socket + extension
box(36, 160, 150, 120, PANEL)
text(111, 200, "Machine", 15, 700, INK, "middle")
text(111, 220, "side socket", 13, 500, MUTED, "middle")
text(111, 238, "(USB-A female)", 13, 500, MUTED, "middle")
add(f'<line x1="186" y1="220" x2="256" y2="220" stroke="#98a2b3" stroke-width="9" stroke-linecap="round"/>')
text(221, 254, "right-angle", 11, 500, MUTED, "middle")
text(221, 268, "extension", 11, 500, MUTED, "middle")

# male breakout
MX = 470
box(262, 115, 230, 260, "#ffffff")
add(f'<rect x="250" y="190" width="40" height="60" rx="4" fill="#cfd4dc" stroke="#98a2b3"/>')
text(380, 140, "USB-A MALE breakout", 14, 700, INK, "middle")
text(380, 158, "plugs into the extension", 12, 500, MUTED, "middle")
for k, y in TY.items():
    terminal(MX, y, k, TCOL[k])
    text(MX - 30, y + 5, TNAME[k], 13, 700, INK, "end")

# female breakout
FX = 1010
box(988, 115, 230, 260, "#ffffff")
add(f'<rect x="1196" y="190" width="40" height="60" rx="4" fill="#ffffff" stroke="#98a2b3" stroke-width="2"/>')
text(1100, 140, "USB-A FEMALE breakout", 14, 700, INK, "middle")
text(1100, 158, "display cable plugs in here", 12, 500, MUTED, "middle")
for k, y in TY.items():
    terminal(FX, y, k, TCOL[k])
    text(FX + 30, y + 5, TNAME[k], 13, 700, INK, "start")

# display
add(f'<line x1="1236" y1="220" x2="1306" y2="220" stroke="#98a2b3" stroke-width="9" stroke-linecap="round"/>')
text(1271, 254, "existing", 11, 500, MUTED, "middle")
text(1271, 268, "A-to-B cable", 11, 500, MUTED, "middle")
box(1306, 160, 160, 120, PANEL)
text(1386, 205, "Display", 15, 700, INK, "middle")
text(1386, 225, "(touch screen)", 13, 500, MUTED, "middle")

# ---------------------------------------------------------------- isolators
IY1, IY2 = 470, 810          # side 1 pin row, side 2 pin row
ISO = {
    2: {"x": 330, "line": "D-", "gpio": "GPIO5", "tie": "GPIO4", "vdd1": "3.3 V"},
    1: {"x": 850, "line": "D+", "gpio": "GPIO6", "tie": "GPIO7", "vdd1": "5 V"},
}
if PROPOSED:
    ISO[3] = {"x": 1240, "line": "board D-", "gpio": "GPIO15", "tie": "GND", "vdd1": "3.3 V"}
for n, iso in ISO.items():
    x0 = iso["x"]
    p = {"VDD1": x0 + 40, "VOA": x0 + 120, "VIB": x0 + 200, "GND1": x0 + 280}
    # Same order as the purple HiLetgo board's silkscreen (photo 2026-10-31).
    q = {"VDD2": x0 + 40, "VIA": x0 + 120, "VOB": x0 + 200, "GND2": x0 + 280}
    iso["p"], iso["q"] = p, q
    box(x0, IY1 - 20, 320, IY2 - IY1 + 40, "#ffffff", LIME if n == 3 else "#98a2b3", dash="8 5" if n == 3 else None)
    # chip on the barrier
    add(f'<rect x="{x0 + 110}" y="{BARRIER - 45}" width="100" height="90" rx="6" fill="#2b2f36"/>')
    text(x0 + 160, BARRIER - 5, "ADuM1201", 12, 700, "#ffffff", "middle")
    text(x0 + 160, BARRIER + 13, "chip", 11, 500, "#c0c6cf", "middle")
    # channel B arrow, VIB (side 1) -> VOB (side 2)
    add(f'<path d="M {p["VIB"]} {IY1 + 58} L {p["VIB"]} {BARRIER - 50}" '
        f'fill="none" stroke="{TEAL}" stroke-width="2" stroke-dasharray="5 4"/>')
    add(f'<path d="M {q["VOB"]} {BARRIER + 50} L {q["VOB"]} {IY2 - 40}" fill="none" stroke="{TEAL}" '
        f'stroke-width="2" stroke-dasharray="5 4" marker-end="url(#arrow)"/>')
    text(x0 + 16, IY1 + 78, f"ISOLATOR {n}" + (" (new)" if n == 3 else ""), 16, 700, INK)
    role = "reads" if n == 3 else "taps" if PHASE1 or n == 1 else "routes"
    text(x0 + 16, IY1 + 98, f"{role} {iso['line']}, side 1 at {iso['vdd1']}", 13, 600, MUTED)
    text(x0 + 16, IY2 - 76, "channel B carries", 12, 500, TEAL)
    text(x0 + 16, IY2 - 60, "VIB down to VOB", 12, 500, TEAL)
    text(x0 + 304, IY1 + 78, "side 1", 12, 600, "#b42318", "end")
    text(x0 + 304, IY2 - 60, "side 2", 12, 600, "#1d4ed8", "end")
    for k, x in p.items():
        spare = k == "VOA" and (PHASE1 or n != 2)
        pin(x, IY1, k, below=True, used=not spare, sub="leave empty" if spare else None)
    for k, x in q.items():
        pin(x, IY2, k)

add('<defs><marker id="arrow" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="7" '
    f'markerHeight="7" orient="auto-start-reverse"><path d="M 0 0 L 10 5 L 0 10 z" fill="{TEAL}"/>'
    '</marker></defs>')

# ---------------------------------------------------------------- ESP32-S3
EY1, EY2 = 1020, 1150        # J1 row (top edge), J3 row (bottom edge)
J1 = {1: 1300, 2: 1250, 3: 1200, 4: 1150, 5: 1100, 6: 1050, 7: 1000, 21: 360, 22: 310}
J3 = {1: 1300, 2: 1250, 21: 360, 22: 310}
box(250, EY1 - 22, 1100, EY2 - EY1 + 44, "#1f3b73", "#142850", 10)
add(f'<rect x="226" y="{EY1 + 22}" width="34" height="24" rx="8" fill="#c0c6cf" stroke="#8b929c"/>')
add(f'<rect x="226" y="{EY2 - 46}" width="34" height="24" rx="8" fill="#c0c6cf" stroke="#8b929c"/>')
text(218, EY1 + 39, "USB-C", 12, 700, INK, "end")
text(218, EY2 - 29, "USB-C", 12, 700, INK, "end")
CHX = 430 if PROPOSED else 560  # clear of J1-10 and J1-11 when they are in use
add(f'<rect x="{CHX}" y="{EY1 + 25}" width="300" height="80" rx="6" fill="#c9ced6" stroke="#8b929c"/>')
text(CHX + 150, EY1 + 60, "ESP32-S3 N16R8", 15, 700, INK, "middle")
text(CHX + 150, EY1 + 80, "dev board, top side up", 12, 500, "#475467", "middle")
text(1100, EY1 + 68, "pin numbers count from this end", 12, 600, "#c7d2fe", "middle")
text(1100, EY1 + 84, "(away from the USB-C ports)", 12, 500, "#c7d2fe", "middle")
text(460, EY1 + 6, "· · · J1 pins 12 to 20 not used · · ·" if PROPOSED else "· · · J1 pins 8 to 20 not used · · ·",
     12, 500, "#c7d2fe", "start")
text(460, EY2 + 4, "· · · J3 pins 3 to 20 not used · · ·", 12, 500, "#c7d2fe", "start")

j1 = {1: "3V3", 2: "3V3", 3: "RST", 4: "GPIO4", 5: "GPIO5", 6: "GPIO6", 7: "GPIO7", 21: "5V", 22: "GND"}
j1_used = {1, 2, 4, 5, 6, 7, 22}
if PROPOSED:
    J1.update({8: 950} if READBACK else {8: 950, 10: 850, 11: 800})
    j1.update({8: "GPIO15", 10: "GPIO17", 11: "GPIO18"})
    j1_used |= set(J1) & {8, 10, 11}
for k, x in J1.items():
    add(f'<rect x="{x - 9}" y="{EY1 - 9}" width="18" height="18" rx="3" '
        f'fill="{"#ffd166" if k in j1_used else "#5b6f99"}" stroke="#0b1a3a" stroke-width="1.5"/>')
    text(x, EY1 + 28, j1[k], 12, 700, "#ffffff" if k in j1_used else "#9fb0d6", "middle")
    text(x, EY1 + 44, f"J1-{k}", 10, 500, "#c7d2fe", "middle")
j3 = {1: "GND", 2: "TX", 21: "GND", 22: "GND"}
for k, x in J3.items():
    used = k == 1
    add(f'<rect x="{x - 9}" y="{EY2 - 9}" width="18" height="18" rx="3" '
        f'fill="{"#ffd166" if used else "#5b6f99"}" stroke="#0b1a3a" stroke-width="1.5"/>')
    text(x, EY2 - 30, f"J3-{k}", 10, 500, "#c7d2fe", "middle")
    text(x, EY2 - 16, j3[k], 12, 700, "#ffffff" if used else "#9fb0d6", "middle")
text(800, EY2 + 50, "Power the ESP from its own USB-C charger. Never from the machine.",
     14, 700, "#1d4ed8", "middle")

# ---------------------------------------------------------------- wires
PT = 9  # passthrough enters the top of each terminal, the tap leaves the bottom
L, R = MX + 18, FX - 18

# Step A: passthrough, male terminal straight across to the female terminal
for n, k in enumerate(["V", "D-", "D+", "G"], start=1):
    if k == "D-" and not PHASE1:
        continue  # wire 2 is gone: D- runs through the ESP instead
    y = TY[k] - PT
    wire([(L, y), (R, y)], TCOL[k], str(n), frac=0.5, width=6)

i1, i2 = ISO[1], ISO[2]
# Step B, machine side. Isolator 1 from the FEMALE terminals.
wire([(R, TY["V"] + PT), (940, TY["V"] + PT), (940, 440), (i1["p"]["VDD1"], 440),
      (i1["p"]["VDD1"], IY1 - 10)], RED, "5", at=1, frac=0.78)
wire([(R, TY["G"] + PT), (980, TY["G"] + PT), (980, 395), (i1["p"]["GND1"], 395),
      (i1["p"]["GND1"], IY1 - 10)], BLACK, "6", at=2, frac=0.75)
wire([(R, TY["D+"] + PT), (960, TY["D+"] + PT), (960, 418), (i1["p"]["VIB"], 418),
      (i1["p"]["VIB"], IY1 - 10)], GREEN, "7", at=2, frac=0.6)
# Isolator 2 from the MALE terminals. D- idles at 3.3 V (Step A, 2026-10-31),
# below the isolator's 0.7 x VDD1 threshold at the machine's 4.8 V, so its
# side 1 runs from an AMS1117 3.3 V module.
AX, AY = 60, 420
box(AX, AY, 190, 84, "#fffbeb", "#f5c26b", 8)
text(AX + 95, AY + 58, "AMS1117 3.3V", 13, 700, "#92400e", "middle")
text(AX + 95, AY + 74, "regulator module", 11, 500, "#92400e", "middle")
pin(AX + 40, AY, "VIN", below=True)
pin(AX + 100, AY, "GND", below=True)
add(f'<rect x="{AX + 181}" y="{AY + 6}" width="18" height="18" rx="3" fill="#ffffff" stroke="{INK}" stroke-width="2"/>')
add(f'<circle cx="{AX + 190}" cy="{AY + 15}" r="3.5" fill="{INK}"/>')
text(AX + 172, AY + 20, "OUT", 13, 700, INK, "end")
wire([(L, TY["V"] + PT), (548, TY["V"] + PT), (548, 385), (AX + 40, 385),
      (AX + 40, AY - 10)], RED, "8", at=2, frac=0.62)
wire([(L, TY["G"] + 17), (512, TY["G"] + 17), (512, 405), (AX + 100, 405),
      (AX + 100, AY - 10)], BLACK, "19", at=2, frac=0.5)
wire([(AX + 199, AY + 15), (i2["p"]["VDD1"], AY + 15), (i2["p"]["VDD1"], IY1 - 10)],
     PINK, "20", at=0, frac=0.45)
wire([(L, TY["G"] + PT), (500, TY["G"] + PT), (500, 395), (i2["p"]["GND1"], 395),
      (i2["p"]["GND1"], IY1 - 10)], BLACK, "9", at=2, frac=0.8)
if PHASE1:
    wire([(L, TY["D-"] + PT), (526, TY["D-"] + PT), (526, 418), (i2["p"]["VIB"], 418),
          (i2["p"]["VIB"], IY1 - 10)], WHITE, "10", at=1, frac=0.35)
else:
    # Display D- (FEMALE) into isolator 2 channel B, and the ESP's output
    # (isolator 2 channel A, VOA) to board D- (MALE).
    wire([(R, TY["D-"] + PT), (950, TY["D-"] + PT), (950, 428), (i2["p"]["VIB"], 428),
          (i2["p"]["VIB"], IY1 - 10)], WHITE, "10", at=2, frac=0.25)
    wire([(i2["p"]["VOA"], IY1 - 10), (i2["p"]["VOA"], 420), (566, 420), (566, TY["D-"] + PT),
          (L, TY["D-"] + PT)], NEW, "21", at=2, frac=0.45)

# Step B, ESP side.
top = IY2 + 10
wire([(i1["q"]["VDD2"], top), (i1["q"]["VDD2"], 905), (J1[1], 905), (J1[1], EY1 - 10)],
     ORANGE, "11", at=1, frac=0.82)
wire([(i1["q"]["GND2"], top), (i1["q"]["GND2"], 870), (1400, 870), (1400, EY2 + 26),
      (J3[1], EY2 + 26), (J3[1], EY2 + 10)], BLUE, "12", at=2, frac=0.5)
wire([(i1["q"]["VOB"], top), (J1[6], EY1 - 10)],
     PURPLE, "13", at=0, frac=0.45)
wire([(i1["q"]["VIA"], top), (i1["q"]["VIA"], 985), (J1[7], 985), (J1[7], EY1 - 10)],
     TEAL, "14", at=0, frac=0.4)
wire([(i2["q"]["VDD2"], top), (i2["q"]["VDD2"], 885), (J1[2], 885), (J1[2], EY1 - 10)],
     ORANGE, "15", at=1, frac=0.25)
wire([(i2["q"]["GND2"], top), (i2["q"]["GND2"], 980), (J1[22], 980), (J1[22], EY1 - 10)],
     BLUE, "16", at=1, frac=0.5)
wire([(i2["q"]["VOB"], top), (i2["q"]["VOB"], 945), (J1[5], 945), (J1[5], EY1 - 10)],
     PURPLE, "17", at=1, frac=0.18)
wire([(i2["q"]["VIA"], top), (i2["q"]["VIA"], 925), (J1[4], 925), (J1[4], EY1 - 10)],
     TEAL if PHASE1 else NEW, "18", at=1, frac=0.45)

if PROPOSED:
    i3 = ISO[3]

    def splice(x, y, label):
        add(f'<rect x="{x - 42}" y="{y - 13}" width="84" height="26" rx="6" fill="#fff4e6" '
            f'stroke="{NEW}" stroke-width="2"/>')
        text(x, y + 4, label, 11, 700, "#9a3412", "middle")

    # Machine side of isolator 3.
    wire([(AX + 199, AY + 6), (AX + 199, 412), (191, 412), (191, 107), (1296, 107),
          (1296, 440), (i3["p"]["VDD1"], 440), (i3["p"]["VDD1"], IY1 - 10)], PINK, "22", at=3, frac=0.6)
    wire([(FX, TY["G"] + 20), (FX, 382), (i3["p"]["GND1"], 382), (i3["p"]["GND1"], IY1 - 10)],
         BLACK, "23", at=1, frac=0.55)
    wire([(L, TY["D-"] - PT), (580, TY["D-"] - PT), (580, 406), (i3["p"]["VIB"], 406),
          (i3["p"]["VIB"], IY1 - 10)], LIME, "24", at=2, frac=0.2)
    # ESP side: 3V3 and GND are shared through two splices (the dev board has
    # no spare 3V3 pin), on the existing wires 11 and 12.
    S3, SG = (1300, 930), (1400, 1040)
    wire([(i3["q"]["VDD2"], top), (i3["q"]["VDD2"], 895), (S3[0] + 20, 895), (S3[0] + 20, S3[1] - 13)],
         ORANGE, "25", at=0, frac=0.3)
    wire([(i3["q"]["GND2"], top), (i3["q"]["GND2"], SG[1] - 6), (SG[0] + 42, SG[1] - 6)],
         BLUE, "26", at=0, frac=0.75)
    wire([(i3["q"]["VOB"], top), (i3["q"]["VOB"], 955), (J1[8], 955), (J1[8], EY1 - 10)],
         LIME, "27", at=1, frac=0.12)
    wire([(i3["q"]["VIA"], top), (i3["q"]["VIA"], 848), (i3["q"]["GND2"], 848)], BLUE, "28", at=1, frac=0.45)
    splice(*S3, "3V3 splice")
    splice(*SG, "GND splice")

if PROPOSED and not READBACK:
    # Level sensor: ESP side only.
    SX, SY = 1650, 925
    box(SX, SY, 310, 165, "#f0fdf4", LIME, 10, dash="8 5")
    SP = {"VIN": SY + 25, "GND": SY + 60, "SDA": SY + 95, "SCL": SY + 130}
    for k, y in SP.items():
        add(f'<rect x="{SX + 11}" y="{y - 9}" width="18" height="18" rx="3" fill="#ffffff" stroke="{INK}" stroke-width="2"/>')
        add(f'<circle cx="{SX + 20}" cy="{y}" r="3.5" fill="{INK}"/>')
        text(SX + 40, y + 5, k, 13, 700, INK)
    text(SX + 105, SY + 34, "Tank level sensor (new)", 15, 700, INK)
    text(SX + 105, SY + 56, "I2C distance sensor under", 12, 500, MUTED)
    text(SX + 105, SY + 72, "the tank cover, looking down", 12, 500, MUTED)
    text(SX + 105, SY + 98, "Powered by the ESP, not the", 12, 700, "#1d4ed8")
    text(SX + 105, SY + 114, "machine. Plastic mount: it must", 12, 700, "#1d4ed8")
    text(SX + 105, SY + 130, "never touch the machine's metal.", 12, 700, "#1d4ed8")
    px = SX + 11
    wire([(S3[0] + 42, S3[1]), (1600, S3[1]), (1600, SP["VIN"]), (px, SP["VIN"])], ORANGE, "29", at=0, frac=0.75)
    wire([(SG[0] + 42, SG[1] + 6), (1575, SG[1] + 6), (1575, SP["GND"]), (px, SP["GND"])], BLUE, "30", at=0, frac=0.5)
    wire([(px, SP["SDA"]), (1612, SP["SDA"]), (1612, 965), (J1[10], 965), (J1[10], EY1 - 10)],
         TEAL, "31", at=2, frac=0.62)
    wire([(px, SP["SCL"]), (1630, SP["SCL"]), (1630, 975), (J1[11], 975), (J1[11], EY1 - 10)],
         PURPLE, "32", at=2, frac=0.72)

draw_badges()

# ---------------------------------------------------------------- wire list
LY = 1240
text(40, LY, "Wire list", 20, 700)
text(170, LY, "Match isolator pins by the labels printed on the module, not by position. "
     + ("VOA on both isolators stays empty." if PHASE1 else "VOA on isolators 1 and 3 stays empty."
        if PROPOSED else "VOA on isolator 1 stays empty."), 13, 500, MUTED)
cols = [
    ("Step A: passthrough (M-M jumpers or solid wire)", [
        ("1", RED, "MALE V", "FEMALE V"),
        ("2", WHITE, "MALE D-", "FEMALE D-") if PHASE1 else ("2", WHITE, "(no wire 2)", "D- goes via the ESP"),
        ("3", GREEN, "MALE D+", "FEMALE D+"),
        ("4", BLACK, "MALE G", "FEMALE G"),
    ]),
    ("Step B: machine side (M-F, male end in the screw terminal)", [
        ("5", RED, "FEMALE V", "ISO 1 VDD1"),
        ("6", BLACK, "FEMALE G", "ISO 1 GND1"),
        ("7", GREEN, "FEMALE D+", "ISO 1 VIB"),
        ("8", RED, "MALE V", "AMS1117 VIN"),
        ("9", BLACK, "MALE G", "ISO 2 GND1"),
        ("10", WHITE, "MALE D-" if PHASE1 else "FEMALE D-", "ISO 2 VIB"),
        ("19", BLACK, "MALE G", "AMS1117 GND"),
        ("20", PINK, "AMS1117 OUT (F-F)", "ISO 2 VDD1"),
    ] + ([] if PHASE1 else [("21", NEW, "ISO 2 VOA", "MALE D-")]) + [
    ]),
    ("Step B: ESP side (F-F jumpers)", [
        ("11", ORANGE, "ESP 3V3 (J1-1)", "ISO 1 VDD2"),
        ("12", BLUE, "ESP GND (J3-1)", "ISO 1 GND2"),
        ("13", PURPLE, "ESP GPIO6 (J1-6)", "ISO 1 VOB"),
        ("14", TEAL, "ESP GPIO7 (J1-7)", "ISO 1 VIA"),
        ("15", ORANGE, "ESP 3V3 (J1-2)", "ISO 2 VDD2"),
        ("16", BLUE, "ESP GND (J1-22)", "ISO 2 GND2"),
        ("17", PURPLE, "ESP GPIO5 (J1-5)", "ISO 2 VOB"),
        ("18", TEAL if PHASE1 else NEW, "ESP GPIO4 (J1-4)" if PHASE1 else "ESP GPIO4 TX (J1-4)", "ISO 2 VIA"),
    ]),
]
if PROPOSED:
    cols.append(("New: isolator 3 (D- read-back) and the level sensor", [
        ("22", PINK, "AMS1117 OUT (with 20)", "ISO 3 VDD1"),
        ("23", BLACK, "FEMALE G", "ISO 3 GND1"),
        ("24", LIME, "MALE D-", "ISO 3 VIB"),
        ("25", ORANGE, "3V3 splice (on wire 11)", "ISO 3 VDD2"),
        ("26", BLUE, "GND splice (on wire 12)", "ISO 3 GND2"),
        ("27", LIME, "ESP GPIO15 (J1-8)", "ISO 3 VOB"),
        ("28", BLUE, "ISO 3 VIA", "ISO 3 GND2 (short link)"),
        ("29", ORANGE, "3V3 splice", "Sensor VIN"),
        ("30", BLUE, "GND splice", "Sensor GND"),
        ("31", TEAL, "ESP GPIO17 (J1-10)", "Sensor SDA"),
        ("32", PURPLE, "ESP GPIO18 (J1-11)", "Sensor SCL"),
    ]))
cx = [40, 520, 1000, 1500] if PROPOSED else [40, 560, 1080]
if READBACK:
    title, rows = cols[-1]
    notes = {
        "22": "second wire on the regulator's OUT pin (Y-jumper)",
        "23": "third wire in that screw terminal",
        "24": "shares the terminal with wire 21",
        "25": "Y-jumper on the 3V3 wire that feeds isolator 1",
        "26": "Y-jumper on the GND wire that feeds isolator 1",
        "27": "the read-back signal",
        "28": "keeps the unused input from floating",
    }
    cols, cx = [("The seven new wires, in the order to fit them", rows[:7])], [40]
for (title, rows), x in zip(cols, cx):
    text(x, LY + 36, title, 13, 700, INK)
    for i, (n, color, a, b) in enumerate(rows):
        y = LY + 64 + i * 30
        badge(x + 14, y - 5, n, color)
        text(x + 38, y, a, 14, 600)
        tx = x + (232 if PROPOSED and x == cx[-1] else 200)
        text(tx, y, "to", 13, 500, MUTED)
        text(tx + 26, y, b, 14, 600)
        if READBACK:
            text(x + 470, y, notes[n], 13, 500, MUTED)
draw_badges()

# measured levels
NY = LY + (290 if READBACK else 420 if PROPOSED else 330)
box(40, NY, W - 80, 62, "#fffbeb", "#f5c26b", 10)
text(60, NY + 26, "Why isolator 2 has a regulator", 14, 700, "#92400e")
text(60, NY + 48, "Step A (2026-10-31): V 4.8 V, D+ 4.8 V, D- 3.3 V. Before plugging the isolators on, "
     "check AMS OUT to G reads about 3.3 V with the machine on.", 13, 500, "#92400e")

add("</svg>")
Path(__file__).with_name("wiring-phase1.svg" if PHASE1 else "wiring-readback.svg" if READBACK else
                        "wiring-proposed.svg" if PROPOSED else "wiring.svg").write_text("\n".join(out))
