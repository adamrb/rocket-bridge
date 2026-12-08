// Case for the R58 bridge board, rev D (100 x 55 mm). Two printed parts and a small cap.
//
//   base  a tray. The board sits on four standoffs; walls reach the top face of the board.
//   lid   closed on top (drips). Its walls come down to the board's top face, with a lip that
//         laps over the outside of the base. Four posts hold the board down.
//   cap   plugs the slot over the AUTO / BYPASS slide switch.
//
// Four M3 x 10 screws go in from below, through the base and the board, into the lid posts.
// Print the base as modelled and the lid upside down (top face on the bed). No supports.
//
// Coordinates: board x to the right, board y DOWN from the top edge, as in the README and
// case/board_geometry.json (made from the board file by case/board_geometry.py). B() maps
// board coordinates into the model. z = 0 is the underside of the case.
//
//   openscad -D 'part="base"' -o base.stl case.scad      (also "lid", "cap", "assembly")

part = "assembly";

/* [Board] */
BW = 100;            // board width
BH = 55;             // board height
PCB_T = 1.6;
HOLES = [[3.5, 3.5], [3.5, 51.5], [96.5, 51.5], [90, 3.5]];   // M3 mounting holes

/* [Case] */
GAP = 0.6;           // board edge to inner wall
WALL = 2.0;
FLOOR = 2.0;
STAND = 3.0;         // under the board: header pins and shell stakes stick out about 1.5 mm
CLEAR = 8.2;         // above the board: the USB-A sockets are 7.12 mm tall
LID = 2.0;
R = 3.0;             // outer corner radius
LIP = 2.0;           // how far the lid's lip comes down over the base
LIP_T = 1.0;         // lip thickness (half the wall)
FIT = 0.25;          // clearance between printed parts
SHROUD = 7.0;        // how far the header shrouds stick out: the pins overhang the board by 6.5 mm
CHEEK = 1.2;         // shroud side wall

/* [Screws] */
SCREW_D = 3.4;       // clearance for M3
HEAD_D = 6.4;        // counterbore for a pan or button head
HEAD_H = 2.4;
PILOT_D = 2.7;       // M3 cut straight into the lid posts; use 4.0 for heat-set inserts
POST_D = 6.4;
STAND_D = 7.0;

Z_PB = FLOOR + STAND;      // underside of the board
Z_PT = Z_PB + PCB_T;       // top face of the board: where base and lid meet
Z_IN = Z_PT + CLEAR;       // inside of the lid
Z_TOP = Z_IN + LID;        // outside of the lid
X0 = -GAP - WALL;
XS = BW + 2 * (GAP + WALL);
YS = BH + 2 * (GAP + WALL);
$fn = 48;
E = 0.01;

// Openings in the walls. [side, centre along the wall (board mm), width, z low, z high, shroud]
// z is measured from the board's top face. Sides: "L" left (x = 0), "B" bottom (y = 55),
// "R" right (x = 100). The top edge has none: the antenna is there.
OPENINGS = [
    ["L", 15.05, 13.8, -0.2, 7.7, 0],    // J1 USB-A MACHINE
    ["L", 33.05, 13.8, -0.2, 7.7, 0],    // J2 USB-A DISPLAY
    ["B", 35.65, 5.0, -0.1, 2.6, 0],     // SW2 RESET, pressed with a pen tip
    ["B", 44.05, 12.0, -1.9, 5.1, 0],    // J4 USB-C TABLET, room for the plug's overmould
    ["B", 52.55, 5.0, -0.1, 2.6, 0],     // SW3 BOOT
    ["B", 61.05, 12.0, -1.9, 5.1, 0],    // J3 USB-C POWER IN
    ["B", 72.09, 8.0, -0.4, 3.6, 1],     // J8 UART header, 3 pins, shrouded
    ["B", 80.65, 6.6, -0.2, 3.8, 0],     // J5 Qwiic
    ["B", 88.65, 6.6, -0.2, 3.8, 0],     // J6 Qwiic
    ["R", 18.02, 31.2, -0.4, 3.6, 1],    // J9 expansion header, 12 pins, shrouded
    ["R", 41.05, 11.0, -0.2, 6.2, 0],    // J7 JST-PH, level sensor
];

SW1 = [13.05, 51.05];                    // AUTO / BYPASS slide switch, lever up
SLOT = [7.2, 3.4];
CAP_FLANGE = [10.4, 6.4, 0.8];
LEDS = [[25.45, 45.05], [25.45, 42.85], [55.25, 37.35], [71.75, 13.94]];   // D1 D2 D3 D4

// ---------------------------------------------------------------- helpers
module B() { translate([0, BH, 0]) mirror([0, 1, 0]) children(); }   // board coordinates in

module outer2d(inset = 0) {
    translate([X0, X0]) offset(r = R - inset) offset(delta = -R)
        square([XS, YS]);
}

module shell(z0, z1, inset = 0) { translate([0, 0, z0]) linear_extrude(z1 - z0) outer2d(inset); }

// A block through the wall at one opening. grow widens it (for the shroud bodies).
module wall_box(o, z0, z1, grow = 0, inside = 1.0, outside = 1.0) {
    side = o[0]; c = o[1]; w = o[2] + 2 * grow;
    out = outside + (o[5] ? SHROUD : 0);
    B() {
        if (side == "L") translate([X0 - out, c - w / 2, z0]) cube([WALL + inside + out, w, z1 - z0]);
        if (side == "R") translate([BW + GAP - inside, c - w / 2, z0]) cube([WALL + inside + out, w, z1 - z0]);
        if (side == "B") translate([c - w / 2, BH + GAP - inside, z0]) cube([w, WALL + inside + out, z1 - z0]);
    }
}

module openings(lid_side) {
    for (o = OPENINGS) {
        // In the lid the cut runs down through the lip, so every opening is a plain notch
        // and prints without a bridge.
        z0 = lid_side ? min(Z_PT + o[3], Z_PT - LIP - 1) : Z_PT + o[3];
        wall_box(o, z0, Z_PT + o[4]);
    }
}

// Solid bodies for the header shrouds: a porch on the base, a block on the lid. The opening
// cut then leaves a channel the pins sit in, closed below and above.
// bite > 0 sinks the body that far into the wall so the two are one piece; bite < 0 leaves
// a gap beside the wall (where the lid's lip has to slide down past the base's porch).
module shroud_bodies(z0, z1, bite = 0.5) {
    for (o = OPENINGS) if (o[5])
        wall_box(o, z0, z1, grow = CHEEK, inside = bite - WALL, outside = 0);
}

// ---------------------------------------------------------------- base
module base() {
    difference() {
        union() {
            difference() {
                union() {
                    shell(0, Z_PT - LIP);                         // full wall
                    shell(Z_PT - LIP, Z_PT, LIP_T + FIT);         // inner half: the lid's lip goes outside it
                }
                translate([0, 0, FLOOR]) linear_extrude(Z_PT) outer2d(WALL);
            }
            B() for (h = HOLES) translate([h[0], h[1], FLOOR - E]) cylinder(d = STAND_D, h = STAND + E);
            shroud_bodies(0, Z_PT - LIP);
            shroud_bodies(Z_PT - LIP - E, Z_PT, -FIT);
        }
        B() for (h = HOLES) translate([h[0], h[1], -E]) {
            cylinder(d = SCREW_D, h = Z_PB + 1);
            cylinder(d = HEAD_D, h = HEAD_H);
        }
        openings(false);
    }
}

// ---------------------------------------------------------------- lid
module label(s, x, y, size = 2.6, rot = 0) {
    translate([x, BH - y, Z_TOP - 0.5]) rotate(rot) linear_extrude(1)
        text(s, size = size, font = "DejaVu Sans:style=Bold", halign = "center", valign = "center");
}

module lid() {
    difference() {
        union() {
            difference() {
                shell(Z_PT, Z_TOP);
                translate([0, 0, Z_PT - E]) linear_extrude(CLEAR + E) outer2d(WALL);
            }
            difference() {                                        // the lip
                shell(Z_PT - LIP, Z_PT + E);
                translate([0, 0, Z_PT - LIP - E]) linear_extrude(LIP + 3 * E) outer2d(LIP_T);
            }
            B() for (h = HOLES) translate([h[0], h[1], Z_PT]) cylinder(d = POST_D, h = CLEAR + E);
            shroud_bodies(Z_PT, Z_TOP);
        }
        B() for (h = HOLES) translate([h[0], h[1], Z_PT - E]) cylinder(d = PILOT_D, h = CLEAR - 0.2);
        openings(true);
        // slot over the slide switch, with a shallow seat for the cap
        B() translate([SW1[0], SW1[1], Z_IN - E]) {
            translate([-SLOT[0] / 2, -SLOT[1] / 2, 0]) cube([SLOT[0], SLOT[1], LID + 2 * E]);
            translate([-CAP_FLANGE[0] / 2, -CAP_FLANGE[1] / 2, LID - CAP_FLANGE[2]])
                cube([CAP_FLANGE[0], CAP_FLANGE[1], CAP_FLANGE[2] + 2 * E]);
        }
        // thin windows over the four lights: 0.5 mm of plastic, so they glow through a light filament
        B() for (l = LEDS) translate([l[0], l[1], Z_IN - E]) cylinder(d = 3.2, h = LID - 0.5);
        // engraved names, read from above with the USB-C sockets towards you
        label("R58 BRIDGE", 52, 25, 5.0);
        label("MACHINE", 13, 15.05, 2.8);
        label("DISPLAY", 13, 33.05, 2.8);
        label("BYPASS", 13.05, 45.6, 2.2);
        label("RST", 35.65, 46.5, 2.2);
        label("TABLET", 44.05, 50.6, 2.2);
        label("BOOT", 52.55, 46.5, 2.2);
        label("POWER", 60.6, 50.6, 2.1);
        label("UART", 72.6, 50.6, 2.1);
        label("I2C", 84.65, 50.6, 2.2);
        label("LEVEL", 91.5, 41.05, 2.2);
        label("EXPANSION", 93.5, 18.02, 2.4, 90);
    }
}

// ---------------------------------------------------------------- cap
module cap() {
    translate([-CAP_FLANGE[0] / 2 + FIT, -CAP_FLANGE[1] / 2 + FIT, 0])
        cube([CAP_FLANGE[0] - 2 * FIT, CAP_FLANGE[1] - 2 * FIT, CAP_FLANGE[2]]);
    translate([-SLOT[0] / 2 + 0.1, -SLOT[1] / 2 + 0.1, CAP_FLANGE[2] - E])
        cube([SLOT[0] - 0.2, SLOT[1] - 0.2, 1.6]);
}

// ---------------------------------------------------------------- the board, for checking fit
// Bodies from the parts' datasheets: [x0, y0, x1, y1, height above the board, z offset]
MOCK = [
    [-1.28, 8.5, 12.7, 21.6, 7.12, 0], [-1.28, 26.5, 12.7, 39.6, 7.12, 0],      // USB-A, mouth 1.28 over the edge
    [39.58, 48.1, 48.52, 55.46, 3.26, 0], [56.58, 48.1, 65.52, 55.46, 3.26, 0], // USB-C, lip 0.46 over the edge
    [33.4, 51.3, 37.9, 55.4, 1.7, 0], [50.3, 51.3, 54.8, 55.4, 1.7, 0],         // side buttons
    [68.3, 49.7, 75.9, 55.0, 2.6, 0], [68.9, 55.0, 75.3, 61.5, 0.64, 1.0],      // UART header body, pins
    [77.65, 49.5, 83.65, 54.27, 2.95, 0], [85.65, 49.5, 91.65, 54.27, 2.95, 0], // Qwiic
    [94.7, 2.7, 100.0, 33.3, 2.6, 0], [100.0, 3.7, 106.5, 32.3, 0.64, 1.0],     // expansion header body, pins
    [91.5, 36.1, 99.26, 46.0, 5.5, 0],                                          // JST-PH
    [9.0, 49.3, 17.1, 52.8, 3.5, 0], [12.3, 50.3, 13.8, 51.8, 5.5, 0],          // slide switch, lever
    [47.05, 0.05, 65.05, 25.6, 3.1, 0],                                         // ESP32 module
];

module board() {
    B() {
        color("#2d6a4f") translate([0, 0, Z_PB]) difference() {
            cube([BW, BH, PCB_T]);
            for (h = HOLES) translate([h[0], h[1], -1]) cylinder(d = 3.2, h = 4);
        }
        color("#c0c4cc") for (m = MOCK)
            translate([m[0], m[1], Z_PT + m[5]]) cube([m[2] - m[0], m[3] - m[1], m[4]]);
    }
}

// ---------------------------------------------------------------- output
if (part == "base") base();
if (part == "lid") translate([0, YS + X0, Z_TOP]) rotate([180, 0, 0]) lid();    // top face on the bed
if (part == "cap") cap();
if (part == "assembly") { color("#f4a261") base(); board(); color("#e9c46a", 0.45) lid(); }
if (part == "open") { color("#f4a261") base(); board(); }
if (part == "closed") { color("#f4a261") base(); color("#e9c46a") lid(); board(); }
// Whatever the case shares with the board and its parts. Must come out empty.
if (part == "clash") intersection() { union() { base(); lid(); } board(); }
if (part == "section") difference() {      // cut through the USB-A sockets and the left posts
    union() { color("#f4a261") base(); color("#e9c46a") lid(); board(); }
    translate([-50, -50, -5]) cube([200, 50 + BH - 15.05, 60]);
}
