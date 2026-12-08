# Assembly notes: R58 bridge board, rev D

ENGINEERING REVIEW, QUOTE ONLY. Please do not fabricate or buy parts from
these files yet. We would like your quote and your comments on the points
at the end.

For the assembler. Files: `gerbers/` (gerbers, drill, `positions.csv`),
`bom-pcbway.csv` (one line per part number, with quantity), `bom.csv` (one
line per part), `bridge-board.kicad_pcb` (KiCad 9) if wanted.

## The job

- Quantity: 1 assembled board (plus whatever spare bare boards the minimum
  gives).
- 100 x 55 mm, 2 layers, 1.6 mm, 1 oz copper, lead-free finish.
- All fitted parts are on the top side. The bottom has only bare test pads.
- Turnkey: please buy the parts in `bom-pcbway.csv` by manufacturer part number.
  The LCSC numbers are given where known.

## Parts

- J8 (1x3) and J9 (1x12) are right-angle 2.54 mm pin headers, through-hole.
  Please fit both. Their plastic sits flush with the board edge and their
  pins point out past it: J8 over the bottom edge, J9 over the right edge.
- JP3 and JP4 are solder jumpers. Leave them open. No part.
- TP1 to TP19 are bare pads on the bottom. No part.
- U5 must be AP7361C-33E-13 (SOT-223). Do not substitute the AP7361C-33ER:
  its pins are reversed.
- U2 must be ISO7762DWR, not ISO7762FDWR.
- U7 is TPS25821DSSR (WSON-12, 3 x 2 mm, 0.5 mm pitch, with a ground pad
  underneath). Please do not substitute it.
- R20 must be 100 k, 0.5 % (it sets U7's current limit).
- Resistors, capacitors and LEDs may otherwise be replaced by equivalents of
  the same value, size, tolerance and voltage rating. Please ask before
  substituting anything else.
- LEDs: D1 and D3 green, D2 orange, D4 red.

## Soldering

- J3 and J4 (USB-C, HRO TYPE-C-31-M-12): solder all four shell stakes of
  each, as well as the pads.
- J1 and J2 (USB-A, GCT USB1046): solder both shell stakes of each.
- U6 (ESP32-S3-WROOM-1-N16R8): solder the ground pad under the module as
  well as the edge pads. The footprint has paste openings for it and no vias
  in it.
- U7: solder the ground pad underneath.
- Parts that overhang the board edge on purpose: J1 and J2 by about 1.3 mm
  on the left edge; J3 and J4 by about 0.5 mm on the bottom edge; the pins
  of J8 by about 6 mm over the bottom edge and of J9 by about 6 mm over the
  right edge. SW2 and SW3 (side buttons) and J5 and J6 point out of the
  bottom edge, J7 out of the right edge.

## Orientation

- Pin 1 marks are in the top silkscreen for every IC (a triangle or a line
  at pin 1) and for the JST sockets. LEDs and D5 have their cathode marked.
- U6: antenna towards the top edge of the board.
- U7: pin 1 is at the lower right as the board is drawn (the part is turned
  180 degrees).
- J8: pin 1 (square pad, marked G) is the right-hand pin. J9: pin 1 (square
  pad, marked 3V3) is the top pin.
- If the silkscreen and the placement file disagree, please ask.

## Please tell us with the quote

1. Panel: parts sit within 3.5 mm of all four edges, four sockets overhang
   and two headers have pins past the edge. Can you add the rails you need
   and keep them clear of the connector mouths and the header pins? Will the
   two headers be soldered after the rails come off?
2. Fiducials and tooling: the board has three 1 mm fiducials in an L, each
   with its copper at least 5.5 mm from the outline and nothing within
   1.5 mm of its centre. Do you also want fiducials and tooling holes on the
   rails?
3. The module's antenna end is flush with the top edge of the board. Is a
   rail against that edge a problem for placing or reflowing the module?
4. Stencil: is the paste pattern in the footprint for the module's ground
   pad (nine openings) what you want, or do you prefer your own? The same
   question for U7's ground pad.
5. Can you get two GCT USB1046-GF-0190-L-B-A sockets (J1, J2)? GCT marks
   the part "not recommended for new designs". If not, please say which
   USB-A socket you would use, so that we can change the footprint.
6. Can you get the TPS25821DSSR (U7)?
7. Will the USB-C and USB-A shell stakes be soldered in the same pass, or by
   hand afterwards?
8. USB-C land pattern (J3, J4, HRO TYPE-C-31-M-12): the footprint is KiCad's
   for this part, placed with the two locating pegs 5.79 mm from the board
   edge as in HRO's drawing. Its signal lands are not exactly HRO's.
   Measured from the peg centre line toward the inside of the board, HRO
   draws the lands from 0.50 to 1.64 mm; ours run from 0.72 to 2.17 mm
   (0.92 mm in common, 0.22 mm missing at the shell end, 0.53 mm extra at
   the inner end). The peg holes are 0.65 mm where HRO draws 0.60 mm. Is
   that acceptable for your stencil and placement, or do you want the lands
   changed to the drawing? Also at J4 (TABLET): a short D- trace joins the
   two D- pads on the top layer just behind the pad row, at 48.77 mm from
   the top edge, under the rear of the shell and covered only by solder
   mask. Does the shell clear it, or should it be moved?
9. Please send a photo of the assembled board before shipping.
