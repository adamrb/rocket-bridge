#!/usr/bin/env python3
"""Draw the Step C guide (docs/step_c.svg): route D- through the ESP so it can
press buttons. Only the D- wiring changes; everything else stays as in
docs/wiring.png."""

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
text(40, 52, "Step C: route D- through the ESP so it can press buttons", 28, 700)
text(40, 82, "Machine OFF while changing wires. Only the D- wiring changes; wires 1, 3, 4 and everything "
     "else stay exactly as they are.", 16, 500, MUTED)

# ---------------------------------------------------------------- steps
steps = [
    ("1", "Solder one pin", "isolator 2, VOA pad"),
    ("2", "Remove wire 2", "MALE D- to FEMALE D-"),
    ("3", "Move wire 10", "from MALE D- to FEMALE D-"),
    ("4", "Add wire 21", "ISO 2 VOA to MALE D- (M-F)"),
    ("5", "Machine ON", "tap the screen: it must still work"),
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

for n, k in ((1, "V"), (3, "D+"), (4, "G")):
    wire([(MX + 18, TY[k] - 9), (FX - 18, TY[k] - 9)], TCOL[k], opacity=0.35)
    badge(740, TY[k] - 9, str(n), TCOL[k])
# wire 2 removed
wire([(MX + 18, TY["D-"] - 9), (FX - 18, TY["D-"] - 9)], WHITE, opacity=0.5, dash="10 8")
add(f'<line x1="715" y1="{TY["D-"] - 30}" x2="765" y2="{TY["D-"] + 12}" stroke="#d92d20" stroke-width="5" '
    f'stroke-linecap="round"/>')
add(f'<line x1="765" y1="{TY["D-"] - 30}" x2="715" y2="{TY["D-"] + 12}" stroke="#d92d20" stroke-width="5" '
    f'stroke-linecap="round"/>')
text(740, TY["D-"] - 40, "wire 2: REMOVE", 13, 700, "#d92d20", "middle")
for k, y in TY.items():
    terminal(MX, y)
    terminal(FX, y)
    text(MX - 30, y + 5, TNAME[k], 13, 700, INK, "end")
    text(FX + 30, y + 5, TNAME[k], 13, 700, INK)

# ---------------------------------------------------------------- isolator 2
IX, IY = 560, 640
box(IX, IY - 20, 460, 230, "#ffffff", "#98a2b3")
text(IX + 20, IY + 92, "ISOLATOR 2", 16, 700)
text(IX + 20, IY + 112, "side 1 pins (machine side); side 2 wiring is unchanged", 12, 500, MUTED)
P = {"VDD1": IX + 60, "VOA": IX + 170, "VIB": IX + 280, "GND1": IX + 390}
pin(P["VDD1"], IY, "VDD1", "unchanged (wire 20)")
pin(P["VOA"], IY, "VOA", "NEW: solder a pin", hi=True)
pin(P["VIB"], IY, "VIB", "now from the display")
pin(P["GND1"], IY, "GND1", "unchanged (wire 9)")
add(f'<rect x="{IX + 330}" y="{IY + 135}" width="110" height="60" rx="6" fill="#2b2f36"/>')
text(IX + 385, IY + 170, "ADuM1201", 12, 700, "#ffffff", "middle")
text(IX + 20, IY + 160, "VIB to VOB: display's bytes into the ESP (GPIO5)", 12, 600, TEAL)
text(IX + 20, IY + 180, "VIA to VOA: the ESP's bytes out to the board (GPIO4)", 12, 600, ORANGE_NEW)

# wire 10: FEMALE D- -> VIB
wire([(FX - 18, TY["D-"] + 9), (940, TY["D-"] + 9), (940, 570), (P["VIB"], 570), (P["VIB"], IY - 10)], WHITE)
badge(940, 520, "10", WHITE)
text(955, 545, "moved: now from FEMALE D-", 12, 700, INK)
# wire 21: VOA -> MALE D-
wire([(P["VOA"], IY - 10), (P["VOA"], 590), (540, 590), (540, TY["D-"] + 9), (MX + 18, TY["D-"] + 9)],
     ORANGE_NEW)
badge(600, 590, "21", ORANGE_NEW)
text(560, 615, "new: VOA to MALE D-", 12, 700, ORANGE_NEW)

# ---------------------------------------------------------------- notes
ny = 900
box(40, ny, W - 80, 130, "#f5f8ff", "#c7d2fe", 12)
text(60, ny + 30, "What changes", 16, 700, "#1d4ed8")
text(60, ny + 56, "Display bytes now go display, isolator, ESP, isolator, board. The ESP passes every byte on "
     "unchanged; it only swaps a key code in when asked.", 13, 500, INK)
text(60, ny + 80, "If the ESP is off or rebooting, touches won't reach the board for those seconds (the machine "
     "keeps running). To undo: machine OFF, remove wire 21 FIRST, then put wire 2 back.", 13, 500, INK)
text(60, ny + 104, "Board to display (D+) is still only listened to, so the screen keeps showing everything "
     "even if the ESP is down.", 13, 500, INK)

add("</svg>")
Path(__file__).with_name("step_c.svg").write_text("\n".join(out))
