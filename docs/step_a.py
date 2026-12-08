#!/usr/bin/env python3
"""Draw the Step A guide (docs/step_a.svg): passthrough wiring and the
multimeter readings to take before anything else touches the machine."""

from pathlib import Path

W, H = 1600, 1430
FONT = "Inter, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif"
RED, WHITE, GREEN, BLACK = "#e5484d", "#c9ced6", "#2f9e66", "#24292f"
INK, MUTED, LINE, PANEL = "#1f2328", "#667085", "#d0d5dd", "#f6f7f9"

out = []
add = out.append


def text(x, y, s, size=15, weight=400, fill=INK, anchor="start"):
    add(f'<text x="{x}" y="{y}" font-size="{size}" font-weight="{weight}" '
        f'fill="{fill}" text-anchor="{anchor}">{s}</text>')


def box(x, y, w, h, fill="#ffffff", stroke=LINE, r=12):
    add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}" '
        f'stroke="{stroke}" stroke-width="1.5"/>')


def wire(points, color, width=6):
    pts = " ".join(f"{x},{y}" for x, y in points)
    add(f'<polyline points="{pts}" fill="none" stroke="#ffffff" stroke-width="{width + 6}" '
        f'stroke-linejoin="round" stroke-linecap="round"/>')
    if color == WHITE:
        add(f'<polyline points="{pts}" fill="none" stroke="#8b929c" stroke-width="{width + 2}" '
            f'stroke-linejoin="round" stroke-linecap="round"/>')
    add(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="{width}" '
        f'stroke-linejoin="round" stroke-linecap="round"/>')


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


def probe(x1, y1, x2, y2, color, dx=0):
    """Meter lead from a jack (x1,y1) to a probe whose tip touches (x2,y2).
    The probe body comes in from below, leaning left by dx."""
    bx, by = x2 - dx, y2 + 75
    add(f'<path d="M {x1} {y1} C {x1} {y1 + 160}, {bx} {by + 330}, {bx} {by}" fill="none" '
        f'stroke="{color}" stroke-width="5" stroke-linecap="round"/>')
    tx, ty = x2 - dx * 0.15, y2 + 12
    add(f'<line x1="{bx}" y1="{by}" x2="{tx}" y2="{ty}" stroke="{color}" stroke-width="11" '
        f'stroke-linecap="round"/>')
    add(f'<line x1="{tx}" y1="{ty}" x2="{x2}" y2="{y2}" stroke="#9aa0a6" stroke-width="3" '
        f'stroke-linecap="round"/>')


add(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" '
    f'font-family="{FONT}">')
add(f'<rect width="{W}" height="{H}" fill="#ffffff"/>')
text(40, 52, "Step A: pass-through and four meter readings", 28, 700)
text(40, 82, "Only wires 1 to 4. No isolators, no ESP32. This proves the pass-through works and tells us "
     "the signal voltage.", 16, 500, MUTED)

# ---------------------------------------------------------------- steps strip
steps = [
    ("1", "Machine OFF", "switch off at the machine"),
    ("2", "Wire 1 to 4", "V-V, D- to D-, D+ to D+, G-G"),
    ("3", "Plug in", "male to extension, display to female"),
    ("4", "Machine ON", "display must look and work normally"),
    ("5", "Measure", "the four readings below"),
]
sx = 40
for n, title, sub in steps:
    box(sx, 108, 288, 74, PANEL)
    badge(sx + 30, 145, n, "#3b6fd8")
    text(sx + 56, 140, title, 16, 700)
    text(sx + 56, 162, sub, 12, 500, MUTED)
    sx += 304
text(40, 210, "If the display does anything odd at step 4, switch off and tell me before measuring.",
     14, 600, "#b42318")

# ---------------------------------------------------------------- breakouts
TY = {"V": 300, "D-": 360, "D+": 420, "G": 480}
TCOL = {"V": RED, "D-": WHITE, "D+": GREEN, "G": BLACK}
TNAME = {"V": "V (5V)", "D-": "D-", "D+": "D+", "G": "G (GND)"}
MX, FX = 470, 1010

box(36, 330, 150, 110, PANEL)
text(111, 370, "Machine", 15, 700, INK, "middle")
text(111, 390, "side socket", 13, 500, MUTED, "middle")
text(111, 408, "via extension", 13, 500, MUTED, "middle")
add('<line x1="186" y1="385" x2="252" y2="385" stroke="#98a2b3" stroke-width="9" stroke-linecap="round"/>')
box(262, 240, 230, 280)
add('<rect x="250" y="355" width="40" height="60" rx="4" fill="#cfd4dc" stroke="#98a2b3"/>')
text(380, 266, "USB-A MALE breakout", 14, 700, INK, "middle")
box(988, 240, 230, 280)
add('<rect x="1196" y="355" width="40" height="60" rx="4" fill="#ffffff" stroke="#98a2b3" stroke-width="2"/>')
text(1100, 266, "USB-A FEMALE breakout", 14, 700, INK, "middle")
add('<line x1="1236" y1="385" x2="1306" y2="385" stroke="#98a2b3" stroke-width="9" stroke-linecap="round"/>')
box(1306, 330, 160, 110, PANEL)
text(1386, 378, "Display", 15, 700, INK, "middle")
text(1386, 398, "cable", 13, 500, MUTED, "middle")

for n, k in enumerate(TY, start=1):
    y = TY[k]
    wire([(MX + 18, y), (FX - 18, y)], TCOL[k])
    badge(740, y, str(n), TCOL[k])
for k, y in TY.items():
    terminal(MX, y)
    terminal(FX, y)
    text(MX - 30, y + 5, TNAME[k], 13, 700, INK, "end")
    text(FX + 30, y + 5, TNAME[k], 13, 700, INK)

# test points on the FEMALE terminals (screw heads)
tp = {"V": "A", "D+": "B", "D-": "C"}

# ---------------------------------------------------------------- multimeter
mx0, my0 = 420, 560
box(mx0, my0, 210, 300, "#f2b705", "#c99700", 18)
add(f'<rect x="{mx0 + 20}" y="{my0 + 20}" width="170" height="70" rx="6" fill="#d9e6d0" stroke="#7a8a6c"/>')
text(mx0 + 105, my0 + 68, "5.02 V", 30, 700, "#2b3a22", "middle")
add(f'<circle cx="{mx0 + 105}" cy="{my0 + 170}" r="50" fill="#2b2f36"/>')
text(mx0 + 105, my0 + 165, "V DC", 20, 700, "#ffffff", "middle")
text(mx0 + 105, my0 + 186, "DC volts", 11, 500, "#c0c6cf", "middle")
add(f'<circle cx="{mx0 + 65}" cy="{my0 + 265}" r="12" fill="#24292f"/>')
add(f'<circle cx="{mx0 + 145}" cy="{my0 + 265}" r="12" fill="#e5484d"/>')
text(mx0 + 65, my0 + 243, "COM", 11, 700, INK, "middle")
text(mx0 + 145, my0 + 243, "V", 11, 700, INK, "middle")
text(mx0 + 105, my0 - 14, "Klein MM420", 13, 700, INK, "middle")

# black lead parked on G, red lead moves A -> B -> C
probe(mx0 + 65, my0 + 265, FX + 6, TY["G"] + 2, BLACK, dx=-30)
probe(mx0 + 145, my0 + 265, FX - 4, TY["D+"] + 4, RED, dx=70)
for k, letter in tp.items():
    y = TY[k]
    add(f'<circle cx="{FX}" cy="{y}" r="22" fill="none" stroke="#3b6fd8" stroke-width="3" '
        f'stroke-dasharray="4 3"/>')
    badge(FX - 52, y - 24, letter, "#3b6fd8", 13)
text(FX + 40, TY["G"] + 70, "black probe stays on G", 13, 700, INK)
text(1080, 690, "red probe touches A, then B, then C", 13, 700, "#b42318", "end")
text(1080, 708, "(the screw heads on the FEMALE board)", 12, 500, MUTED, "end")

# ---------------------------------------------------------------- readings
ry = 930
text(40, ry, "Send me these four numbers", 20, 700)
rows = [
    ("A", "Red on V", "DC volts", "about 5 V", "The display's power. Under 4.5 V or over 5.5 V: stop."),
    ("B", "Red on D+", "DC volts", "about 3.3 V or about 5 V", "Idle serial sits high, so it reads near "
     "the logic level and may wobble a little."),
    ("C", "Red on D-", "DC volts", "about 3.3 V or about 5 V", "Same as B. The two lines can differ, "
     "since board and display each drive one."),
    ("D", "G to machine metal", "AC volts (V~)", "about 0 V", "Black on G, red on bare metal on the "
     "machine body. Anything over 1 V: stop."),
]
for i, (k, where, mode, expect, note) in enumerate(rows):
    y = ry + 30 + i * 64
    box(40, y, W - 80, 54, PANEL, LINE, 10)
    badge(70, y + 27, k, "#3b6fd8")
    text(100, y + 33, where, 15, 700)
    text(300, y + 33, mode, 14, 600, MUTED)
    text(450, y + 33, expect, 15, 700, "#1d4ed8")
    text(680, y + 33, note, 13, 500, MUTED)

# ---------------------------------------------------------------- what it means
dy = 1250
text(40, dy, "What the D+ and D- readings decide", 18, 700)
cards = [
    ("#ecfdf3", "#12b76a", "#05603a", "about 5 V", "That isolator is wired exactly as drawn."),
    ("#fffbeb", "#f5c26b", "#92400e", "about 3.3 V", "That isolator gets an AMS1117 regulator for VDD1."),
    ("#fef3f2", "#f97066", "#b42318", "0 V, negative, or over 5.5 V", "Stop and tell me. Don't connect "
     "the isolators."),
]
cx = 40
for bg, border, ink, title, body in cards:
    box(cx, dy + 18, 500, 86, bg, border, 12)
    text(cx + 20, dy + 52, title, 17, 700, ink)
    text(cx + 20, dy + 80, body, 14, 500, ink)
    cx += 520
text(40, dy + 150, "Also send a photo of one isolator board, both sides, so I can check its pin "
     "labels against the wiring diagram.", 14, 600, MUTED)

add("</svg>")
Path(__file__).with_name("step_a.svg").write_text("\n".join(out))
