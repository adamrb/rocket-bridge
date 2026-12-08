#!/usr/bin/env python3
"""Write bridge-board.kicad_sch from the netlist in this file.

The schematic is drawn "by label": every pin carries the name of its net, and
pins with the same name are connected. No wires. It is laid out in blocks so
it can be read, and KiCad's ERC and netlist export work on it as on any other
schematic. Change the circuit here and run build.sh; don't edit the
.kicad_sch by hand.

Runs inside the kicad/kicad:9.0 image (needs its symbol libraries).
"""

import uuid
from pathlib import Path

from sexp import Sym, dump, find, first, parse

SYMDIR = Path("/usr/share/kicad/symbols")
HERE = Path(__file__).parent
PROJECT = "bridge-board"
NS = uuid.UUID("6f0a4e0e-7d0f-4c59-9a55-0f5f7d3f1a11")


def uid(*key):
    """Stable ids, so a rebuild changes only what changed."""
    return str(uuid.uuid5(NS, "/".join(str(k) for k in key)))


ROOT = uid("root")
PROJECT_LIBS = {"bridge"}  # symbol libraries kept in this folder, for parts KiCad has no symbol for

# ------------------------------------------------------------------ library
_libs = {}


def lib_symbol(lib, name):
    """The library symbol, flattened if it extends another one."""
    if lib not in _libs:
        # A library file next to this script (bridge.kicad_sym) wins over KiCad's own.
        src = HERE / f"{lib}.kicad_sym" if lib in PROJECT_LIBS else SYMDIR / f"{lib}.kicad_sym"
        _libs[lib] = {s[1]: s for s in find(parse(src.read_text()), "symbol")}
    sym = _libs[lib][name]
    ext = first(sym, "extends")
    if not ext:
        return sym
    base = _libs[lib][ext[1]]
    out = [Sym("symbol"), name]
    out += [x for x in base[2:] if isinstance(x, list) and x[0] not in ("property", "symbol")]
    out += find(sym, "property")
    for unit in find(base, "symbol"):
        out.append([Sym("symbol"), name + unit[1][len(base[1]):]] + unit[2:])
    return out


def pins_of(sym):
    """[(number, name, x, y, rot, unit)] with library coordinates (y up)."""
    res = []
    for unit in find(sym, "symbol"):
        u = int(unit[1].rsplit("_", 2)[1])
        for p in find(unit, "pin"):
            at = first(p, "at")
            res.append((first(p, "number")[1], first(p, "name")[1], float(at[1]), float(at[2]), int(float(at[3])), u,
                        str(p[1])))
    return res


# ------------------------------------------------------------------ sheet
items = []      # everything placed on the sheet
used_libs = {}  # "Lib:Name" -> flattened symbol
bom = []        # (ref, value, footprint, lib_id)
nets = {}       # net -> [(ref, pin)]
FONT = [Sym("font"), [Sym("size"), 1.27, 1.27]]


def effects(justify=None, hide=False, size=1.27, bold=False):
    font = [Sym("font"), [Sym("size"), size, size]] + ([[Sym("bold"), Sym("yes")]] if bold else [])
    e = [Sym("effects"), font]
    if justify:
        e.append([Sym("justify")] + [Sym(j) for j in justify.split()])
    if hide:
        e.append([Sym("hide"), Sym("yes")])
    return e


def text(x, y, s, size=2.0, bold=False):
    items.append([Sym("text"), s, [Sym("exclude_from_sim"), Sym("no")], [Sym("at"), x, y, 0],
                  effects("left bottom", size=size, bold=bold), [Sym("uuid"), uid("text", x, y, s)]])


def label(net, x, y, pin_rot, key):
    # The pin runs from (x, y) towards the body; the label goes the other way.
    angle, just = {0: (180, "right bottom"), 180: (0, "left bottom"), 90: (270, "right bottom"),
                   270: (90, "left bottom")}[pin_rot]
    items.append([Sym("label"), net, [Sym("at"), x, y, angle], effects(just), [Sym("uuid"), uid("label", key)]])


def part(ref, lib_id, value, x, y, conn, footprint="", note=None):
    """Place a symbol at (x, y) and name the net on each pin.

    conn maps a pin number, or a pin name (for every pin of that name), to a
    net. A pin left out gets a no-connect mark; None means "leave it alone".
    """
    x, y = round(x / 2.54) * 2.54, round(y / 2.54) * 2.54  # pins must sit on the connection grid
    lib, name = lib_id.split(":")
    sym = lib_symbol(lib, name)
    used_libs[lib_id] = sym
    pins = pins_of(sym)
    props = {p[1]: p[2] for p in find(sym, "property")}
    footprint = footprint or props.get("Footprint", "")
    units = sorted({p[5] for p in pins if p[5] > 0}) or [1]
    top = max(p[3] for p in pins) if pins else 0
    for u in units:
        ox = x + (u - 1) * 30.48  # extra units (power) go to the right
        s = [Sym("symbol"), [Sym("lib_id"), lib_id], [Sym("at"), ox, y, 0], [Sym("unit"), u],
             [Sym("exclude_from_sim"), Sym("no")], [Sym("in_bom"), Sym("yes")], [Sym("on_board"), Sym("yes")],
             [Sym("dnp"), Sym("no")], [Sym("uuid"), uid("sym", ref, u)]]
        small = len(pins) <= 2
        rx, ry = (ox + 2.0, y - 1.0) if small else (ox - 2.54, y - top - 3.0)
        vx, vy = (ox + 2.0, y + 1.5) if small else (ox - 2.54, y - top - 0.6)
        if lib == "power":
            s.append([Sym("property"), "Reference", ref, [Sym("at"), ox, y, 0], effects(hide=True)])
            s.append([Sym("property"), "Value", value, [Sym("at"), ox, y - 3.5, 0], effects()])
        else:
            s.append([Sym("property"), "Reference", ref, [Sym("at"), rx, ry, 0], effects("left")])
            s.append([Sym("property"), "Value", value, [Sym("at"), vx, vy, 0], effects("left")])
        s.append([Sym("property"), "Footprint", footprint, [Sym("at"), ox, y, 0], effects(hide=True)])
        s.append([Sym("property"), "Datasheet", props.get("Datasheet", ""), [Sym("at"), ox, y, 0], effects(hide=True)])
        s.append([Sym("property"), "Description", props.get("Description", ""), [Sym("at"), ox, y, 0],
                  effects(hide=True)])
        if LCSC.get(ref, ("",))[0]:
            s.append([Sym("property"), "LCSC", LCSC[ref][0], [Sym("at"), ox, y, 0], effects(hide=True)])
        for num, pname, px, py, rot, pu, ptype in pins:
            if pu not in (0, u):
                continue
            s.append([Sym("pin"), num, [Sym("uuid"), uid("pin", ref, num)]])
        s.append([Sym("instances"), [Sym("project"), PROJECT,
                                     [Sym("path"), "/" + ROOT, [Sym("reference"), ref], [Sym("unit"), u]]]])
        items.append(s)
        done = set()
        for num, pname, px, py, rot, pu, ptype in pins:
            if pu not in (0, u):
                continue
            net = conn.get(num, conn.get(pname, "__NC__"))
            sx, sy = round(ox + px, 4), round(y - py, 4)
            if net is None or ptype == "no_connect":
                continue
            if net == "__NC__":
                if (sx, sy) not in done:
                    items.append([Sym("no_connect"), [Sym("at"), sx, sy], [Sym("uuid"), uid("nc", ref, num)]])
                done.add((sx, sy))
                continue
            nets.setdefault(net, []).append((ref, num))
            if (sx, sy, net) not in done:
                label(net, sx, sy, rot, (ref, num))
            done.add((sx, sy, net))
    unknown = set(conn) - {p[0] for p in pins} - {p[1] for p in pins}
    assert not unknown, f"{ref}: no such pin {unknown}"
    if lib != "power":
        bom.append((ref, value, footprint, lib_id))
    if note:
        text(x - 2.54, y - top - 6.0, note, 1.27)


# What to buy, for an assembler that sources by manufacturer part number (PCBWay turnkey).
# ref: (manufacturer, part number, LCSC number, note). Where a number was not read off a
# datasheet or a distributor page it says "unconfirmed".
# Sources, 2026-12-04: the parts check against datasheets and JLCPCB's part pages; TI, Diodes,
# Espressif, GCT, HRO, JST, C&K and Alps datasheets; the jlcsearch.tscircuit.com mirror.
PARTS = {
    "U1": ("Diodes Inc", "AP2112K-3.3TRG1", "C51118", ""),
    "U2": ("Texas Instruments", "ISO7762DWR", "C5216456", "exactly this one: the plain part, never ISO7762F (its outputs default low)"),
    "U3": ("Texas Instruments", "SN74LVC1G17DBVR", "C7836", "LCSC stock 1 on the mirror; C19829662 is the same number, maker not read"),
    "U4": ("Texas Instruments", "SN74LVC1G3157DBVR", "C10426", ""),
    "U5": ("Diodes Inc", "AP7361C-33E-13", "C500795",
           "exactly this one: the -33ER has the pins reversed and must not be substituted"),
    "U6": ("Espressif", "ESP32-S3-WROOM-1-N16R8", "C2913202", ""),
    "U7": ("Texas Instruments", "TPS25821DSSR", "C2861545", "WSON-12 3x2 mm; LCSC showed it out of stock on 2026-12-04"),
    "U8": ("STMicroelectronics", "USBLC6-2SC6", "C7519", ""),
    "D6": ("Nexperia", "BAT54S,215", "C47546", "any BAT54S in SOT-23 will do"),
    "J1": ("GCT", "USB1046-GF-0190-L-B-A", "C6307429", "GCT marks it not recommended for new designs; fine for one board"),
    "J2": ("GCT", "USB1046-GF-0190-L-B-A", "C6307429", "as J1"),
    "J3": ("Korean Hroparts Elec", "TYPE-C-31-M-12", "C165948", "solder the four shell stakes"),
    "J4": ("Korean Hroparts Elec", "TYPE-C-31-M-12", "C165948", "solder the four shell stakes"),
    "J5": ("JST", "SM04B-SRSS-TB(LF)(SN)", "C160404", ""),
    "J6": ("JST", "SM04B-SRSS-TB(LF)(SN)", "C160404", ""),
    "J7": ("JST", "S4B-PH-SM4-TB(LF)(SN)", "C265102", ""),
    "J8": ("Wurth Elektronik", "61300311021", "", "right-angle 1x3 pin header, 2.54 mm; any equivalent. Through-hole: fit it"),
    "J9": ("Wurth Elektronik", "61301211021", "", "right-angle 1x12 pin header, 2.54 mm; any equivalent. Through-hole: fit it"),
    "SW1": ("C&K", "JS202011JCQN", "C221665", ""),
    "SW2": ("Alps Alpine", "SKRTLAE010", "C110293", "side push"),
    "SW3": ("Alps Alpine", "SKRTLAE010", "C110293", "side push"),
    "F1": ("RUILON", "SMD1812P300TF/16", "C702820", "3 A hold, 16 V"),
    "D5": ("any", "B5819W", "C8598", "SOD-123 Schottky, 1 A 40 V"),
    "D1": ("XINGLIGHT", "XL-1608UGC-04", "C965804", "green"),
    "D2": ("XINGLIGHT", "XL-1608UOC-06", "C965800", "orange"),
    "D3": ("XINGLIGHT", "XL-1608UGC-04", "C965804", "green"),
    "D4": ("Hubei KENTO", "KT-0603R", "C2286", "red; any red 0603 LED"),
}
# Resistors: Uniroyal 0603, 1 %. The part numbers follow the series pattern 0603WAF<value>T5E;
# the LCSC numbers marked "" were not looked up.
RES = {"100R": ("0603WAF1000T5E", "C22775"), "330R": ("0603WAF3300T5E", ""), "470R": ("0603WAF4700T5E", ""),
       "1k": ("0603WAF1001T5E", "C21190"), "2k2": ("0603WAF2201T5E", "C4190"), "5k1": ("0603WAF5101T5E", "C23186"),
       "10k": ("0603WAF1002T5E", "C25804"), "12k": ("0603WAF1202T5E", ""), "20k": ("0603WAF2002T5E", "C4184"),
       "100k": ("0603WAF1003T5E", "C25803"), "120k": ("0603WAF1203T5E", "")}
# Capacitors: value -> (maker, part number, LCSC, what it has to be).
CAP = {"100n": ("Samsung", "CL10B104KB8NNNC", "C14663", "0603 X7R 50 V"),
       "220n": ("Samsung", "CL10B224KO8NNNC", "", "0603 X7R 16 V 10 %"),
       "1u": ("Samsung", "CL10A105KB8NNNC", "C15849", "0603 X5R 50 V"),
       "2u2": ("Yageo", "CC0805KKX5R9BB225", "C326581", "0805 X5R or X7R, 10 V or more"),
       "4u7": ("Samsung", "CL21A475KAQNNNE", "C1779", "0805 X5R 25 V (16 V or more needed)"),
       "10u": ("Samsung", "CL21A106KAYNNNE", "C15850", "0805 X5R 25 V"),
       "22u": ("Samsung", "CL21A226MAQNNNE", "C45783", "0805 X5R 25 V (10 V or more needed)")}


def part_info(ref, value):
    if ref in PARTS:
        return PARTS[ref]
    if ref.startswith("JP"):
        return ("", "", "", "no part: solder jumper, leave open")
    if ref.startswith("TP"):
        return ("", "", "", "no part: bare pad")
    if ref[0] == "R" and value == "100k 0.5%":
        return ("Yageo", "RT0603DRE07100KL", "", "0603 thin film, 0.5 %, 100 ppm or better: sets U7's current limit and CC currents")
    if ref[0] == "R":
        mpn, lcsc = RES[value]
        return ("Uniroyal", mpn, lcsc, "0603 1 %; any equivalent" + ("" if lcsc else "; LCSC number not looked up"))
    if ref[0] == "C":
        mk, mpn, lcsc, what = CAP[value]
        return (mk, mpn, lcsc, what + "; any equivalent")
    raise KeyError(ref)


LCSC = {ref: (v[2], v[3]) for ref, v in PARTS.items()}

R0603, C0603, C0805 = ("Resistor_SMD:R_0603_1608Metric", "Capacitor_SMD:C_0603_1608Metric",
                       "Capacitor_SMD:C_0805_2012Metric")
LED0603 = "LED_SMD:LED_0603_1608Metric"
_counts = {}


def auto(prefix):
    _counts[prefix] = _counts.get(prefix, 0) + 1
    return f"{prefix}{_counts[prefix]}"


def R(value, a, b, x, y):
    part(auto("R"), "Device:R", value, x, y, {"1": a, "2": b}, R0603)


def C(value, a, b, x, y, fp=C0603):
    part(auto("C"), "Device:C", value, x, y, {"1": a, "2": b}, fp)


def TP(net, x, y):
    part(auto("TP"), "Connector:TestPoint", net, x, y, {"1": net}, "TestPoint:TestPoint_Pad_D1.5mm")


def flag(net, x, y):
    part(auto("#FLG"), "power:PWR_FLAG", "PWR_FLAG", x, y, {"1": net})


def row(x, y, parts, pitch=10.16):
    for i, (kind, value, a, b) in enumerate(parts):
        (R if kind == "R" else C)(value, a, b, x + i * pitch, y) if kind in "RC" else C(value, a, b, x + i * pitch, y,
                                                                                         C0805)


# ================================================================== circuit
# Net names: *_M is the machine side of the isolation barrier. Nothing but U2
# joins the two sides.
text(20, 14, "Rocket R58 bridge board, rev C (draft)", 4.0, True)
text(20, 20, "Drawn by label: pins that carry the same net name are connected. Generated by gen_sch.py.", 1.8)

# ------------------------------------------------------------ machine side
text(20, 32, "MACHINE SIDE: powered by the machine's 5 V on the display cable", 2.5, True)

part("J1", "Connector:USB_A", "USB-A socket: MACHINE", 40, 60,
     {"1": "5V_M", "2": "BRD_DM", "3": "DP_M", "4": "GND_M", "5": "SHLD_M"},
     "Connector_USB:USB_A_Receptacle_GCT_USB1046",
     note="To the machine's display socket, with a USB A-to-A cable")
part("J2", "Connector:USB_A", "USB-A socket: DISPLAY", 40, 105,
     {"1": "5V_M", "2": "DISP_DM", "3": "DP_M", "4": "GND_M", "5": "SHLD_M"},
     "Connector_USB:USB_A_Receptacle_GCT_USB1046",
     note="The stock display cable plugs in here. 5 V, D+ and GND go straight through.")
flag("5V_M", 75, 50)
flag("GND_M", 85, 50)

text(100, 40, "3.3 V for the machine side (D- is a 3.3 V line)", 1.8, True)
part("U1", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3", 120, 60,
     {"1": "5V_M", "3": "5V_M", "2": "GND_M", "5": "3V3_M"})
row(150, 60, [("C", "1u", "5V_M", "GND_M"), ("C", "1u", "3V3_M", "GND_M")])

text(100, 85, "Fail-safe D- switch: S low = display straight to the board (default), S high = the ESP is in line",
     1.8, True)
part("U4", "74xGxx:74LVC1G3157", "SN74LVC1G3157DBV", 120, 110,
     {"1": "TX_SW", "3": "DISP_DM", "4": "BRD_DM", "6": "MODE", "5": "3V3_M", "2": "GND_M"},
     "Package_TO_SOT_SMD:SOT-23-6",
     note="pin 3 (B1) connects to A while S is low, pin 1 (B2) while S is high")
row(185, 110, [("C", "100n", "3V3_M", "GND_M"), ("R", "100k", "3V3_M", "BRD_DM"), ("R", "470R", "TX_M", "TX_SW")])

text(100, 135, "Heartbeat detector: MODE goes high only after a sustained train of pulses on HB (about ten), and "
     "drops 0.2 to 0.3 s after they stop", 1.8, True)
# A diode pump: each rising edge of HB moves a little charge from C(pump) into C(res); R(bleed)
# drains it. One stray edge (the ESP32's power-up glitch, a switch bounce) moves RES by about a
# tenth of what the Schmitt buffer needs, so it can never put the ESP in line by itself.
row(105, 165, [("R", "1k", "HB_M", "HB_R"), ("C", "220n", "HB_R", "PUMP")])
part("D6", "Diode:BAT54S", "BAT54S", 140, 165, {"1": "GND_M", "3": "PUMP", "2": "RES"},
     "Package_TO_SOT_SMD:SOT-23", note="pin 1 anode, pin 2 cathode, pin 3 the middle")
row(165, 165, [("C2", "2u2", "RES", "GND_M"), ("R", "120k", "RES", "GND_M"), ("C", "100n", "3V3_M", "GND_M")])
part("U3", "74xGxx:74LVC1G17", "SN74LVC1G17DBV", 215, 165,
     {"2": "RES", "4": "MODE", "5": "3V3_M", "3": "GND_M"}, "Package_TO_SOT_SMD:SOT-23-5",
     note="Schmitt buffer (VT+ 2.1 V at most here): RES settles near 2.6 V while HB runs at 500 Hz")
part("SW1", "Switch:SW_Slide_DPDT", "AUTO / BYPASS", 262, 165,
     {"2": "RES", "1": "RES_DIS", "5": "BRD_DM", "4": "DISP_DM"},
     "Button_Switch_SMD:SW_DPDT_CK_JS202011JCQN",
     note="BYPASS: empties RES and joins the two D- pins with a metal contact")
R("100R", "RES_DIS", "GND_M", 290, 165)

text(100, 195, "D+ is a 5 V line: divide it down for the isolator input (4.8 V x 20/30 = 3.2 V)", 1.8, True)
row(105, 215, [("R", "10k", "DP_M", "DP_DIV"), ("R", "20k", "DP_DIV", "GND_M"), ("R", "100R", "DISP_DM", "DISP_IN"),
               ("R", "100R", "BRD_DM", "RB_IN")])

text(160, 195, "Lights", 1.8, True)
row(165, 215, [("R", "2k2", "5V_M", "LED_PWR_M"), ("R", "1k", "MODE", "LED_MODE")])
part("D1", "Device:LED", "green: machine 5 V", 195, 215, {"2": "LED_PWR_M", "1": "GND_M"}, LED0603)
part("D2", "Device:LED", "amber: ESP in line", 225, 215, {"2": "LED_MODE", "1": "GND_M"}, LED0603)

text(20, 240, "Test points, machine side", 1.8, True)
for i, n in enumerate(["5V_M", "3V3_M", "GND_M", "DP_M", "DISP_DM", "BRD_DM", "TX_M", "HB_M", "MODE", "RES"]):
    TP(n, 30 + i * 22, 262)

# ---------------------------------------------------------------- isolator
text(285, 32, "ISOLATION BARRIER", 2.5, True)
part("U2", "Isolator:ISO7762DW", "ISO7762DW", 310, 110,
     {"1": "3V3_M", "8": "GND_M", "2": "DP_DIV", "3": "DISP_IN", "4": "RB_IN", "5": "MODE",
      "6": "TX_M", "7": "HB_M",
      "16": "3V3", "9": "GND", "15": "ISO_DP", "14": "ISO_DISP", "13": "ISO_RB", "12": "ISO_MODE",
      "11": "ESP_TX", "10": "HB"},
     note="4 channels machine to ESP, 2 ESP to machine. Outputs go high when the other side is off.")
row(290, 160, [("C", "100n", "3V3_M", "GND_M"), ("C", "1u", "3V3_M", "GND_M")])
row(325, 160, [("C", "100n", "3V3", "GND"), ("C", "1u", "3V3", "GND")])
# Series resistors: if firmware ever drives one of these pins as an output, nothing is harmed.
row(350, 160, [("R", "330R", "ISO_DP", "RX_DP"), ("R", "330R", "ISO_DISP", "RX_DISP"),
               ("R", "330R", "ISO_RB", "RX_RB"), ("R", "330R", "ISO_MODE", "MODE_S")], pitch=7.62)
text(285, 185, "A: D+ (board to display)   B: display's D-   C: D- as the board sees it   D: switch state", 1.5)
text(285, 190, "E: ESP's replies to the board   F: heartbeat", 1.5)

# ---------------------------------------------------------------- ESP side
text(370, 32, "ESP SIDE: powered by its own USB-C charger", 2.5, True)

part("J3", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C: POWER IN", 385, 70,
     {"VBUS": "VBUS_IN", "CC1": "CC1_IN", "CC2": "CC2_IN", "GND": "GND", "SHIELD": "GND"},
     "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12", note="5 V charger, 3 A. Power only.")
row(425, 60, [("R", "5k1", "CC1_IN", "GND"), ("R", "5k1", "CC2_IN", "GND")])
# The CC voltage tells a sink what the charger can give (about 0.4 V default, 0.9 V 1.5 A, 1.7 V 3 A).
# The ESP32 reads half of it (the lower 100k of each divider is with the late additions at the
# end of this file), so its ADC pin never sits between 1.4 and 2.0 V while the chip starts.
row(425, 95, [("R", "100k", "CC1_IN", "CC1_SNS"), ("R", "100k", "CC2_IN", "CC2_SNS")])
part("F1", "Device:Polyfuse", "3A hold", 455, 60, {"1": "VBUS_IN", "2": "+5V"}, "Fuse:Fuse_1812_4532Metric")
flag("VBUS_IN", 470, 50)
flag("+5V", 480, 50)
flag("GND", 490, 50)

text(505, 40, "3.3 V for the ESP side", 1.8, True)
text(425, 20, "Option, both open as built: run the ESP side from the machine's 5 V. Joins the two grounds, so the "
     "board is no longer isolated. Not for the tablet port.", 1.5)
part("JP3", "Jumper:SolderJumper_2_Open", "MACHINE PWR", 440, 30, {"1": "5V_M", "2": "5V_M_OPT"},
     "Jumper:SolderJumper-2_P1.3mm_Open_RoundedPad1.0x1.5mm")
part("D5", "Device:D_Schottky", "1 A Schottky", 475, 30, {"2": "5V_M_OPT", "1": "+5V"}, "Diode_SMD:D_SOD-123")
part("JP4", "Jumper:SolderJumper_2_Open", "MACHINE GND", 510, 30, {"1": "GND_M", "2": "GND"},
     "Jumper:SolderJumper-2_P1.3mm_Open_RoundedPad1.0x1.5mm")
part("U5", "Regulator_Linear:AP7361C-33E", "AP7361C-33E", 520, 60, {"1": "+5V", "3": "3V3", "2": "GND"},
     note="1 A, stable with ceramic capacitors")
# 2.2 uF here (the AP7361C asks for at least 1 uF), 4.7 uF and 100 nF at U7: 7.0 uF in all, 7.7 uF
# with every part 10 % high. A Type-C sink may show the charger 10 uF at most.
row(550, 60, [("C2", "2u2", "+5V", "GND"), ("C2", "22u", "3V3", "GND")])

text(370, 110, "Tablet port: a Type-C source that runs itself. 5 V (1.5 A) appears only while a device is attached.",
     1.8, True)
part("J4", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C: TABLET", 385, 150,
     {"VBUS": "VBUS_TAB", "CC1": "CC1_TAB", "CC2": "CC2_TAB", "D+": "TAB_DP", "D-": "TAB_DM", "GND": "GND",
      "SHIELD": "GND"},
     "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     note="CC1 and CC2 go straight to the controller")
# TPS25821 (TI SLVSE24C): watches CC, switches VBUS on when a sink's Rd appears and off (with a
# discharge) when it goes, advertises 1.5 A with CHG high, limits at 1.7 A. EN low = everything off.
row(425, 140, [("R", "100k 0.5%", "TAB_REF", "GND"), ("R", "10k", "3V3", "nTAB_SINK")])
_counts["R"] += 2  # R22 and R23 were the rev B CC sense resistors: the numbers stay unused
part("U7", "bridge:TPS25821DSS", "TPS25821DSSR", 468, 143,
     {"1": "+5V", "2": "+5V", "3": "+5V", "4": "TAB_EN", "5": "nTAB_FLT", "6": "nTAB_SINK", "8": "TAB_REF",
      "9": "CC1_TAB", "11": "CC2_TAB", "12": "VBUS_TAB", "10": "GND", "13": "GND"},
     note="CHG tied high: advertise 1.5 A. POL is not used (USB 2.0 only).")
row(505, 140, [("C2", "4u7", "+5V", "GND"), ("C2", "4u7", "VBUS_TAB", "GND"), ("R", "10k", "TAB_EN", "GND"),
               ("R", "10k", "3V3", "nTAB_FLT")])
part("U8", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", 440, 185,
     {"1": "TAB_DP", "6": "TAB_DP", "3": "TAB_DM", "4": "TAB_DM", "5": "+5V", "2": "GND"},
     note="Pin 5 is the clamp rail: on +5V, not on the switched VBUS, so the ESP32's USB pull-up cannot feed the port")
text(465, 185, "The ESP32's USB goes only to this port: tablet data, or a computer for the first flash.", 1.5)

text(370, 215, "ESP32-S3 (GPIO4, 5 and 6 as in the jumper build; the board needs its own firmware config)", 1.8, True)
part("U6", "RF_Module:ESP32-S3-WROOM-1", "ESP32-S3-WROOM-1-N16R8", 410, 265,
     {"2": "3V3", "GND": "GND", "3": "EN", "27": "BOOT",
      "4": "ESP_TX", "5": "RX_DISP", "6": "RX_DP", "7": "RX_RB", "8": "TAB_EN", "9": "MODE_S",
      "10": "SDA", "11": "SCL", "13": "TAB_DM", "14": "TAB_DP", "23": "HB", "31": "nTAB_FLT",
      "37": "TXD0", "36": "RXD0", "35": "LED_ST",
      "17": "CC1_SNS", "18": "CC2_SNS",
      "39": "nTAB_SINK", "38": "IO2",
      "12": "IO8", "19": "IO11", "20": "IO12", "21": "IO13", "22": "IO14", "32": "IO39", "33": "IO40",
      "34": "IO41"},
     note="IO35 to IO37 belong to the module's own memory: left alone")
row(460, 235, [("C", "100n", "3V3", "GND"), ("C2", "10u", "3V3", "GND"), ("R", "10k", "3V3", "EN"),
               ("C", "1u", "EN", "GND"), ("R", "10k", "3V3", "BOOT"), ("R", "10k", "HB", "GND"),
               ("R", "2k2", "3V3", "SDA"), ("R", "2k2", "3V3", "SCL")])
SIDE_BTN = "Button_Switch_SMD:SW_Push_1P1T-MP_NO_Horizontal_Alps_SKRTLAE010"  # pressed from the board edge
part("SW2", "Switch:SW_Push", "RESET", 470, 275, {"1": "EN", "2": "GND"}, SIDE_BTN)
part("SW3", "Switch:SW_Push", "BOOT", 500, 275, {"1": "BOOT", "2": "GND"}, SIDE_BTN)
row(525, 275, [("R", "2k2", "+5V", "LED_PWR"), ("R", "1k", "LED_ST", "LED_ST_A")], pitch=25.4)
part("D3", "Device:LED", "green: ESP power", 535, 290, {"2": "LED_PWR", "1": "GND"}, LED0603)
part("D4", "Device:LED", "red: status", 562, 290, {"2": "LED_ST_A", "1": "GND"}, LED0603)

text(470, 305, "Connectors", 1.8, True)
QW = {"1": "GND", "2": "3V3", "3": "SDA", "4": "SCL"}
part("J5", "Connector_Generic:Conn_01x04", "I2C (Qwiic)", 480, 325, QW,
     "Connector_JST:JST_SH_SM04B-SRSS-TB_1x04-1MP_P1.00mm_Horizontal")
part("J6", "Connector_Generic:Conn_01x04", "I2C (Qwiic): spare", 515, 325, QW,
     "Connector_JST:JST_SH_SM04B-SRSS-TB_1x04-1MP_P1.00mm_Horizontal")
part("J7", "Connector_Generic:Conn_01x04", "I2C on JST-PH: level sensor, 1 m cable", 550, 325, QW,
     "Connector_JST:JST_PH_S4B-PH-SM4-TB_1x04-1MP_P2.00mm_Horizontal")
part("J8", "Connector_Generic:Conn_01x03", "UART0: GND TX RX", 480, 355, {"1": "GND", "2": "TXD0", "3": "RXD0"},
     "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Horizontal",
     note="Fitted, right-angle, at the board edge: first flash and recovery")
part("J9", "Connector_Generic:Conn_01x12", "Expansion: screen (SPI), sensors", 520, 365,
     {"1": "3V3", "2": "+5V", "3": "GND", "4": "IO8", "5": "IO11", "6": "IO12", "7": "IO13", "8": "IO14", "9": "IO39",
      "10": "IO40", "11": "IO41", "12": "IO2"},
     "Connector_PinHeader_2.54mm:PinHeader_1x12_P2.54mm_Horizontal",
     note="Fitted, right-angle, at the board edge: an SPI e-ink panel plugs on with jumper leads")

text(370, 330, "Test points, ESP side", 1.8, True)
for i, n in enumerate(["+5V", "3V3", "GND", "RX_DP", "RX_DISP", "RX_RB", "ESP_TX", "HB", "MODE_S"]):
    TP(n, 375 + (i % 5) * 20, 352 + (i // 5) * 28)

# Late additions (rev C). They come last so that the resistors before them keep their numbers.
text(250, 215, "Rev C additions", 1.8, True)
text(250, 221, "Lower halves of the POWER IN CC dividers; a pull-up that holds the reply line idle in reset; 100n at U7 IN", 1.5)
row(255, 248, [("R", "100k", "CC1_SNS", "GND"), ("R", "100k", "CC2_SNS", "GND"), ("R", "10k", "3V3", "ESP_TX"),
               ("C", "100n", "+5V", "GND")])

# Late additions (rev D).
text(250, 262, "Rev D additions: 100n on each POWER IN sense line, at the module's pins", 1.5)
row(255, 285, [("C", "100n", "CC1_SNS", "GND"), ("C", "100n", "CC2_SNS", "GND")])

# ================================================================== output
single = {n: p for n, p in nets.items() if len(p) < 2}
assert not single, f"nets with one pin: {single}"

lib_syms = [Sym("lib_symbols")]
for lib_id, sym in sorted(used_libs.items()):
    lib_syms.append([Sym("symbol"), lib_id] + sym[2:])

sheet = [Sym("kicad_sch"), [Sym("version"), 20250114], [Sym("generator"), "rocket_bridge_gen"],
         [Sym("generator_version"), "9.0"], [Sym("uuid"), ROOT], [Sym("paper"), "A2"],
         [Sym("title_block"), [Sym("title"), "Rocket R58 bridge board"], [Sym("rev"), "D (draft)"],
          [Sym("comment"), 1, "Generated from gen_sch.py"]],
         lib_syms] + items + [[Sym("sheet_instances"), [Sym("path"), "/", [Sym("page"), "1"]]],
                              [Sym("embedded_fonts"), Sym("no")]]
(HERE / f"{PROJECT}.kicad_sch").write_text(dump(sheet) + "\n")

table = "(sym_lib_table\n  (version 7)\n" + "".join(
    '  (lib (name "%s")(type "KiCad")(uri "%s/%s.kicad_sym")(options "")(descr ""))\n'
    % (lib, "${KIPRJMOD}" if lib in PROJECT_LIBS else SYMDIR, lib)
    for lib in sorted({k.split(":")[0] for k in used_libs})) + ")\n"
(HERE / "sym-lib-table").write_text(table)
if not (HERE / f"{PROJECT}.kicad_pro").exists():
    (HERE / f"{PROJECT}.kicad_pro").write_text('{\n  "meta": {\n    "filename": "%s.kicad_pro",\n    "version": 3\n  }\n}\n' % PROJECT)

with open(HERE / "bom.csv", "w") as f:
    f.write("Reference,Value,Footprint,Manufacturer,MPN,LCSC,Note\n")
    for ref, value, fp, lib_id in sorted(bom, key=lambda b: (b[0].rstrip("0123456789"), int("".join(c for c in b[0] if c.isdigit()) or 0))):
        if not ref.startswith("TP"):
            mk, mpn, lcsc, note = part_info(ref, value)
            f.write(f'{ref},"{value}",{fp.split(":")[1]},"{mk}","{mpn}",{lcsc},"{note}"\n')
# The same list the way an assembler's quote form wants it: one line per part number, with the
# quantity. Column order from https://www.pcbway.com/assembly-file-requirements.html (turnkey).
groups = {}
for ref, value, fp, lib_id in bom:
    if ref.startswith(("TP", "JP")):
        continue
    mk, mpn, lcsc, note = part_info(ref, value)
    pkg = fp.split(":")[1]
    groups.setdefault((mk, mpn, value if ref[0] in "RC" else "", pkg, lcsc, note), []).append(ref)
def _order(refs):
    return sorted(refs, key=lambda r: (r.rstrip("0123456789"), int("".join(c for c in r if c.isdigit()) or 0)))
THT = ("PinHeader",)
with open(HERE / "bom-pcbway.csv", "w") as f:
    f.write("Line#,Quantity,Reference Designator,Part Number,Part Description,Package,Type,"
            "Manufacturer Name,Manufacturer Part Number,Distributor Part Number (LCSC)\n")
    rows = sorted(groups.items(), key=lambda kv: (_order(kv[1])[0].rstrip("0123456789"),
                                                  int("".join(c for c in _order(kv[1])[0] if c.isdigit()) or 0)))
    for i, ((mk, mpn, value, pkg, lcsc, note), refs) in enumerate(rows, 1):
        refs = _order(refs)
        first = next(b for b in bom if b[0] == refs[0])
        desc = (first[1] + ("; " + note if note else "")).replace('"', "'")
        kind = "Thru-hole" if pkg.startswith(THT) else "Hybrid" if pkg.startswith(("USB_", "SW_Push")) else "Surface mount"
        f.write(f'{i},{len(refs)},"{" ".join(refs)}","{mpn}","{desc}",{pkg},{kind},"{mk}","{mpn}",{lcsc}\n')

with open(HERE / "nets.txt", "w") as f:
    for n in sorted(nets):
        f.write(f"{n}: " + " ".join(f"{r}.{p}" for r, p in sorted(nets[n])) + "\n")
print(f"{len(bom)} parts, {len(nets)} nets")
