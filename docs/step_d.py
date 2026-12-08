#!/usr/bin/env python3
"""Draw the Step D guide (docs/step_d.svg): route D+ through the ESP too, so it
can set up the display itself and read it. Only the D+ wiring changes;
everything else stays as in docs/wiring.png."""

from pathlib import Path

W, H = 1600, 1060
FONT = "Inter, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif"
RED, WHITE, GREEN, BLACK = "#e5484d", "#c9ced6", "#2f9e66", "#24292f"
TEAL, ORANGE_NEW = "#0f9aa8", "#e8590c"
INK, MUTED, LINE, PANEL = "#1f2328", "#667085", "#d0d5dd", "#f6f7f9"

out = []
add = out.append


def text(x, y, s, size=15, weight=400, fill=INK, anchor="start"):
    add(f'<text x="{x}" y="{y}" font-size="{size}" font-weight="{weight}" '
        f'fill="{fill}" text-anchor="{anchor}">{s}</text>')


def box(x, y, w, h, fill="#ffffff", stroke=LINE, r=12, dash=None):
    d = f' stroke-dasharray="{dash}"' if dash else ""
    add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}" '
        f'stroke="{stroke}" stroke-width="1.5"{d}/>')


def wire(points, color, width=6, opacity=1.0, dash=None):
    pts = " ".join(f"{x},{y}" for x, y in points)
    d = f' stroke-dasharray="{dash}"' if dash else ""
    add(f'<g opacity="{opacity}">')
    add(f'<polyline points="{pts}" fill="none" stroke="#ffffff" stroke-width="{width + 6}" '
        f'stroke-linejoin="round" stroke-linecap="round"/>')
    if color == WHITE:
        add(f'<polyline points="{pts}" fill="none" stroke="#8b929c" stroke-width="{width + 2}" '
            f'stroke-linejoin="round" stroke-linecap="round"{d}/>')
    add(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="{width}" '
        f'stroke-linejoin="round" stroke-linecap="round"{d}/>')
    add('</g>')


def badge(x, y, n, color, r=14):
    fg = INK if color == WHITE else "#ffffff"
    add(f'<circle cx="{x}" cy="{y}" r="{r}" fill="{color}" stroke="#ffffff" stroke-width="2.5"/>')
    if color == WHITE:
        add(f'<circle cx="{x}" cy="{y}" r="{r}" fill="none" stroke="#8b929c" stroke-width="1.5"/>')
    text(x, y + 5, n, 14, 700, fg, "middle")


def terminal(x, y):
    add(f'<rect x="{x - 18}" y="{y - 20}" width="36" height="40" rx="5" fill="#2e7d32" stroke="#1b5e20"/>')
    add(f'<circle cx="{x}" cy="{y}" r="9" fill="#cfd8dc" stroke="#78909c" stroke-width="1.5"/>')
    add(f'<line x1="{x - 6}" y1="{y}" x2="{x + 6}" y2="{y}" stroke="#546e7a" stroke-width="2"/>')


def pin(x, y, label, sub=None, hi=False):
    add(f'<rect x="{x - 9}" y="{y - 9}" width="18" height="18" rx="3" fill="#ffffff" '
        f'stroke="{ORANGE_NEW if hi else INK}" stroke-width="{3 if hi else 2}"/>')
    add(f'<circle cx="{x}" cy="{y}" r="3.5" fill="{INK}"/>')
    text(x, y + 32, label, 13, 700, ORANGE_NEW if hi else INK, "middle")
    if sub:
        text(x, y + 48, sub, 11, 600, ORANGE_NEW if hi else MUTED, "middle")


add(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" '
    f'font-family="{FONT}">')
add(f'<rect width="{W}" height="{H}" fill="#ffffff"/>')
text(40, 52, "Step D (PLANNED): route D+ through the ESP so it can talk to the display", 28, 700)
text(40, 82, "Not usable yet: needs D+ relay firmware that does not exist yet (the current build holds GPIO7 low). Machine OFF while changing wires. Only the D+ wiring changes; "
     "wires 1, 4, 21 and everything else stay exactly as they are.", 16, 500, MUTED)

# ---------------------------------------------------------------- steps
steps = [
    ("1", "Solder one pin", "isolator 1, VOA pad"),
    ("2", "Remove wire 3", "MALE D+ to FEMALE D+"),
    ("3", "Move wire 7", "from FEMALE D+ to MALE D+"),
    ("4", "Add wire 22", "ISO 1 VOA to FEMALE D+ (M-F)"),
    ("5", "Machine ON", "the screen must start normally"),
]
sx = 40
for n, title, sub in steps:
    box(sx, 108, 288, 74, PANEL)
    badge(sx + 30, 145, n, "#3b6fd8")
    text(sx + 56, 140, title, 16, 700)
    text(sx + 56, 162, sub, 12, 500, MUTED)
    sx += 304

# ---------------------------------------------------------------- breakouts
TY = {"V": 290, "D-": 350, "D+": 410, "G": 470}
TCOL = {"V": RED, "D-": WHITE, "D+": GREEN, "G": BLACK}
TNAME = {"V": "V (5V)", "D-": "D-", "D+": "D+", "G": "G (GND)"}
MX, FX = 470, 1010

box(262, 225, 230, 290)
text(380, 252, "USB-A MALE breakout", 14, 700, INK, "middle")
text(380, 270, "machine side (board)", 12, 500, MUTED, "middle")
box(988, 225, 230, 290)
text(1100, 252, "USB-A FEMALE breakout", 14, 700, INK, "middle")
text(1100, 270, "display side", 12, 500, MUTED, "middle")

for n, k in ((1, "V"), (4, "G")):
    wire([(MX + 18, TY[k] - 9), (FX - 18, TY[k] - 9)], TCOL[k], opacity=0.35)
    badge(740, TY[k] - 9, str(n), TCOL[k])
text(740, TY["D-"] - 4, "D- already goes via the ESP (wires 10, 21)", 12, 600, MUTED, "middle")
# wire 3 removed
wire([(MX + 18, TY["D+"] - 9), (FX - 18, TY["D+"] - 9)], GREEN, opacity=0.5, dash="10 8")
add(f'<line x1="715" y1="{TY["D+"] - 30}" x2="765" y2="{TY["D+"] + 12}" stroke="#d92d20" stroke-width="5" '
    f'stroke-linecap="round"/>')
add(f'<line x1="765" y1="{TY["D+"] - 30}" x2="715" y2="{TY["D+"] + 12}" stroke="#d92d20" stroke-width="5" '
    f'stroke-linecap="round"/>')
text(740, TY["D+"] - 40, "wire 3: REMOVE", 13, 700, "#d92d20", "middle")
for k, y in TY.items():
    terminal(MX, y)
    terminal(FX, y)
    text(MX - 30, y + 5, TNAME[k], 13, 700, INK, "end")
    text(FX + 30, y + 5, TNAME[k], 13, 700, INK)

# ---------------------------------------------------------------- isolator 2
IX, IY = 560, 640
box(IX, IY - 20, 460, 230, "#ffffff", "#98a2b3")
text(IX + 20, IY + 92, "ISOLATOR 1", 16, 700)
text(IX + 20, IY + 112, "side 1 pins (machine side); side 2 wiring is unchanged", 12, 500, MUTED)
P = {"VDD1": IX + 60, "VOA": IX + 170, "VIB": IX + 280, "GND1": IX + 390}
pin(P["VDD1"], IY, "VDD1", "wire 5 (5 V)")
pin(P["VOA"], IY, "VOA", "NEW: solder a pin", hi=True)
pin(P["VIB"], IY, "VIB", "now from the board")
pin(P["GND1"], IY, "GND1", "wire 6")
add(f'<rect x="{IX + 330}" y="{IY + 135}" width="110" height="60" rx="6" fill="#2b2f36"/>')
text(IX + 385, IY + 170, "ADuM1201", 12, 700, "#ffffff", "middle")
text(IX + 20, IY + 160, "VIB to VOB: board to ESP (GPIO6)", 12, 600, TEAL)
text(IX + 20, IY + 180, "VIA to VOA: ESP (GPIO7) to display", 12, 600, ORANGE_NEW)

# wire 7: MALE D+ -> VIB
wire([(MX + 18, TY["D+"] + 9), (540, TY["D+"] + 9), (540, 570), (P["VIB"], 570), (P["VIB"], IY - 10)], GREEN)
badge(540, 520, "7", GREEN)
text(330, 545, "moved: now from MALE D+", 12, 700, INK)
# wire 22: VOA -> FEMALE D+
wire([(P["VOA"], IY - 10), (P["VOA"], 590), (940, 590), (940, TY["D+"] + 9), (FX - 18, TY["D+"] + 9)],
     ORANGE_NEW)
badge(880, 590, "22", ORANGE_NEW)
text(955, 545, "new: VOA to FEMALE D+", 12, 700, ORANGE_NEW)

# ---------------------------------------------------------------- notes
ny = 900
box(40, ny, W - 80, 130, "#f5f8ff", "#c7d2fe", 12)
text(60, ny + 30, "What changes", 16, 700, "#1d4ed8")
text(60, ny + 56, "Board bytes now go board, isolator 1, ESP, isolator 1, display. The ESP passes every byte on "
     "unchanged, and can add its own between the board's (set up a replugged display, read it).", 13, 500, INK)
text(60, ny + 80, "If the ESP is off or rebooting, the screen gets no updates for those seconds (the machine "
     "keeps running). To undo: machine OFF, remove wire 22 FIRST, move wire 7 back, put wire 3 back.", 13, 500, INK)
text(60, ny + 104, "Both data lines now depend on the ESP. Its USB charger must stay plugged in.", 13, 500, INK)

add("</svg>")
Path(__file__).with_name("step_d.svg").write_text("\n".join(out))
