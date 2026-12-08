#!/usr/bin/env python3
"""Draw the board's block diagram (block.svg). Render with docs/render.js."""
from pathlib import Path

W, H = 1500, 800
FONT = "Inter, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif"
INK, MUTED, LINE = "#1f2328", "#667085", "#d0d5dd"
RED, BLUE, GREEN, ORANGE, GREY = "#b42318", "#1d4ed8", "#2f9e66", "#e8590c", "#98a2b3"
out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" font-family="{FONT}">',
       f'<rect width="{W}" height="{H}" fill="#ffffff"/>',
       '<defs>' + "".join(
           f'<marker id="a{i}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" '
           f'orient="auto-start-reverse"><path d="M 0 0 L 10 5 L 0 10 z" fill="{c}"/></marker>'
           for i, c in enumerate([INK, GREEN, ORANGE, GREY])) + '</defs>']
MARK = {INK: "a0", GREEN: "a1", ORANGE: "a2", GREY: "a3"}


def text(x, y, s, size=14, weight=400, fill=INK, anchor="middle"):
    out.append(f'<text x="{x}" y="{y}" font-size="{size}" font-weight="{weight}" fill="{fill}" '
               f'text-anchor="{anchor}">{s}</text>')


def box(x, y, w, h, title, lines=(), fill="#ffffff", stroke=LINE, tcol=INK):
    out.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="12" fill="{fill}" stroke="{stroke}" '
               f'stroke-width="2"/>')
    ty = y + h / 2 - 9 * len(lines) + 5
    text(x + w / 2, ty, title, 15, 700, tcol)
    for i, s in enumerate(lines):
        text(x + w / 2, ty + 19 * (i + 1), s, 12.5, 500, MUTED)


def arrow(pts, color=INK, both=False, dash=None, width=3):
    d = "M " + " L ".join(f"{x} {y}" for x, y in pts)
    extra = f' marker-start="url(#{MARK[color]})"' if both else ""
    dd = f' stroke-dasharray="{dash}"' if dash else ""
    out.append(f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{width}" stroke-linejoin="round"{dd} '
               f'marker-end="url(#{MARK[color]})"{extra}/>')


text(40, 46, "Rocket R58 bridge board: what is on it", 26, 700, INK, "start")
text(40, 74, "One board under the machine, between it and its display. Everything plugs in; nothing to solder.",
     15, 500, MUTED, "start")

# the board
out.append(f'<rect x="300" y="110" width="900" height="640" rx="18" fill="#fbfbfc" stroke="{INK}" stroke-width="2.5"/>')
out.append(f'<rect x="302" y="112" width="398" height="636" rx="16" fill="#fff7f5"/>')
out.append(f'<rect x="760" y="112" width="438" height="636" rx="16" fill="#f5f8ff"/>')
text(320, 140, "MACHINE SIDE", 13, 700, RED, "start")
text(320, 158, "runs on the machine's 5 V", 12, 500, MUTED, "start")
text(790, 140, "ESP SIDE", 13, 700, BLUE, "start")
text(790, 158, "runs on its own USB-C charger", 12, 500, MUTED, "start")
out.append(f'<line x1="730" y1="112" x2="730" y2="748" stroke="#d92d20" stroke-width="2.5" stroke-dasharray="10 8"/>')

# outside, left
box(40, 205, 190, 90, "Display", ["stock touch screen"], "#f6f7f9")
box(40, 455, 190, 90, "Machine", ["its display socket"], "#f6f7f9")
# outside, right
box(1270, 150, 190, 80, "USB-C charger", ["5 V, 3 A"], "#f6f7f9")
box(1270, 300, 190, 90, "Tablet", ["any USB-C tablet", "charges here"], "#f6f7f9")
box(1270, 470, 190, 80, "Tank level sensor", ["I2C, plug-in cable"], "#f6f7f9")
box(1270, 630, 190, 80, "Later", ["SPI e-ink panel, ..."], "#f6f7f9")

# machine side blocks
box(330, 215, 150, 70, "USB-A socket", ["display cable"])
box(330, 465, 150, 70, "USB-A socket", ["to the machine"])
box(530, 320, 150, 110, "Fail-safe switch", ["display's touches go", "straight to the", "machine by default"],
    "#ecfdf3", GREEN)
box(530, 480, 150, 90, "Heartbeat detector", ["no pulses for", "0.3 s = straight"], "#ecfdf3", GREEN)
box(330, 640, 150, 70, "3.3 V regulator", ["for this side"])
box(530, 640, 150, 70, "AUTO / BYPASS", ["slide switch"])
# isolator
box(690, 215, 80, 500, "", [], "#2b2f36", "#2b2f36")
text(730, 455, "ISOLATOR", 13, 700, "#ffffff")
text(730, 474, "one chip,", 11.5, 500, "#c0c6cf")
text(730, 490, "6 lines", 11.5, 500, "#c0c6cf")
# ESP side blocks
box(800, 300, 190, 190, "ESP32-S3", ["its own firmware config,", "GPIO4/5/6 as before", "", "listens to both lines,", "presses buttons,",
                                     "sends the heartbeat"], "#ffffff", BLUE)
box(1030, 155, 150, 70, "USB-C: power in", ["power only"])
box(1030, 310, 150, 70, "USB-C: tablet", ["Type-C source, 1.5 A"])
box(1030, 475, 150, 70, "I2C sockets x3", ["2 Qwiic, 1 JST-PH"])
box(1030, 635, 150, 70, "Expansion header", ["9 GPIO, plug-on leads"])
box(800, 635, 190, 70, "Buttons, lights,", ["test points, UART"])

# cables
arrow([(230, 250), (330, 250)], INK, both=True, width=4)
arrow([(230, 500), (330, 500)], INK, both=True, width=4)
arrow([(1270, 190), (1180, 190)], INK, width=4)
arrow([(1180, 345), (1270, 345)], INK, both=True, width=4)
arrow([(1180, 510), (1270, 510)], INK, both=True, width=4)
arrow([(1180, 670), (1270, 670)], GREY, both=True, width=3, dash="6 5")

# power, D+ straight through
arrow([(405, 285), (405, 465)], GREY, both=True, width=3)
text(398, 380, "5 V, ground and", 11.5, 500, MUTED, "end")
text(398, 396, "the machine's line", 11.5, 500, MUTED, "end")
text(398, 412, "to the display:", 11.5, 500, MUTED, "end")
text(398, 428, "straight through", 11.5, 700, MUTED, "end")
# D- : display -> switch -> machine
arrow([(480, 240), (605, 240), (605, 320)], GREEN)
text(545, 230, "touches", 12, 600, GREEN)
arrow([(530, 400), (500, 400), (500, 490), (480, 490)], GREEN)
# ESP path
arrow([(690, 345), (680, 345)], ORANGE)
arrow([(800, 345), (770, 345)], ORANGE)
arrow([(800, 525), (780, 525), (770, 525)], ORANGE)
arrow([(690, 525), (680, 525)], ORANGE)
arrow([(605, 480), (605, 430)], GREEN)
# listen lines
arrow([(770, 420), (800, 420)], GREY)
arrow([(680, 420), (690, 420)], GREY)
# power on ESP side
arrow([(1105, 225), (1105, 310)], GREY, width=3)
arrow([(1030, 190), (895, 190), (895, 300)], GREY, width=3)
arrow([(990, 395), (1010, 395), (1010, 345), (1030, 345)], INK, both=True)
arrow([(990, 460), (1010, 460), (1010, 510), (1030, 510)], INK, both=True)
arrow([(895, 490), (895, 600), (1105, 600), (1105, 635)], GREY, both=True, dash="6 5")

# legend
text(40, 640, "If the ESP is off, crashed", 13, 700, GREEN, "start")
text(40, 658, "or updating, the green path", 13, 700, GREEN, "start")
text(40, 676, "keeps the stock screen", 13, 700, GREEN, "start")
text(40, 694, "working like a plain cable.", 13, 700, GREEN, "start")
text(40, 730, "Orange: the ESP's replies to the", 13, 700, ORANGE, "start")
text(40, 748, "machine, and its heartbeat.", 13, 700, ORANGE, "start")
out.append("</svg>")
Path(__file__).with_name("block.svg").write_text("\n".join(out))
