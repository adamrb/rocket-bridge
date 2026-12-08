# Case for the bridge board (rev D)

A low box for under the machine: a base, a lid and a small cap. Drawn in
OpenSCAD from the board file, not from a real board. Nothing has been printed
or test-fitted yet.

![Closed](view-closed.png)
![Open, with the board](view-open.png)

## Size

- Body 105.2 x 60.2 mm, 16.8 mm tall. The gap under the machine is about
  55 mm, so it has room to spare.
- With the two header shrouds it is 112.2 x 67.2 mm overall.
- Fits a 180 x 180 mm print bed with all three parts at once.

## What is where

Looking down on it with the USB-C sockets towards you:

| Side | Openings |
|---|---|
| Left | USB-A MACHINE (rear), USB-A DISPLAY (front) |
| Front | RESET button, USB-C TABLET, BOOT button, USB-C POWER IN, UART header, two Qwiic sockets |
| Right | Expansion header, JST-PH LEVEL socket |
| Back | Nothing. The antenna is behind this wall |
| Top | Slot over the AUTO / BYPASS switch, closed by the cap |

- The names are engraved in the lid.
- The two pin headers stick out 6.5 mm past the board. Each sits in a shroud
  so the pins are not bare outside the box, and a row of jumper leads still
  plugs straight on.
- The USB-C openings are 12 x 7 mm so a plug's moulded body goes in.
- RESET and BOOT are side-push buttons set back in the wall. Press them with
  a pen tip.
- Over each of the four lights the lid is 0.5 mm thick. In a light or
  translucent filament they glow through; in a dark one they will not show.

## How it goes together

1. Drop the board into the base. It sits on four standoffs, 3 mm clear of the
   floor.
2. Put the lid on. Its lip laps over the outside of the base, and four posts
   press the board down at the mounting holes.
3. Four M3 x 10 pan or button head screws go in from below, through the base
   and the board, into the posts. The holes in the posts are 2.7 mm, for the
   screw to cut its own thread. For heat-set inserts set `PILOT_D = 4.0`.
4. Stick four rubber feet on the bottom. The screw heads sit in recesses.

To use the BYPASS switch, pull the cap out of the lid and move the lever with
a pen tip or a small screwdriver.

## Printing

- PETG or ASA. It lives under an espresso machine; PLA softens too easily.
- 0.2 mm layers, no supports.
- Base: as it comes out of `base.stl`, floor down.
- Lid: `lid.stl` is already turned over, top face on the bed. Every opening is
  a notch that runs to the rim, so there are no bridges.
- Cap: flange down.

## Files

| File | What |
|---|---|
| `case.scad` | The model. All dimensions are parameters at the top |
| `base.stl`, `lid.stl`, `cap.stl` | Ready to slice |
| `board_geometry.py`, `board_geometry.json` | Hole and connector positions read from `bridge-board.kicad_pcb` |
| `view-*.png` | Pictures |
| `build.sh` | Rebuilds the STL files and pictures in the `openscad/openscad` Docker image, and runs the fit check |

The fit check intersects the case with a block model of the board and its
connectors (heights and overhangs from the parts' datasheets). The result has
no solid volume: the only contact is the standoffs and posts touching the
board.

## Not checked

- No print and no real board. The connector blocks come from datasheets, and
  the board has not been built.
- Whether real cable plugs clear the openings: the USB-A plugs, a USB-C plug
  with a thick moulded body next to the UART shroud, and the JST plugs, which
  sit about 3 mm inside the wall and are fiddly to pull out.
- The fit of the lid's lip and of the cap (0.25 mm clearance as drawn).
- Heat inside the closed box.
- Which way the BYPASS lever points is still unknown (see the board README),
  so the lid only names the switch.

If the board changes, run `board_geometry.py` (inside the KiCad image, from
the board folder) and compare its output with `HOLES`, `OPENINGS` and `LEDS`
in `case.scad`; they are copied in by hand.
