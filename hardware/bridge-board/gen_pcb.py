#!/usr/bin/env python3
"""Lay out bridge-board.kicad_pcb from the netlist and the placement table here.

Two steps, with the autorouter in between (see build.sh):

    gen_pcb.py place    footprints, outline, rules -> bridge-board.kicad_pcb, route.dsn
    (Freerouting)       route.dsn -> route.ses
    gen_pcb.py finish   tracks from route.ses, ground pours, checks -> bridge-board.kicad_pcb

Runs inside the kicad/kicad:9.0 image (needs pcbnew and its footprint
libraries). Positions are in mm from the board's top left corner, seen from
the top; rotation is counter-clockwise as drawn.
"""

import json
import re
import sys
from pathlib import Path

import pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I

HERE = Path(__file__).parent
PROJECT = "bridge-board"
FPDIR = "/usr/share/kicad/footprints"
OX, OY = 100.0, 100.0  # where the board's corner sits on the KiCad sheet
W, H = 100.0, 55.0

# The isolation barrier: machine-side copper stays left of GAP[0], ESP-side
# copper right of GAP[1]. Only U2 and the two open solder jumpers span it.
GAP = (29.6, 32.4)
JP_Y = {"JP3": 9.0, "JP4": 12.5}

BUS = ["+5V", "VBUS_IN", "VBUS_TAB"]         # 1.0 mm: the charger-to-tablet path
POWER = ["5V_M", "3V3", "5V_M_OPT", "3V3_M"]  # 0.5 mm

# ref: (x, y, rotation, "F" or "B")
PLACE = {
    # ---- machine side: the two USB-A sockets on the left edge. GCT's drawing puts the
    # shell-stake slots 9.00 mm from the board edge; the slots are 3.55 mm from the origin.
    "J1": (5.45, 15.0, 270, "F"), "J2": (5.45, 33.0, 270, "F"),
    "U1": (20.0, 4.0, 0, "F"), "C1": (16.4, 3.05, 180, "F"), "C2": (23.6, 3.05, 0, "F"),
    "C7": (26.0, 15.7, 0, "F"), "C8": (22.7, 15.7, 0, "F"),
    "R6": (19.2, 18.83, 0, "F"), "R7": (22.3, 17.6, 0, "F"),
    "R8": (22.3, 20.09, 0, "F"), "R9": (19.2, 21.36, 0, "F"),
    "R2": (22.3, 23.91, 180, "F"), "R3": (19.2, 25.17, 180, "F"),
    "U4": (18.0, 28.5, 0, "F"), "C3": (22.0, 28.5, 0, "F"), "R1": (22.0, 30.3, 0, "F"),
    # the heartbeat detector
    "C4": (16.5, 33.0, 270, "F"), "D6": (17.3, 36.6, 90, "F"), "C5": (21.5, 37.54, 0, "F"),
    "R4": (21.3, 39.6, 0, "F"), "U3": (22.5, 34.3, 0, "F"), "C6": (26.6, 33.35, 0, "F"),
    "R11": (22.0, 42.8, 0, "F"), "D2": (25.4, 42.8, 180, "F"),
    "R10": (22.0, 45.0, 0, "F"), "D1": (25.4, 45.0, 180, "F"),
    "SW1": (13.0, 51.0, 0, "F"), "R5": (10.5, 46.9, 90, "F"),
    # ---- across the barrier
    "U2": (31.0, 22.0, 0, "F"),
    "JP3": (31.0, JP_Y["JP3"], 0, "F"), "JP4": (31.0, JP_Y["JP4"], 0, "F"), "D5": (36.2, JP_Y["JP3"], 180, "F"),
    # ---- ESP side: module at the top edge, antenna outwards
    "U6": (56.0, 12.8, 0, "F"),
    "C9": (35.65, 15.0, 90, "F"), "C10": (37.6, 15.0, 90, "F"),
    "R12": (38.6, 18.83, 0, "F"), "R13": (41.8, 20.09, 0, "F"),
    "R14": (38.6, 21.36, 0, "F"), "R15": (41.8, 22.64, 0, "F"),
    "R28": (38.8, 25.6, 180, "F"), "R35": (38.8, 27.4, 0, "F"),
    "C15": (44.6, 9.0, 180, "F"), "C16": (44.3, 7.2, 180, "F"), "C17": (36.5, 11.85, 0, "F"),
    "R26": (40.9, 7.7, 0, "F"),
    "R27": (67.6, 24.05, 180, "F"),
    "R32": (68.5, 13.89, 0, "F"), "D4": (71.7, 13.89, 180, "F"),
    "R29": (73.0, 18.6, 0, "F"), "R30": (73.0, 16.9, 0, "F"),
    # the tablet port: the USB pair comes straight down from the module to U8 and J4. HRO's
    # drawing puts the two locating pegs 5.79 mm from the board edge; they are 2.6 mm above the
    # footprint's origin, so the origin is 3.19 mm from the edge.
    "U8": (44.0, 42.8, 270, "F"), "J4": (44.0, H - 3.19, 0, "F"),
    # power: charger socket, fuse, the Type-C source controller and the 3.3 V regulator, close
    # together. U7 is turned so that IN faces the fuse and OUT and the CC pins face the socket.
    "J3": (61.0, H - 3.19, 0, "F"), "F1": (61.0, 42.9, 180, "F"),
    "U7": (52.2, 43.4, 180, "F"), "C13": (56.9, 42.6, 90, "F"), "C18": (54.0, 46.2, 0, "F"),
    "C14": (50.5, 47.3, 270, "F"), "R20": (50.6, 40.3, 0, "F"),
    "R21": (54.3, 40.8, 180, "F"), "R25": (54.3, 39.3, 180, "F"), "R24": (53.9, 48.0, 0, "F"),
    "U5": (66.5, 36.0, 0, "F"), "C11": (60.3, 33.7, 180, "F"), "C12": (60.3, 38.3, 180, "F"),
    "R31": (52.0, 37.3, 0, "F"), "D3": (55.2, 37.3, 180, "F"),
    "R18": (65.9, 42.3, 0, "F"), "R17": (65.9, 43.9, 0, "F"), "R16": (65.9, 45.5, 0, "F"),
    "R19": (69.1, 43.9, 0, "F"), "R33": (69.1, 42.3, 0, "F"), "R34": (69.1, 45.5, 0, "F"),
    # 100n on each POWER IN sense line, straight below the module's pads 17 and 18
    "C19": (51.2, 28.1, 270, "F"), "C20": (53.2, 28.1, 270, "F"),
    # side-push buttons at the bottom edge, plunger outwards: RESET left of the tablet socket,
    # BOOT between the two USB-C sockets
    "SW2": (35.6, 53.0, 0, "F"), "SW3": (52.5, 53.0, 0, "F"),
    # the two right-angle pin headers: plastic flush with the board edge (4.04 mm from the pad
    # row), pins sticking out over it. UART at the bottom edge, expansion on the right edge.
    "J8": (74.58, H - 4.04, 270, "F"), "J9": (W - 4.04, 4.0, 0, "F"),
    # I2C: the two Qwiic sockets at the bottom edge, the level-sensor socket on the right edge
    "J5": (80.6, H - 3.3, 0, "F"), "J6": (88.6, H - 3.3, 0, "F"), "J7": (W - 5.14, 41.0, 90, "F"),
}
# Test points are bare pads on the bottom, each with its net's name beside it.
TPS = {"TP1": (18.0, 9.0), "TP2": (25.0, 9.0), "TP3": (18.0, 13.0), "TP4": (25.0, 13.0),
       "TP5": (18.0, 31.0), "TP6": (25.0, 31.0), "TP7": (18.0, 39.5), "TP8": (25.0, 39.5),
       "TP9": (18.0, 43.5), "TP10": (25.0, 43.5),
       "TP11": (49.0, 34.5), "TP12": (55.0, 34.5), "TP13": (49.0, 38.5),
       "TP14": (35.3, 31.0), "TP15": (40.6, 31.0), "TP16": (35.3, 35.0), "TP17": (40.6, 35.0),
       "TP18": (35.3, 39.0), "TP19": (40.6, 39.0)}
for ref, (x, y) in TPS.items():
    PLACE[ref] = (x, y, 0, "B")

# H4 is 15 mm from the nearest corner of the antenna; the other three are in corners.
HOLES = [(3.5, 3.5), (3.5, 51.5), (W - 3.5, 51.5), (W - 10.0, 3.5)]
# Three fiducials in an L: two near the ends of the bottom edge, one near the top left corner.
# The copper dot of each (1 mm across) is at least 5.5 mm from every edge of the outline, and
# nothing else (track, via, pour, silk) comes within 1.5 mm of its centre.
FIDUCIALS = [(6.0, 47.2), (84.6, 45.0), (13.0, 6.2)]
SILK = [(19.5, 7.3, 0, "MACHINE"), (9.5, 42.4, 0, "DISPLAY"), (61.0, 40.15, 0, "POWER IN"),
        (37.4, 47.2, 0, "TABLET"), (W - 12.6, 41.0, 90, "LEVEL"), (84.6, 47.6, 0, "I2C"),
        (13.0, 54.1, 0, "AUTO / BYPASS"), (35.6, 50.3, 0, "RESET"), (52.5, 50.4, 0, "BOOT"),
        (31.0, 40.0, 90, "ISOLATION"), (11.5, 44.6, 0, "R58 bridge rev D"),
        (25.6, 9.0, 0, "MACH PWR"), (25.6, 12.5, 0, "MACH GND"),
        # the UART header's pins, left to right as seen from the top with the edge towards you
        (72.04, 47.3, 0, "UART"), (69.5, 48.8, 0, "RX"), (72.04, 48.8, 0, "TX"), (74.58, 48.8, 0, "G"),
        # the expansion header: each label sits level with its own pin (pin 1 at y = 4.0, 2.54 mm pitch)
        (W - 7.8, 20.5, 90, "EXPANSION"), (W - 7.0, 4.0, 0, "3V3"), (W - 7.0, 6.54, 0, "5V"),
        (W - 7.0, 9.08, 0, "GND"), (W - 7.0, 31.94, 0, "IO2")]

# The USB pair is laid by hand: two 0.2 mm tracks 0.2 mm apart, top layer only, from the
# module's pads 13 and 14 straight down to U8. No track may cross under it on the bottom.
PAIR_X = 44.0
# Where the autorouter may not put bottom-layer tracks: under the pair from the module's pads to
# U8, and under its last stretch into the socket. (Between the two, at y = 45.2 to 46.0, the
# hand-laid link from U8's clamp-rail pin crosses under D+: see u8_link.) pair_check() tests the real copper.
PAIR_KEEPOUT = [(43.3, 22.2, 44.7, 44.6), (44.7, 22.2, 48.1, 24.7), (42.95, 46.1, 45.05, 48.95)]


def P(x, y):
    return VECTOR2I(FromMM(OX + x), FromMM(OY + y))


def read_netlist():
    t = (HERE / f"{PROJECT}.net").read_text()
    comps = {}
    for m in re.finditer(r'\(comp \(ref "([^"]+)"\)\s*\(value "([^"]*)"\)\s*\(footprint "([^"]*)"\)', t):
        comps[m.group(1)] = (m.group(2), m.group(3))
    nets = {}
    for m in re.finditer(r'\(net \(code "\d+"\) \(name "([^"]+)"\)(.*?)(?=\(net \(code|\Z)', t, re.S):
        name = m.group(1).lstrip("/")
        if name.startswith("unconnected-"):
            continue
        for ref, pin in re.findall(r'\(node \(ref "([^"]+)"\) \(pin "([^"]+)"\)', m.group(2)):
            nets[(ref, pin)] = name
    return comps, nets


def is_machine(net):
    return net.endswith("_M") or net in ("DP_DIV", "DISP_IN", "RB_IN", "TX_SW", "MODE", "HB_R", "PUMP", "RES",
                                         "RES_DIS", "LED_MODE", "DISP_DM", "BRD_DM")


def rules(board, clearance=0.15):
    ds = board.GetDesignSettings()
    ds.SetCopperLayerCount(2)
    ds.m_MinClearance = FromMM(0.15)
    ds.m_TrackMinWidth = FromMM(0.15)
    ds.m_ViasMinSize = FromMM(0.5)
    ds.m_MinThroughDrill = FromMM(0.3)
    ds.m_CopperEdgeClearance = FromMM(0.3)
    for side in ("m_TentViasFront", "m_TentViasBack"):  # vias are covered by solder mask
        if hasattr(ds, side):
            setattr(ds, side, True)
    ns = ds.m_NetSettings
    d = ns.GetDefaultNetclass()
    d.SetClearance(FromMM(clearance))
    d.SetTrackWidth(FromMM(0.2))
    d.SetViaDiameter(FromMM(0.6))
    d.SetViaDrill(FromMM(0.3))
    for name, width, nets in (("Power", 0.5, POWER), ("Bus", 1.0, BUS)):
        p = pcbnew.NETCLASS(name)
        p.SetClearance(FromMM(clearance))
        p.SetTrackWidth(FromMM(width))
        p.SetViaDiameter(FromMM(0.8))
        p.SetViaDrill(FromMM(0.4))
        ns.SetNetclass(name, p)
        for n in nets:
            ns.SetNetclassPatternAssignment(n, name)


def write_project():
    """The same rules in the project file, where kicad-cli's DRC reads them."""
    pro = HERE / f"{PROJECT}.kicad_pro"
    j = json.loads(pro.read_text()) if pro.exists() else {}
    j.setdefault("meta", {"filename": f"{PROJECT}.kicad_pro", "version": 3})
    cls = {"bus_width": 12, "clearance": 0.15, "diff_pair_gap": 0.25, "diff_pair_via_gap": 0.25,
           "diff_pair_width": 0.2, "line_style": 0, "microvia_diameter": 0.3, "microvia_drill": 0.1,
           "name": "Default", "pcb_color": "rgba(0, 0, 0, 0.000)", "priority": 2147483647,
           "schematic_color": "rgba(0, 0, 0, 0.000)", "track_width": 0.2, "via_diameter": 0.6, "via_drill": 0.3,
           "wire_width": 6}
    power = dict(cls, name="Power", priority=1, track_width=0.5, via_diameter=0.8, via_drill=0.4)
    bus = dict(cls, name="Bus", priority=0, track_width=1.0, via_diameter=0.8, via_drill=0.4)
    j["net_settings"] = {"classes": [cls, power, bus], "meta": {"version": 4}, "net_colors": None,
                         "netclass_assignments": None,
                         "netclass_patterns": [{"netclass": "Power", "pattern": n} for n in POWER] +
                                              [{"netclass": "Bus", "pattern": n} for n in BUS]}
    board = j.setdefault("board", {})
    dsn = board.setdefault("design_settings", {})
    dsn["rules"] = {"min_clearance": 0.15, "min_connection": 0.0, "min_copper_edge_clearance": 0.3,
                    "min_hole_clearance": 0.25, "min_hole_to_hole": 0.25, "min_microvia_diameter": 0.2,
                    "min_microvia_drill": 0.1, "min_resolved_spokes": 1, "min_silk_clearance": 0.0,
                    "min_text_height": 0.6, "min_text_thickness": 0.08, "min_through_hole_diameter": 0.3,
                    "min_track_width": 0.15, "min_via_annular_width": 0.1, "min_via_diameter": 0.5,
                    "solder_mask_to_copper_clearance": 0.0, "use_height_for_length_calcs": True}
    # Things that are choices, not faults, on this board. The two footprint checks stay off because
    # three library footprints are changed on purpose here: the module's ground-pad vias are removed,
    # the USB-C front shell slots are lengthened to HRO's drawing, and the fitted flags are set.
    dsn["rule_severities"] = {"silk_over_copper": "ignore", "silk_overlap": "ignore", "silk_edge_clearance": "ignore",
                              "lib_footprint_issues": "ignore", "lib_footprint_mismatch": "ignore",
                              "text_height": "ignore", "text_thickness": "ignore"}
    pro.write_text(json.dumps(j, indent=2) + "\n")
    libs = {fp.split(":")[0] for _, fp in read_netlist()[0].values()} | {"MountingHole", "Fiducial"}
    table = "(fp_lib_table\n  (version 7)\n" + "".join(
        f'  (lib (name "{lib}")(type "KiCad")(uri "{FPDIR}/{lib}.pretty")(options "")(descr ""))\n'
        for lib in sorted(libs)) + ")\n"
    (HERE / "fp-lib-table").write_text(table)


def text(board, x, y, rot, s, size=1.0, layer=pcbnew.F_SilkS):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(s)
    t.SetPosition(P(x, y))
    t.SetTextAngleDegrees(rot)
    t.SetLayer(layer)
    t.SetTextSize(VECTOR2I(FromMM(size), FromMM(size)))
    t.SetTextThickness(FromMM(max(0.15, size * 0.15)))  # 0.15 mm is the fab's thinnest legend stroke
    if layer == pcbnew.B_SilkS:
        t.SetMirrored(True)
    board.Add(t)


def rule_area(board, x0, y0, x1, y1, name, layers=None, vias=False, pours=False):
    z = pcbnew.ZONE(board)
    z.SetIsRuleArea(True)
    z.SetZoneName(name)
    if layers is None:
        z.SetLayerSet(pcbnew.LSET.AllCuMask())
    else:
        ls = pcbnew.LSET()
        for layer in layers:
            ls.AddLayer(layer)
        z.SetLayerSet(ls)
    z.SetDoNotAllowTracks(True)
    z.SetDoNotAllowVias(not vias)
    z.SetDoNotAllowCopperPour(not pours)
    z.SetDoNotAllowPads(False)
    z.SetDoNotAllowFootprints(False)
    o = z.Outline()
    o.NewOutline()
    for x, y in [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]:
        o.Append(FromMM(OX + x), FromMM(OY + y))
    board.Add(z)


def pour(board, net, layer, pts):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer)
    z.SetNet(board.FindNet(net))
    z.SetZoneName(f"{net} pour")
    z.SetLocalClearance(FromMM(0.3))
    z.SetMinThickness(FromMM(0.25))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
    z.SetThermalReliefGap(FromMM(0.3))
    z.SetThermalReliefSpokeWidth(FromMM(0.4))
    z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    o = z.Outline()
    o.NewOutline()
    for x, y in pts:
        o.Append(FromMM(OX + x), FromMM(OY + y))
    board.Add(z)


def pad_xy(board, ref, num):
    fp = board.FindFootprintByReference(ref)
    for pad in fp.Pads():
        if pad.GetNumber() == num:
            p = pad.GetPosition()
            return round(ToMM(p.x) - OX, 4), round(ToMM(p.y) - OY, 4)
    raise KeyError((ref, num))


def usb_pair(board):
    """The hand-laid part of the USB pair, as (net, width, [points]) and one ground via.

    From the module's pads 13 (D-) and 14 (D+) west to the pair's line, straight down side by
    side, and spreading round U8's ground pin into its two top pins. U8 passes each line
    through to its bottom pins, where the autorouter takes it on to the socket.
    """
    dm, dp = pad_xy(board, "U6", "13"), pad_xy(board, "U6", "14")
    um, up, ug = pad_xy(board, "U8", "3"), pad_xy(board, "U8", "1"), pad_xy(board, "U8", "2")
    assert um[0] < ug[0] < up[0] and abs(um[1] - up[1]) < 0.01, f"U8 is not the way round the pair expects: {um} {ug} {up}"
    assert dm[1] < dp[1], "module pads 13/14 are not where the pair expects"
    xm, xp = PAIR_X - 0.2, PAIR_X + 0.2
    via_y = um[1] - 0.66 - 0.55          # above the top edge of U8's ground pad
    y_spread = via_y - 0.5               # where the two lines reach U8's pin columns
    y_split = y_spread - (xm - um[0])    # 45 degrees
    segs = [
        ("TAB_DM", 0.2, [dm, (xm + 0.5, dm[1]), (xm, dm[1] + 0.5), (xm, y_split), (um[0], y_spread), um]),
        ("TAB_DP", 0.2, [dp, (xp + 0.5, dp[1]), (xp, dp[1] + 0.5), (xp, y_split), (up[0], y_spread), up]),
        ("GND", 0.3, [(ug[0], via_y), ug]),
        # U8 joins each line's two pins inside; the same join in copper, under its body
        ("TAB_DM", 0.2, [um, pad_xy(board, "U8", "4")]),
        ("TAB_DP", 0.2, [up, pad_xy(board, "U8", "6")]),
    ]
    # From U8's bottom pins to the socket. Its pads alternate D- D+ D- D+ (B7 A6 A7 B6): each
    # line drops onto its outer pad, D+ reaches its inner pad round the top of D-'s inner pad,
    # and D- reaches its inner pad round the bottom of D+'s, just behind the pad row.
    sm, sp = pad_xy(board, "U8", "4"), pad_xy(board, "U8", "6")
    b7, a6, a7, b6 = (pad_xy(board, "J4", n) for n in ("B7", "A6", "A7", "B6"))
    assert b7[0] < a6[0] < a7[0] < b6[0] and sm[0] < b7[0] and sp[0] > b6[0], "J4's data pads are not as expected"
    top, bot = b7[1] - 0.725 - 0.37, b7[1] + 0.725 + 0.28
    yk = top - 0.4
    segs += [
        ("TAB_DM", 0.2, [sm, (sm[0], yk - (b7[0] - sm[0])), (b7[0], yk), b7, (b7[0], bot), (a7[0], bot), a7]),
        ("TAB_DP", 0.2, [sp, (sp[0], yk - (sp[0] - b6[0])), (b6[0], yk), b6]),
        ("TAB_DP", 0.2, [a6, (a6[0], top), (b6[0], top)]),
    ]
    return segs, (ug[0], via_y)


def heartbeat(board):
    """HB from the module's pad 23 to its pull-down, by hand: the autorouter kept giving up on it.

    Down from the pad to a via, then on the bottom: west below the module, north under the
    module's body (east of its left pad column), west again under pad 12, north of where the
    USB pair starts, and down to a via beside R28. It never passes under the pair.
    """
    a, b = pad_xy(board, "U6", "23"), pad_xy(board, "R28", "1")
    top = pad_xy(board, "U6", "13")[1]
    assert b[0] < 43.0 and a[1] > 25.0, f"HB ends are not where the hand route expects: {a} {b}"
    v1, v2 = (a[0], a[1] + 2.0), (b[0] + 1.4, b[1])
    yn, xn = top - 1.18, 49.5
    tracks = [("HB", 0.2, pcbnew.F_Cu, [a, v1]),
              ("HB", 0.2, pcbnew.B_Cu, [v1, (xn + 0.4, v1[1]), (xn, v1[1] - 0.4), (xn, yn + 0.4), (xn - 0.4, yn),
                                        (v2[0] + 0.4, yn), (v2[0], yn + 0.4), v2]),
              ("HB", 0.2, pcbnew.F_Cu, [v2, b])]
    return tracks, [("HB", v1, 0.6, 0.3), ("HB", v2, 0.6, 0.3)]


def socket_power(board, ref, net):
    """Hand-laid ends of the supply at a USB-C socket, as tracks and vias.

    The socket's two power pads are 0.6 mm wide with neighbours 0.25 mm away, and they sit either
    side of the data pads, so a wide power track cannot reach them by itself. Each gets a 0.6 mm
    stub up to a via, and the two vias are joined on the bottom, under the socket.
    """
    w, e = pad_xy(board, ref, "A4"), pad_xy(board, ref, "A9")
    assert w[0] < e[0], f"{ref} is not the way round the power link expects: {w} {e}"
    yv = w[1] - 1.75                       # the two vias, above the socket's pads
    yl = w[1] + 2.5                        # the link runs on the bottom, under the socket
    xw, xe = w[0] + 0.85, e[0] - 0.85      # clear of the socket's two locating-peg holes
    tracks = [(net, 0.6, pcbnew.F_Cu, [w, (w[0], yv)]),
              (net, 0.6, pcbnew.F_Cu, [e, (e[0], yv)]),
              (net, 0.8, pcbnew.B_Cu, [(w[0], yv), (xw, yv + 0.85), (xw, yl), (xe, yl), (xe, yv + 0.85),
                                       (e[0], yv)])]
    vias = [(net, (w[0], yv), 0.8, 0.4), (net, (e[0], yv), 0.8, 0.4)]
    return tracks, vias


def charger_port(board):
    """POWER IN: the supply link. The two CC lines are left to the autorouter: with the top layer
    under the shell closed to it, the only way out of their pads is up, away from the shell."""
    return socket_power(board, "J3", "VBUS_IN")


def u8_link(board):
    """U8's clamp-rail pin (5) to +5V: the one bottom track that passes under the USB pair.

    The pin sits in the pocket between the two data lines, so its only way out is a via and the
    bottom layer. From the via it crosses under D+ at a right angle, runs north-east clear of the
    socket's supply via, east above the tablet CC1 via, and down to a via on the 1 mm +5V track
    between U7 and the fuse. Returns (the via at the pin, the bottom track's points, the far via).
    """
    u, i2 = pad_xy(board, "U8", "5"), pad_xy(board, "U7", "2")
    vu = (u[0], u[1] + 1.65)
    ya = vu[1] - 0.488                      # where it crosses under D+
    yb = pad_xy(board, "U7", "9")[1] - 0.85  # above the CC1 via beside U7
    xe = i2[0] + 2.15                       # on the +5V track, between C18 and C13
    xw = pad_xy(board, "U7", "9")[0] - 0.25  # east of here the autorouter may join it: 0.6 mm wide
    thin = [vu, (vu[0] + 0.5, ya), (vu[0] + 1.6, ya), (vu[0] + 1.6 + (ya - yb), yb), (xw, yb)]
    wide = [(xw, yb), (xe - 0.8, yb), (xe, yb + 0.8), (xe, i2[1])]
    return vu, (thin, wide), (xe, i2[1])


def tablet_port(board):
    """Everything between the tablet socket and its controller U7, by hand.

    U7 is a 3 x 2 mm part with 0.25 mm pads at 0.5 mm pitch, and the socket's pads are as fine:
    the autorouter cannot bring 1 mm supply tracks to either. So: the socket's supply link (as at
    the charger socket), U7's supply and output, both CC lines, U7's reference resistor and its
    ground pad. CC2 and the output run west from U7 on top. CC1 is on the far side of the USB
    pair: it goes round on the bottom, under the socket between its shell stakes, so that nothing
    crosses under the pair. U8's clamp-rail pin is the one exception: it sits between the two data
    lines, and its link to +5V crosses under D+ once, at a right angle (see u8_link).
    """
    F, B = pcbnew.F_Cu, pcbnew.B_Cu
    tracks, vias = socket_power(board, "J4", "VBUS_TAB")
    pin = {n: pad_xy(board, "U7", n) for n in ("1", "2", "3", "8", "9", "10", "11", "12", "13")}
    assert pin["12"][0] < pin["1"][0] and pin["12"][1] > pin["9"][1], f"U7 is not turned the way the fan-out expects: {pin}"
    e = pad_xy(board, "J4", "A9")
    ev = (e[0], e[1] - 1.75)                                  # the socket's east supply via
    # U7 OUT: a short neck off the pad, then 0.6 mm west past the output capacitor to that via.
    o, c14 = pin["12"], pad_xy(board, "C14", "1")
    yo = o[1] + 0.25
    assert c14[1] > yo + 1.0 and ev[0] < c14[0] < o[0], f"C14 is not where the output track expects: {c14}"
    assert abs(c14[0] - (o[0] - 0.75)) < 0.01, f"C14 is not under the start of the output track: {c14}"
    tracks += [("VBUS_TAB", 0.25, F, [o, (o[0] - 0.35, o[1]), (o[0] - 0.6, yo), (c14[0], yo)]),
               ("VBUS_TAB", 0.6, F, [(c14[0], yo), (ev[0] + 0.75, yo), (ev[0], yo + 0.75), ev]),
               ("VBUS_TAB", 0.6, F, [(c14[0], yo), c14])]
    # U7 IN: one 1 mm track over its three supply pads (IN, IN, CHG), east past C13 to the fuse.
    i2, f1, c13, c18 = pin["2"], pad_xy(board, "F1", "2"), pad_xy(board, "C13", "1"), pad_xy(board, "C18", "1")
    assert i2[0] <= c18[0] < c13[0] < f1[0] and abs(c13[1] - i2[1]) < 0.8, f"C13/C18/F1 are not where the supply track expects"
    xb = i2[0] + 0.75                                         # clear of the ground pad under U7
    tracks += [("+5V", 0.25, F, [pin[n], (xb, pin[n][1])]) for n in ("1", "2", "3")]
    tracks += [("+5V", 1.0, F, [(xb, i2[1]), (f1[0], i2[1])]), ("+5V", 0.5, F, [(c18[0], i2[1]), c18])]
    # Ground: pin 10 into the pad under the part, and the pad out to a via at each end.
    g, gp = pin["10"], pin["13"]
    tracks += [("GND", 0.25, F, [g, (gp[0], g[1])]),
               ("GND", 0.5, F, [(gp[0], gp[1] - 2.0), (gp[0], gp[1] + 2.2)])]
    vias += [("GND", (gp[0], gp[1] - 2.0), 0.6, 0.3), ("GND", (gp[0], gp[1] + 2.2), 0.6, 0.3)]
    # The reference resistor, as short as the datasheet asks.
    r, rr = pin["8"], pad_xy(board, "R20", "1")
    assert rr[0] < r[0] and rr[1] < r[1], f"R20 is not where REF expects: {rr}"
    tracks += [("TAB_REF", 0.2, F, [r, (r[0] - 0.85, r[1]), (rr[0], r[1] - (r[0] - 0.85 - rr[0])), rr])]
    # CC2: up from its pad between D+ and the east supply stub, then east to U7.
    c2, p11 = pad_xy(board, "J4", "B5"), pin["11"]
    tracks += [("CC2_TAB", 0.2, F, [c2, (c2[0], p11[1] + 0.35), (c2[0] + 0.35, p11[1]), p11])]
    # CC1: up from its pad between the west supply via and D-, north-west to a via well clear of
    # D- (so the ground under D- is not cut by the via's clearance), then on the bottom west, down
    # past the outside of the west shell stakes, east under the socket, and up to U7.
    c1, p9 = pad_xy(board, "J4", "A5"), pin["9"]
    va, vb = (c1[0] - 0.95, c1[1] - 2.965), (p9[0] - 1.35, p9[1])
    xs, yu = c1[0] - 3.9, c1[1] + 3.535     # west of the stakes; under the socket, between them
    dm_x = pad_xy(board, "U8", "4")[0]      # D- comes down this line
    assert dm_x - va[0] >= 1.2, f"the CC1 via is too near D-: {va}"
    tracks += [("CC1_TAB", 0.2, F, [c1, (c1[0], c1[1] - 1.265), (c1[0] - 0.3, c1[1] - 1.565),
                                    (c1[0] - 0.3, c1[1] - 2.315), va]),
               ("CC1_TAB", 0.2, B, [va, (xs + 0.4, va[1]), (xs, va[1] + 0.4), (xs, yu - 0.4), (xs + 0.4, yu),
                                    (vb[0] - 0.4, yu), (vb[0], yu - 0.4), vb]),
               ("CC1_TAB", 0.2, F, [vb, p9])]
    vias += [("CC1_TAB", va, 0.6, 0.3), ("CC1_TAB", vb, 0.6, 0.3)]
    # U8's clamp-rail pin sits in the pocket between the two data lines: a via, then the bottom.
    vu, link, far = u8_link(board)
    tracks += [("+5V", 0.3, F, [pad_xy(board, "U8", "5"), vu]), ("+5V", 0.3, B, link[0]), ("+5V", 0.6, B, link[1])]
    vias += [("+5V", vu, 0.6, 0.3), ("+5V", far, 0.8, 0.4)]
    return tracks, vias


def add_fixed(board):
    """Put the hand-laid copper on the board, locked, skipping anything already there."""
    segs, gvia = usb_pair(board)
    tracks = [(net, width, pcbnew.F_Cu, pts) for net, width, pts in segs]
    vias = [("GND", gvia, 0.6, 0.3)]
    for more in (tablet_port, charger_port, heartbeat):
        t2, v2 = more(board)
        tracks += t2
        vias += v2
    have = {(t.GetNetname(), t.GetLayer(), t.GetStart().x, t.GetStart().y, t.GetEnd().x, t.GetEnd().y)
            for t in board.GetTracks() if t.Type() != pcbnew.PCB_VIA_T}
    for net, width, layer, pts in tracks:
        for a, b in zip(pts, pts[1:]):
            pa, pb = P(*a), P(*b)
            if (net, layer, pa.x, pa.y, pb.x, pb.y) in have or (net, layer, pb.x, pb.y, pa.x, pa.y) in have:
                continue
            t = pcbnew.PCB_TRACK(board)
            t.SetStart(pa)
            t.SetEnd(pb)
            t.SetWidth(FromMM(width))
            t.SetLayer(layer)
            t.SetNet(board.FindNet(net))
            t.SetLocked(True)
            board.Add(t)
    at = {(t.GetPosition().x, t.GetPosition().y) for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T}
    for net, pos, dia, drill in vias:
        if (P(*pos).x, P(*pos).y) in at:
            continue
        v = pcbnew.PCB_VIA(board)
        v.SetPosition(P(*pos))
        v.SetWidth(pcbnew.F_Cu, FromMM(dia))
        v.SetDrill(FromMM(drill))
        v.SetNet(board.FindNet(net))
        v.SetLocked(True)
        board.Add(v)


def build():
    """A board with every footprint in place, the outline and the silk: no tracks, no rule areas."""
    comps, nets = read_netlist()
    missing = sorted(set(comps) - set(PLACE))
    assert not missing, f"not placed: {missing}"
    extra = sorted(set(PLACE) - set(comps))
    assert not extra, f"placed but not in the netlist: {extra}"
    board = pcbnew.BOARD()
    rules(board, 0.18)  # the router gets a little more than the 0.15 mm the DRC asks for
    netinfo = {}
    for name in sorted(set(nets.values())):
        ni = pcbnew.NETINFO_ITEM(board, name)
        board.Add(ni)
        netinfo[name] = ni
    for ref, (value, fpid) in sorted(comps.items()):
        lib, name = fpid.split(":")
        fp = pcbnew.FootprintLoad(f"{FPDIR}/{lib}.pretty", name)
        assert fp is not None, f"{ref}: no footprint {fpid}"
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        fp.SetReference(ref)
        fp.SetValue(value)
        x, y, rot, side = PLACE[ref]
        if ref == "U6":
            # The library footprint has twelve vias in the ground pad. They are not needed for
            # heat here, they wick solder, and at a size a 2-layer fab drills their ring is too
            # thin. The pad is tied to ground by copper beside it instead.
            for pad in [p for p in fp.Pads() if p.GetNumber() == "41" and p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH]:
                fp.Remove(pad)
        if ref in ("J3", "J4"):
            # HRO's drawing gives the two front shell slots as 0.6 x 1.4 mm; the library has 1.2.
            for pad in fp.Pads():
                if pad.GetNumber() == "S1" and abs(ToMM(pad.GetDrillSize().y) - 1.2) < 0.01:
                    pad.SetDrillSize(VECTOR2I(FromMM(0.6), FromMM(1.4)))
                    pad.SetSize(pcbnew.F_Cu, VECTOR2I(FromMM(1.0), FromMM(1.8)))
        fp.SetPosition(P(x, y))
        board.Add(fp)
        if side == "B":
            fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
        fp.SetOrientationDegrees(rot)
        small = (ref[0] in "RCD" or ref[:2] in ("TP", "JP") or ref.startswith("F")
                 or ref in ("SW2", "SW3", "J7", "J8", "J9"))  # these have their own labels
        fp.Reference().SetVisible(not small)
        fp.Value().SetVisible(False)
        if ref.startswith("TP") or ref.startswith("JP"):
            fp.SetExcludedFromBOM(True)
            fp.SetExcludedFromPosFiles(True)
        if ref == "U5":
            for pad in fp.Pads():  # the tab and the ground pin sit solid in the pour, for heat
                if pad.GetNumber() == "2":
                    pad.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
        pads = {p.GetNumber() for p in fp.Pads()}
        want = {pin for (r, pin) in nets if r == ref}
        assert want <= pads, f"{ref}: pins {sorted(want - pads)} not on {fpid}"
        for pad in fp.Pads():
            net = nets.get((ref, pad.GetNumber()))
            if net:
                pad.SetNet(netinfo[net])
        if ref.startswith("TP"):
            text(board, x, y + 1.75, 0, value, 0.8, pcbnew.B_SilkS)
    for kind, lib, name, places in (("H", "MountingHole", "MountingHole_3.2mm_M3", HOLES),
                                    ("FID", "Fiducial", "Fiducial_1mm_Mask2mm", FIDUCIALS)):
        for i, (x, y) in enumerate(places):
            fp = pcbnew.FootprintLoad(f"{FPDIR}/{lib}.pretty", name)
            fp.SetFPID(pcbnew.LIB_ID(lib, name))
            fp.SetReference(f"{kind}{i + 1}")
            fp.SetPosition(P(x, y))
            fp.Reference().SetVisible(False)
            fp.Value().SetVisible(False)
            fp.SetExcludedFromBOM(True)
            fp.SetExcludedFromPosFiles(True)
            fp.SetBoardOnly(True)
            board.Add(fp)
    edge = pcbnew.PCB_SHAPE(board)
    edge.SetShape(pcbnew.SHAPE_T_RECT)
    edge.SetStart(P(0, 0))
    edge.SetEnd(P(W, H))
    edge.SetLayer(pcbnew.Edge_Cuts)
    edge.SetWidth(FromMM(0.1))
    board.Add(edge)
    for x, y, rot, s in SILK:
        text(board, x, y, rot, s, 0.8 if len(s) > 9 or len(s) < 4 else 1.0)
    return board, comps, nets


def place():
    board, comps, nets = build()
    # No copper in the gap, except where the two jumpers sit.
    ys = sorted(JP_Y.values())
    spans = [(0.0, ys[0] - 1.5)] + [(a + 1.5, b - 1.5) for a, b in zip(ys, ys[1:])] + [(ys[-1] + 1.5, H)]
    for i, (a, b) in enumerate(spans):
        if b - a > 0.2:
            rule_area(board, GAP[0], a, GAP[1], b, f"isolation gap {i + 1}")
    # In the jumper windows only the two pads of each jumper may come near the middle: a thin
    # line down the centre of the gap stops any track from walking through a window.
    rule_area(board, 30.9, 0.0, 31.1, H, "isolation centre line")
    # Unbroken ground under the USB pair: no bottom-layer tracks there (the pour is allowed).
    for i, (x0, y0, x1, y1) in enumerate(PAIR_KEEPOUT):
        rule_area(board, x0, y0, x1, y1, f"under the USB pair {i + 1}", [pcbnew.B_Cu], vias=True, pours=True)
    # No top-layer tracks or vias under either USB-C socket's metal shell (the pour may stay).
    # The strip just behind the pad row is left free: the tablet socket's D- is joined there.
    for ref in ("J4", "J3"):
        jx, jy = PLACE[ref][0], PLACE[ref][1]
        rule_area(board, jx - 3.7, jy - 2.79, jx + 3.7, H, f"under {ref}", [pcbnew.F_Cu], pours=True)
    # Nothing on the top layer within 1.5 mm of a fiducial's centre (its bare ring is 2 mm across).
    for i, (x, y) in enumerate(FIDUCIALS):
        rule_area(board, x - 1.5, y - 1.5, x + 1.5, y + 1.5, f"fiducial {i + 1}", [pcbnew.F_Cu], vias=False, pours=False)
    add_fixed(board)
    ok = pcbnew.ExportSpecctraDSN(board, str(HERE / "route.dsn"))
    rules(board)
    pcbnew.SaveBoard(str(HERE / f"{PROJECT}.kicad_pcb"), board)
    write_project()
    print(f"placed {len(comps)} parts, {len(set(nets.values()))} nets, dsn export {'ok' if ok else 'FAILED'}")


def side_check(board):
    """Every piece of copper is on its own side of the barrier.

    Outside the two jumper windows nothing may enter the gap at all. Inside a window (1.5 mm
    above and below a jumper) a track may come in as far as its own jumper pad, but never past
    the centre line of the gap.
    """
    bad = []
    for t in board.GetTracks():
        net = t.GetNetname()
        if net in ("5V_M_OPT",):
            continue
        for p in (t.GetStart(), t.GetEnd()):
            x, y = ToMM(p.x) - OX, ToMM(p.y) - OY
            window = any(abs(y - jy) <= 1.5 for jy in JP_Y.values())
            if is_machine(net) and x > (30.9 if window else GAP[0]):
                bad.append((net, round(x, 3), round(y, 3)))
            if not is_machine(net) and x < (31.1 if window else GAP[1]):
                bad.append((net, round(x, 3), round(y, 3)))
    return bad


def crosses(ax, ay, bx, by, x0, y0, x1, y1):
    """Does the segment a-b pass through the rectangle? (Liang-Barsky clipping.)"""
    t0, t1 = 0.0, 1.0
    for p, q in ((ax - bx, ax - x0), (bx - ax, x1 - ax), (ay - by, ay - y0), (by - ay, y1 - ay)):
        if p == 0:
            if q < 0:
                return False
            continue
        t = q / p
        if p < 0:
            t0 = max(t0, t)
        else:
            t1 = min(t1, t)
        if t0 > t1:
            return False
    return True


def seg_dist(a, b, c, d):
    """Shortest distance between the segments a-b and c-d."""
    def point_seg(p, q, r):
        vx, vy = r[0] - q[0], r[1] - q[1]
        n = vx * vx + vy * vy
        t = 0.0 if n == 0 else max(0.0, min(1.0, ((p[0] - q[0]) * vx + (p[1] - q[1]) * vy) / n))
        return ((p[0] - q[0] - t * vx) ** 2 + (p[1] - q[1] - t * vy) ** 2) ** 0.5

    def side(p, q, r):
        return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])

    if side(a, b, c) * side(a, b, d) < 0 and side(c, d, a) * side(c, d, b) < 0:
        return 0.0
    return min(point_seg(a, c, d), point_seg(b, c, d), point_seg(c, a, b), point_seg(d, a, b))


# The one bottom track that may pass under the pair is U8's own link to +5V (see u8_link): its
# exact segments, not its whole net.


def pair_check(board):
    """The USB pair is where it was laid, top layer only, with ground under all of it.

    Every bottom-layer track on the board is tested against every segment of the pair, from the
    module's pads to the socket's pads. A bottom track counts as under the pair when its edge
    comes within 0.3 mm (the pour's clearance) of the pair's centre line seen from above: that is
    where the ground pour would be cut away. Returns (tracks under the pair, the allowed
    exception's crossings).
    """
    segs, _ = usb_pair(board)
    pair = [(net, a, b) for net, _, pts in segs if net != "GND" for a, b in zip(pts, pts[1:])]
    want = {(net, P(*a).x, P(*a).y, P(*b).x, P(*b).y) for net, a, b in pair}
    have = {(t.GetNetname(), t.GetStart().x, t.GetStart().y, t.GetEnd().x, t.GetEnd().y)
            for t in board.GetTracks() if t.Type() != pcbnew.PCB_VIA_T and t.GetLayer() == pcbnew.F_Cu}
    have |= {(n, c, d, a, b) for n, a, b, c, d in have}
    missing = want - have
    assert not missing, f"USB pair segments missing: {len(missing)}"
    stray = [t for t in board.GetTracks() if t.Type() != pcbnew.PCB_VIA_T and t.GetNetname() in ("TAB_DP", "TAB_DM")
             and t.GetLayer() != pcbnew.F_Cu]
    assert not stray, "part of the USB pair is not on the top layer"
    _, link, _ = u8_link(board)
    exempt = {(P(*a).x, P(*a).y, P(*b).x, P(*b).y) for part in link for a, b in zip(part, part[1:])}
    exempt |= {(c, d, a, b) for a, b, c, d in exempt}
    under, allowed = [], []
    for t in board.GetTracks():
        if t.Type() == pcbnew.PCB_VIA_T or t.GetLayer() != pcbnew.B_Cu:
            continue
        c = (ToMM(t.GetStart().x) - OX, ToMM(t.GetStart().y) - OY)
        d = (ToMM(t.GetEnd().x) - OX, ToMM(t.GetEnd().y) - OY)
        reach = ToMM(t.GetWidth()) / 2 + 0.3
        for net, a, b in pair:
            if seg_dist(a, b, c, d) < reach:
                hit = (t.GetNetname(), net, tuple(round(v, 2) for v in c + d))
                mine = (t.GetStart().x, t.GetStart().y, t.GetEnd().x, t.GetEnd().y) in exempt
                (allowed if mine and t.GetNetname() == "+5V" else under).append(hit)
    return under, sorted(set(allowed))


def pair_lengths(board):
    """Copper length of each line from the module's pad to each of its two socket pads, in mm."""
    segs, _ = usb_pair(board)
    out = {}
    for net, start, ends in (("TAB_DP", ("U6", "14"), ("A6", "B6")), ("TAB_DM", ("U6", "13"), ("A7", "B7"))):
        mine = [(a, b) for n, _, pts in segs if n == net for a, b in zip(pts, pts[1:])]
        nodes = {(round(x, 3), round(y, 3)) for a, b in mine for x, y in (a, b)}
        edges = {}
        for a, b in mine:
            ln = ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5
            # a track that ends on the middle of this one joins it there
            on = sorted((((k[0] - a[0]) ** 2 + (k[1] - a[1]) ** 2) ** 0.5, k) for k in nodes
                        if seg_dist(k, k, a, b) < 0.002)
            for (d1, k1), (d2, k2) in zip(on, on[1:]):
                edges.setdefault(k1, []).append((k2, d2 - d1))
                edges.setdefault(k2, []).append((k1, d2 - d1))
        src = tuple(round(v, 3) for v in pad_xy(board, *start))
        dist, todo = {src: 0.0}, [src]
        while todo:
            k = min(todo, key=dist.get)
            todo.remove(k)
            for k2, ln in edges.get(k, []):
                if dist[k] + ln < dist.get(k2, 1e9):
                    dist[k2] = dist[k] + ln
                    todo.append(k2)
        for pad in ends:
            out[f"{net} to J4.{pad}"] = round(dist[tuple(round(v, 3) for v in pad_xy(board, "J4", pad))], 2)
    return out


# Where no stitching via may go: under the tablet socket's shell, beside the USB pair, and
# round the module's ground pad (solder paste).
NO_STITCH = [(38.5, 44.5, 50.5, H), (42.6, 21.0, 48.6, 46.0), (51.5, 12.3, 57.5, 18.3),
             (56.3, 48.9, 65.7, H), (0.0, 7.2, 12.5, 22.8), (0.0, 25.2, 12.5, 40.8),  # and the other shells
             (50.2, 41.0, 54.2, 46.2)]                                                # and round U7


def stitch(board, net, x0, x1, pitch=2.5, room=0.8):
    """Tie the top and bottom pours of one ground together with vias wherever both are solid."""
    fills = [z.GetFilledPolysList(z.GetLayer()) for z in board.Zones()
             if not z.GetIsRuleArea() and z.GetNetname() == net]
    assert len(fills) == 2, f"{net}: expected a top and a bottom pour"
    ring = [(0.0, 0.0)] + [(room * dx, room * dy) for dx, dy in
                           ((1, 0), (-1, 0), (0, 1), (0, -1), (0.7, 0.7), (-0.7, 0.7), (0.7, -0.7), (-0.7, -0.7))]
    n = 0
    y = 1.6
    while y < H - 1.5:
        x = x0 + 1.6
        while x < x1 - 1.5:
            clear = not any(a <= x <= c and b <= y <= d for a, b, c, d in NO_STITCH)
            clear = clear and all(abs(x - fx) > 1.9 or abs(y - fy) > 1.9 for fx, fy in FIDUCIALS)
            if clear and all(f.Contains(P(x + dx, y + dy)) for f in fills for dx, dy in ring):
                v = pcbnew.PCB_VIA(board)
                v.SetPosition(P(x, y))
                v.SetWidth(pcbnew.F_Cu, FromMM(0.6))
                v.SetDrill(FromMM(0.3))
                v.SetNet(board.FindNet(net))
                board.Add(v)
                n += 1
            x += pitch
        y += pitch
    return n


SEG = re.compile(r'\n\t\(segment\n\t\t\(start ([-\d.]+) ([-\d.]+)\)\n\t\t\(end ([-\d.]+) ([-\d.]+)\)\n.*?\n\t\)', re.S)


def tidy_tracks():
    """Two repairs to the saved board, where the autorouter meets the hand-laid tracks.

    1. Segments shorter than 0.01 mm are taken out. The router leaves one where it joins a
       hand-laid track a hair off its centre line; the joint is made by the track leading up to it.
    2. Where a router track ends in the middle of a hand-laid (locked) segment, that segment is
       cut in two at the point, so both share an end point. The copper is the same; without the
       cut KiCad's DRC reports the router track's end as dangling.

    Done on the file: removing tracks through pcbnew's Python wrapper crashes it.
    """
    import uuid
    path = HERE / f"{PROJECT}.kicad_pcb"
    t = path.read_text()
    specks = 0

    def keep(m):
        nonlocal specks
        x0, y0, x1, y1 = (float(v) for v in m.groups())
        if ((x0 - x1) ** 2 + (y0 - y1) ** 2) ** 0.5 < 0.01:
            specks += 1
            return ""
        return m.group(0)

    t = SEG.sub(keep, t)

    def meta(block):
        return re.search(r'\(layer "([^"]+)"\)', block).group(1), re.search(r"\(net (\d+)\)", block).group(1)

    segs = [(m.group(0), tuple(float(v) for v in m.groups())) for m in SEG.finditer(t)]
    ends = {}
    for block, (x0, y0, x1, y1) in segs:
        if "(locked yes)" not in block:
            ends.setdefault(meta(block), set()).update([(x0, y0), (x1, y1)])
    cuts = 0

    def cut(m):
        nonlocal cuts
        block = m.group(0)
        if "(locked yes)" not in block:
            return block
        x0, y0, x1, y1 = (float(v) for v in m.groups())
        ln = ((x1 - x0) ** 2 + (y1 - y0) ** 2) ** 0.5
        if ln < 0.02:
            return block
        at = []
        for ex, ey in ends.get(meta(block), ()):
            along = ((ex - x0) * (x1 - x0) + (ey - y0) * (y1 - y0)) / ln
            off = abs((ex - x0) * (y1 - y0) - (ey - y0) * (x1 - x0)) / ln
            if off < 0.005 and 0.01 < along < ln - 0.01:
                at.append((along, ex, ey))
        if not at:
            return block
        pts = [(x0, y0)] + [(x, y) for _, x, y in sorted(set(at))] + [(x1, y1)]
        out = ""
        for a, b in zip(pts, pts[1:]):
            piece = block.replace(f"(start {m.group(1)} {m.group(2)})", f"(start {a[0]:.4f} {a[1]:.4f})")
            piece = piece.replace(f"(end {m.group(3)} {m.group(4)})", f"(end {b[0]:.4f} {b[1]:.4f})")
            out += re.sub(r'\(uuid "[^"]+"\)', f'(uuid "{uuid.uuid4()}")', piece)
        cuts += len(pts) - 2
        return out

    t = SEG.sub(cut, t)
    path.write_text(t)
    print(f"{specks} speck(s) of track removed, {cuts} hand-laid segment(s) cut at a router junction")


def finish():
    board = pcbnew.LoadBoard(str(HERE / f"{PROJECT}.kicad_pcb"))
    rules(board)
    # The board comes straight from place(): the only tracks on it are the hand-laid ones
    # and there are no pours yet. (Removing tracks here makes pcbnew's Python wrapper crash
    # on the next Zones() call, so finish() is not meant to be run twice on one board.)
    assert all(z.GetIsRuleArea() for z in board.Zones()), "finish() needs a board fresh from place()"
    assert len(board.GetTracks()) < 200, "finish() needs a board fresh from place()"
    assert pcbnew.ImportSpecctraSES(board, str(HERE / "route.ses")), "SES import failed"
    add_fixed(board)
    m = 0.4
    left = [(m, m), (GAP[0] - 0.1, m), (GAP[0] - 0.1, H - m), (m, H - m)]
    right = [(GAP[1] + 0.1, m), (W - m, m), (W - m, H - m), (GAP[1] + 0.1, H - m)]
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        pour(board, "GND_M", layer, left)
        pour(board, "GND", layer, right)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    n = stitch(board, "GND_M", 0.0, GAP[0]) + stitch(board, "GND", GAP[1], W)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    print(f"{n} ground stitching vias")
    bad = side_check(board)
    assert not bad, f"copper on the wrong side of the barrier: {bad[:10]}"
    under, allowed = pair_check(board)
    assert not under, f"bottom tracks under the USB pair: {under[:10]}"
    print("under the USB pair on the bottom, by design:", allowed)
    print("USB pair lengths:", pair_lengths(board))
    pcbnew.SaveBoard(str(HERE / f"{PROJECT}.kicad_pcb"), board)
    tidy_tracks()
    write_project()
    tracks = [t for t in board.GetTracks()]
    vias = sum(1 for t in tracks if t.Type() == pcbnew.PCB_VIA_T)
    print(f"{len(tracks) - vias} track segments, {vias} vias, barrier check ok, USB pair check ok")


def pads():
    """Print where the pads of the named parts are (for laying tracks by hand)."""
    board, _, _ = build()
    for ref in sys.argv[2:]:
        fp = board.FindFootprintByReference(ref)
        bb = fp.GetBoundingBox(False)
        print(ref, "box", [round(ToMM(v) - o, 2) for v, o in ((bb.GetLeft(), OX), (bb.GetTop(), OY), (bb.GetRight(), OX), (bb.GetBottom(), OY))])
        for pad in fp.Pads():
            p, z = pad.GetPosition(), pad.GetSize(pcbnew.F_Cu)
            print(f"   {pad.GetNumber():>4} {ToMM(p.x) - OX:7.3f} {ToMM(p.y) - OY:7.3f}  {ToMM(z.x):.2f} x {ToMM(z.y):.2f}  {pad.GetNetname()}")


if __name__ == "__main__":
    {"place": place, "finish": finish, "pads": pads}[sys.argv[1]]()
