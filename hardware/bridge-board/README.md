# Bridge board (rev D, draft)

One PCB that replaces the dev board, the three isolator modules, the regulator
module, the two USB breakouts and every jumper. It plugs in between the
machine's display socket and the stock display cable.

Status: schematic clean in KiCad's electrical rules check. Board placed and
routed, 2 layers, 100 x 55 mm, clean in KiCad's design rules check (0
violations, 0 unconnected). Rev C took the findings of the second design
review in `reviews/`, made the tablet port a real USB Type-C source, and
fitted the two pin headers. Rev D is a small pass over the third review's
three blockers (the expansion header's power labels, a path that could put
a little voltage on the tablet port while it is off, and too much
capacitance facing the charger) and its smaller points. Rev D has been
reviewed (`reviews/`). Nothing has been built or tested, and no firmware for
this board exists yet. The module build in the top-level README is the one
that works today.

![Board, top](board-top.png)

![Block diagram](block.png)

## What it does

- **Plugs in.** Two USB-A sockets: MACHINE (a USB A-to-A cable to the
  machine's display socket) and DISPLAY (the stock display cable). 5 V,
  ground and D+ (board to display) run straight across the board. If the two
  cables are swapped, no damage is expected (the ESP32's line reaches the
  switch through 470 ohm), but the display will not work until they are
  swapped back.
- **The stock display works without the ESP32.** D- (display to board) goes
  through an analog switch on the machine side. By default it connects the
  display straight to the machine, like a cable. The ESP32 is only put in
  line while it sends a heartbeat: a steady train of pulses, about 500 a
  second. A diode pump turns the pulses into a voltage, and a Schmitt buffer
  switches the ESP32 in once that voltage is up. It takes about ten pulses
  in a row or more, so the single glitch the ESP32 puts on its pins at
  power-up cannot do it. When the pulses stop (ESP32 unpowered, crashed,
  rebooting, updating) the switch drops back to straight-through 0.15 to
  0.3 s later (calculated, see Firmware).
- **AUTO / BYPASS slide switch.** BYPASS empties the pump, so the ESP32 can
  never be switched in, and joins the two D- pins with the switch's own
  metal contact. Which end of the slider is which has not been established
  from C&K's drawing: check on the first board and mark the case.
- **Sees what the machine sees.** The ESP32 reads D- on the machine's side of
  the switch as well as on the display's side, and reads the switch's state.
- **One isolator.** A six-channel ISO7762 carries four lines from the machine
  to the ESP32 and two back. This is functional isolation: it keeps the two
  grounds and supplies apart. It is not a rated safety barrier (see The
  board).
- **USB-C POWER IN.** 5 V, 3 A charger. Power only; its data pins are not
  connected. The ESP32 reads the two CC pins to learn what the charger can
  supply.
- **USB-C TABLET.** A USB Type-C source that runs itself (TI TPS25821), and
  the ESP32's USB data. See The tablet port below.
- **Level sensor.** Three I2C sockets on one bus: two Qwiic (JST-SH) and one
  JST-PH for the 1 m cable to the tank cover. 3.3 V from the ESP side, 2.2 k
  pull-ups on the board. Run the bus at 100 kHz.
- **Expansion header.** Twelve right-angle pins on the right edge: 3.3 V,
  5 V, ground and nine GPIO, enough for an SPI e-ink panel with touch, wired
  with plug-on jumper leads. See Pins.
- **UART header.** Three right-angle pins on the bottom edge (ground, TX,
  RX) for the first flash and for recovery.
- Reset and boot buttons pressed from the board edge, four lights and
  nineteen test points.

## The tablet port

The TABLET socket is a USB Type-C source built around TI's TPS25821, a
controller with the power switch inside it. It needs no firmware to follow
the Type-C rules:

- With nothing attached there is no 5 V on the socket (TI gives 90 to 250 k
  from its output to ground in that state).
- When a device puts its pull-down on one CC pin, the chip switches 5 V on
  and tells the device it may draw 1.5 A (its CHG pin is tied high). It
  limits at about 1.7 A.
- When the device is unplugged it switches off and discharges the socket.
- A charger or a computer plugged into this socket by mistake does not look
  like a device to it, so it gets no 5 V from the board.

What the firmware still decides:

- The chip's enable pin is on GPIO15 with a pull-down. Until firmware drives
  it high the whole port is off, so a board with no firmware, or with the
  ESP32 in reset, does not charge the tablet.
- The firmware should enable the port only when POWER IN's CC pins say the
  charger can give 3 A (see Pins). The port always offers 1.5 A, and the
  rest of the ESP side needs up to 0.5 A more.
- GPIO1 goes low while a device is attached. GPIO38 goes low on a fault
  (over-current or over-temperature).

This was chosen so that a different tablet, or a new one, works without a
firmware change. Not tested, because nothing is built: that the Bigme tablet
charges from it; data and charge together with the ESP32 as USB host; the
voltage dip when a tablet attaches. TI suggests 120 uF at the chip's input
for that dip. This board has 7.0 uF facing the charger in total (2.2 uF at
the regulator, 4.7 uF and 100 nF at the chip), 7.7 uF if every part is 10 %
high, because a Type-C device (which is what POWER IN is to the charger) may
show the charger no more than 10 uF. Rev C had 9.5 uF, which passed only at
nominal values. The regulator asks for at least 1 uF at its input.

The USB protection chip on the tablet's data lines (U8) has a clamp pin
that is normally tied to the socket's 5 V. Here it is tied to the board's
own 5 V instead. Tied to the socket, the ESP32's 3.3 V pull-up on D+ could
have leaked through the chip's diode onto the tablet port's 5 V pin while
the port was switched off. ST's datasheet describes the pin as going to
the supply rail (it calls the rail VCC in its layout advice), so this is a
normal way to use it.

## Firmware

The board needs its own firmware configuration. The one in this repository
is for the jumper build and must not be flashed onto this board as it is:

- GPIO7 is an input here (the read-back). The jumper build drives it as an
  output. The 330 ohm resistors on the isolator's outputs limit the current
  if that ever happens, but the read-back would not work.
- The heartbeat on GPIO21 is new. It has to be toggled by the link task
  itself, once per pass, not by a hardware timer: a timer would keep running
  after the firmware has crashed.
- The heartbeat must be a square wave close to half high, half low, at 250
  to 1000 Hz, with each level lasting at least 0.5 ms. Short pulses do not
  arm the detector: at 500 Hz with 50 microsecond pulses the calculation
  gives about 2.06 V, which may or may not reach the level that switches
  the ESP32 in (an estimate, see below).
- The firmware should start the heartbeat only between frames, wait for the
  switch state (GPIO16) to go high before it relies on its replies reaching
  the machine, and stop the heartbeat before an update. The switch itself
  changes over tens of milliseconds after the heartbeat starts or stops, so
  it can still land in the middle of a frame.
- GPIO4 (the reply line) has a pull-up, so it idles high while the ESP32 is
  in reset.
- Tablet port: enable with GPIO15 once GPIO9 or GPIO10 shows a 3 A charger;
  GPIO1 low means a device is attached; GPIO38 low means a fault.

Calculated for the detector as drawn (1 k, 220 nF, BAT54S, 2.2 uF, 120 k),
with a 0 to 3.3 V square wave at half duty. These are from the second
review's model, not from a measurement:

| Heartbeat | Detector voltage | Pulses to switch in | Drop-out after the last pulse |
|---|---|---|---|
| 250 Hz | 2.43 to 2.46 V | 10 to 18 | 0.15 to 0.26 s |
| 500 Hz | 2.61 to 2.62 V | 10 to 16 | 0.17 to 0.28 s |
| 1 kHz | 2.69 to 2.70 V | 11 to 18 | 0.18 to 0.28 s |

The buffer switches in somewhere around 1.6 to 2.1 V at 3.3 V. Those two
numbers are estimates, drawn between the figures TI gives for 3 V and
4.5 V; TI states no limits at 3.3 V. Measure HB_M, RES, MODE and BRD_DM on
the first board (test points 8, 10, 9 and 6), including through a reset of
the ESP32 and with the heartbeat interrupted.

## Flashing and recovery

Normal updates go over the air, as now.

First flash, or a board that no longer answers on Wi-Fi:

1. Power the board from POWER IN. Unplug the tablet cable, so the BOOT
   button between the two USB-C sockets can be reached.
2. Connect a 3.3 V USB serial adapter to the UART header on the bottom edge.
   The pins are marked G, TX and RX: adapter ground to G, adapter RX to TX,
   adapter TX to RX. Do not connect the adapter's 3.3 V or 5 V pin.
3. Hold BOOT, press and release RESET, release BOOT. The ESP32 is now in
   its built-in loader, which no firmware can overwrite.
4. Flash with esptool or ESPHome over that serial port, then press RESET.

A bricked ESP32 does not stop the machine being used: with no heartbeat the
display is connected straight through.

Second way, not tried: a computer on the TABLET socket with a USB A-to-C
cable, board powered from POWER IN, same BOOT and RESET sequence. The
ESP32's own USB is on that socket. A C-to-C cable from a computer will
probably not work, because both ends are then sources.

## Where it goes

Under the machine, front left, in a 3D-printed case that sits on the counter.
From Rocket's published material (no measurements taken on the machine):

- The body is 310 x 440 x 385 mm (width x depth x height, Rocket's 2022
  range brochure).
- The gap under the body is about 55 mm. Rocket publishes no figure for it;
  this is scaled from the front-on photo in the same brochure against the
  310 mm width (the two published dimensions disagree by 9 % in that photo,
  so 50 to 60 mm). The feet are height-adjustable.
- The display cable leaves the machine low at the front left, where the
  display pod hangs, so the two USB-A cables are short.
- The tank cover is at the top rear (parts catalogue Ed. 10.2024, Bodywork,
  item 3). From under the front of the machine, along the base, up the back
  and over the top is about 440 + 385 + 100 mm, so the level sensor needs a
  cable of about 1 m. That is too long for a stock Qwiic lead, hence the
  JST-PH socket.

What that means for the board:

- Case no taller than 25 mm, closed on top (drips), standing on short feet.
  The tallest part is the USB-A socket, about 7 mm above the board.
- Every connector enters from a board edge, and the two buttons are pushed
  from the bottom edge. The slide switch is the one part worked from above:
  the lid needs a slot over it, or it is set once before the lid goes on.
- The pins of the two right-angle headers stick out about 6 mm past the
  board edge (UART at the bottom, expansion on the right). The case wall
  should shroud them, with an opening for the plugs.
- All fitted parts are placed by the assembler, the two pin headers
  included.

## Power

The ESP side runs from its own USB-C charger (5 V, 3 A), and the tablet
charges from the same charger through the board. So the tablet's charger
moves to the board and there is still one power cable.

Running it from the display's 5 V instead:

- The tablet cannot. It wants up to 7.5 W; the display supply was sized for
  a small screen.
- The ESP32 could, if the machine's 5 V has the headroom: about 0.1 A on
  average, with bursts to 0.4 A or so when the radio transmits. Nobody knows
  that headroom. The line already reads 4.8 V with just the display on it.
  If it sags, it is the machine's own controller that browns out.
- It joins the machine's ground to the ESP side's, so the isolation is gone
  (the board still works).

The board carries the option without committing to it: two solder jumpers
(MACH PWR through a Schottky diode, MACH GND), both open as built. The safe
time to close them is once the stock display is unplugged for good, because
the ESP side then draws about what the display did. With both closed and no
charger plugged in, the machine's 5 V also appears on the POWER IN socket's
pins.

## Pins

| ESP32 pin | Use |
|---|---|
| GPIO4 | Replies to the machine (D- out), as in the jumper build. Pulled up |
| GPIO5 | Display's D-, as in the jumper build |
| GPIO6 | Machine's D+, as in the jumper build |
| GPIO7 | D- as the machine sees it (read-back). Input |
| GPIO21 | Heartbeat out: a square wave while the ESP32 wants to be in line |
| GPIO16 | Switch state in (high = ESP32 in line) |
| GPIO17, GPIO18 | I2C SDA, SCL |
| GPIO19, GPIO20 | USB D-, D+, to the TABLET port |
| GPIO9, GPIO10 | Charger capability: half the voltage on POWER IN's CC1, CC2 |
| GPIO15 | Tablet port enable (held off by a pull-down) |
| GPIO1 | Tablet attached, active low |
| GPIO38 | Tablet port fault, active low |
| GPIO42 | Status light |
| GPIO0, EN | BOOT and RESET buttons |
| TXD0, RXD0 | UART header |
| GPIO8, GPIO11 to GPIO14, GPIO39, GPIO40, GPIO41, GPIO2 | Expansion header, pins 4 to 12 |

The heartbeat is on GPIO21 because GPIO1 to GPIO20 can glitch low for about
60 microseconds when the ESP32 powers up (Espressif's datasheet, table 2-2).

Reading the charger: only one of POWER IN's two CC pins carries a voltage,
depending on which way up the plug is. The ESP32 sees half of it through a
100 k over 100 k divider: about 0.21 V for a default USB supply, 0.47 V for
a 1.5 A charger and 0.83 V for a 3 A charger. The firmware's decision
levels are 0.330 V and 0.615 V at the pin: the USB Type-C specification's
own thresholds for a device (0.66 V and 1.23 V on CC) halved. Under 0.10 V
on both pins means nothing is plugged in. Each pin has 100 nF to ground
beside the module, and the divider is 50 k seen from the pin, so allow
about 25 ms after a change before trusting a reading. The divider keeps
the pin away from 1.4 to 2.0 V, where Espressif says an ADC pin must not
sit while the chip starts.

Expansion header (right edge, pin 1 at the top). The silkscreen marks pin 1
`3V3`, pin 2 `5V`, pin 3 `GND` and pin 12 `IO2`, each label level with its
own pin:

| Pin | Signal | Suggested use with an SPI e-ink panel |
|---|---|---|
| 1 | 3.3 V | panel supply |
| 2 | 5 V | |
| 3 | ground | |
| 4 | GPIO8 | touch reset |
| 5 | GPIO11 | MOSI |
| 6 | GPIO12 | SCK |
| 7 | GPIO13 | CS |
| 8 | GPIO14 | DC |
| 9 | GPIO39 | RST |
| 10 | GPIO40 | BUSY |
| 11 | GPIO41 | touch interrupt |
| 12 | GPIO2 | spare; can read an analog voltage |

Any of the nine can take any of those roles in firmware. A touch
controller's I2C goes on one of the Qwiic sockets (GPIO17 and GPIO18).

## The board

- 100 x 55 mm, 2 layers, every part on the top. The nineteen test points are
  bare pads on the bottom, each with its net name in the bottom silkscreen
  (0.15 mm strokes). Vias are covered by solder mask.
- It grew from 82 to 100 mm wide in rev C to make room on the edges for the
  two right-angle headers.
- Four M3 holes: three in corners, the fourth on the top edge at
  (90.0, 3.5) mm, 25 mm from the nearest corner of the antenna.
- Three fiducials in an L: bottom left (6.0, 47.2), bottom right
  (84.6, 45.0) and top left (13.0, 6.2). The copper dot of each is at least
  5.5 mm from every edge (5.5, 9.5 and 5.7 mm), and no track, via, ground
  pour or silkscreen comes within 1.5 mm of its centre (measured on the
  filled board).
- Left edge: the two USB-A sockets (MACHINE above DISPLAY), placed with their
  shell stakes 9.00 mm from the board edge as GCT's drawing asks, so the
  mouths overhang the edge by about 1.3 mm.
- Bottom edge, left to right: RESET button, USB-C TABLET, BOOT button, USB-C
  POWER IN, the UART header, the two Qwiic sockets. With both USB-C cables
  plugged in the BOOT button sits between their plugs: unplug the tablet
  cable to reach it.
- The USB-C sockets sit with their two locating pegs 5.79 mm from the edge,
  which is where HRO's drawing puts the board edge (rev B had read that
  dimension as running to the rear shell slots and was 0.53 mm out). Their
  front shell slots are 0.6 x 1.4 mm as in that drawing (KiCad's footprint
  has 1.2). What still differs from the drawing: KiCad's signal lands are
  1.45 mm long where HRO draws 1.14 mm, and start 0.72 mm from the peg line
  where HRO draws 0.50 mm (longer, and further inboard); the shell slots
  come out 0.03 mm from HRO's positions; the peg holes are 0.65 mm where HRO
  draws 0.60 mm.
- Right edge: the expansion header at the top, the JST-PH LEVEL socket
  below it.
- Top edge: the ESP32 module with its antenna at the edge and no copper
  under or beside it. The twelve vias KiCad's footprint puts in the module's
  ground pad are removed; the pad is tied to ground by a track.
- Isolation: a 2.8 mm strip with no copper from top to bottom at x = 29.6 to
  32.4 mm, crossed only by U2 and by the pads of the two open solder
  jumpers. The pads of each jumper are 0.3 mm apart, and that is the
  smallest gap between the two sides. Machine ground and ESP ground are
  separate pours on both layers, each stitched top to bottom with vias.
  `gen_pcb.py` refuses to finish if any track is on the wrong side.
- The charger-to-tablet path: VBUS_IN and +5V are 1.0 mm wide, narrowing to
  0.6 mm only at the sockets' 0.6 mm pads. The fuse sits above POWER IN and
  the tablet controller U7 between the fuse and TABLET. U7's pads are
  0.25 mm wide: its output leaves on a 0.25 mm neck about 1 mm long and
  runs on at 0.6 mm to the socket. The other supplies are 0.5 mm, signals
  0.2 mm, 0.15 mm minimum clearance.
- Every supply pin has its capacitor within 2.5 mm, pad centre to pad centre.
  The 3.3 V regulator's tab sits solid in the ground pour. U7's ground pad
  has a via at each end.
- No top-layer track runs under either USB-C socket's metal shell, except
  the tablet socket's D- joining its two pads directly behind the pad row.
- The USB pair is laid by hand, not by the autorouter: two 0.2 mm tracks
  0.2 mm apart, on the top layer only with no vias, from the module's pads
  down to the protection chip and on to the socket. From the module's pad
  to the socket's pad, D+ is 27.87 mm (pad A6) or 26.87 mm (B6) and D- is
  31.55 mm (A7) or 28.54 mm (B7), so the two lines differ by 3.7 mm with the
  plug one way up and 1.7 mm the other.
- Ground under the pair: `gen_pcb.py` tests every bottom-layer track on the
  board against every segment of the pair, from the module's pads to the
  socket's pads, and refuses to finish if one comes under it. One crossing
  is allowed and reported, and only that exact track: the link from the
  protection chip's clamp pin to 5 V. The pin sits between the two data
  lines, so the link has to cross under D+ once, at a right angle; the
  ground under D+ is open for 0.9 mm there (measured on the filled board). The ground under D- is whole
  (checked on the filled board at every 0.05 mm of both lines). The
  impedance of the pair is not controlled on this 2-layer board.
- Under the tablet socket's shell there is still one piece of signal
  copper: the link that joins D-'s two pads, 0.28 mm behind the pad row. The
  socket's four data pads alternate D-, D+, D-, D+, so one of the two lines
  has to be joined behind the row or through a via; it is covered by solder
  mask.
- Laid by hand as well: both USB-C sockets' power pads and their links on
  the bottom layer; everything between the tablet socket and U7 (its supply,
  output, reference resistor, ground pad and both CC lines); the heartbeat
  line from the module; the protection chip's link to 5 V. CC1 of the
  tablet socket is on the far side of the USB pair from U7, so it goes round
  on the bottom, under the socket between its shell stakes; its via is
  1.25 mm from D-.
- Where the autorouter joins a hand-laid track in the middle, `gen_pcb.py`
  cuts the hand-laid segment at that point (and drops router segments
  shorter than 0.01 mm), so that KiCad's rule check sees the joint.
- The rest is routed by Freerouting 1.9.0 from `route.dsn`.

The footprint-against-library check in KiCad's DRC stays switched off,
because three library footprints are changed here on purpose (module vias
removed, USB-C slots lengthened, fitted flags). The silkscreen overlap checks
are off too.

## Parts

`bom.csv` gives a manufacturer and part number for every fitted part, plus
the LCSC number where one is known, for an assembler that buys by part
number. `assembly-notes.md` is the sheet to send with the files.

- Pinouts of the ICs, the BAT54S and the connectors were compared with the
  manufacturers' datasheets (see `reviews/` and below).
- U5 must be the AP7361C-33E-13. The -33ER has its pins the other way round.
- U2 must be the plain ISO7762DWR. The ISO7762F's outputs default low.
- U7, the TPS25821DSSR, has no symbol in KiCad's library. Its symbol is in
  `bridge.kicad_sym` in this folder, with the pin numbers from TI's
  datasheet. LCSC showed it out of stock on 2026-12-04; TI lists it as
  active.
- The GCT USB-A socket is marked "not recommended for new designs" by GCT.
  It was kept for this one board because its KiCad footprint matched the
  drawing exactly.
- Not confirmed: the LCSC numbers of the 330 ohm, 470 ohm and 120 k
  resistors (their Uniroyal part numbers follow the series pattern and were
  not looked up one by one). Any equivalent part of the stated value and
  size will do for these.

## Checked against datasheets

- SN74LVC1G3157: pin 3 (B1) connects to A while S is low, pin 1 (B2) while S
  is high. So the display is on B1 and the ESP32's line on B2.
- SN74LVC1G17 (TI SCES351Y): DBV pins 1 NC, 2 A, 3 GND, 4 Y, 5 VCC. At
  3 V the rising threshold is 1.48 to 1.92 V and the falling threshold 0.89
  to 1.2 V; at 4.5 V, 2.19 to 2.74 V and 1.51 to 1.97 V. Between those, at
  the 3.3 V used here, the rising threshold is 2.1 V at most.
- The pump (1 k, 220 nF, BAT54S, 2.2 uF, 120 k): at 500 Hz it settles at
  about 2.6 V, or 2.4 V with a low supply and the diodes at their 1 mA
  drop, which leaves at least 0.3 V over the threshold. One pulse lifts it
  0.25 V, against a threshold of at least 1.48 V. The first draft had 150 k;
  120 k was chosen to keep the drop-out under 0.3 s. The second review's
  fuller model is the table under Firmware.
- BAT54S (Diodes Inc. DS11005): pin 1 is the first diode's anode, pin 2 the
  second diode's cathode, pin 3 the middle. So ground, PUMP and RES are on
  pins 1, 3 and 2.
- TPS25821 (TI SLVSE24C): DSS package, WSON-12, 3 x 2 mm. Pins 1 and 2 IN,
  3 CHG, 4 EN, 5 FAULT, 6 SINK, 7 POL, 8 REF, 9 CC1, 10 GND, 11 CC2, 12 OUT,
  ground pad underneath. CHG high advertises 1.5 A, low the USB default. EN
  low turns everything off and leaves the three open-drain outputs open.
  REF wants 100 k, 0.5 %, to ground. FAULT, SINK and POL are open-drain and
  may be pulled up to anything up to 5.5 V. TI asks for at least 0.1 uF at
  IN and less than 10 uF at OUT. Its land pattern (0.25 x 0.5 mm pads at
  0.5 mm pitch, rows 1.9 mm apart, ground pad 1.0 x 2.65 mm) is the same as
  KiCad's `WSON-12-1EP_3x2mm_P0.5mm_EP1x2.65`, which is the footprint used.
- ISO7762: channels A to D run from side 1 to side 2, E and F from side 2 to
  side 1. The plain part's outputs go high when the input side is unpowered,
  which is the idle level of a UART line and never pumps the detector.
- AP7361C-33E in SOT-223: 1 IN, 2 GND, 3 OUT.
- GCT USB1046 and HRO TYPE-C-31-M-12 pad order and land patterns, JST SH and
  PH pin 1 positions, C&K JS202011JCQN contact pairs: see the review.

## Design reviews

`reviews/2026-12-04-astra-review.md` is the review of rev A, and
`reviews/2026-12-04-astra-review-rev-b.md` the review of rev B, and
`reviews/2026-12-04-astra-review-rev-c.md` the review of rev C. The second
and third files each end with what the next revision did about the
findings. Rev D itself has not been reviewed.

What is still open after rev D:

- A reset of the ESP32 while it is in line leaves it in line until the
  detector drops out, 0.15 to 0.3 s later. Nothing on the board cuts that
  short.
- If the machine-side 3.3 V regulator fails while the machine is on, the
  analog switch is unpowered and loads the line. Neither the automatic
  fall-back nor BYPASS is then certain to give a working display.
- Swapped MACHINE and DISPLAY cables: no damage expected (470 ohm in the
  ESP32's line), but the display does not work until they are swapped back.
- A changeover of the switch can cut a reply in two. What the machine does
  with a cut reply is not known.
- The I2C cable to the level sensor has no specification yet. Run the bus at
  100 kHz and measure SDA and SCL at the sensor with the pump running.
- The voltage at the tablet under 1.5 A, and the current when the charger
  is plugged in, are not measured.
- The USB pair's impedance is not controlled, and its two lines differ in
  length by up to 3.7 mm. Full-speed USB usually tolerates this; it has not
  been tried.
- Closing both machine-power jumpers puts the machine's 5 V on the POWER IN
  socket's pins when no charger is plugged in.

## Files

| File | What |
|---|---|
| `gen_sch.py` | The circuit, as a netlist in Python, and the parts list. The source of truth |
| `bridge.kicad_sym` | Symbols for parts KiCad's library does not have (the TPS25821) |
| `bridge-board.kicad_sch` | Generated schematic. Opens in KiCad 9. Don't edit by hand |
| `bridge-board.pdf` | The schematic as a PDF |
| `nets.txt` | Every net and the pins on it |
| `bom.csv` | Every part with value, footprint, manufacturer, part number, LCSC number and notes |
| `bom-pcbway.csv` | The same parts, one line per part number with its quantity, in the columns PCBWay asks for |
| `assembly-notes.md` | What the assembler needs to know, and what to ask them before ordering |
| `erc.rpt` | KiCad's electrical rules check (0 errors, 0 warnings) |
| `block.py`, `block.png` | The block diagram |
| `gen_pcb.py` | The board: placement table, outline, rules, isolation gap, hand-laid tracks, pours, checks |
| `bridge-board.kicad_pcb` | Generated and routed board. Opens in KiCad 9 |
| `drc.rpt` | KiCad's design rules check (0 violations, 0 unconnected) |
| `gerbers/` | Gerbers, drill files and `positions.csv` (placement file) |
| `bridge-board.step` | The bare board (outline and holes) for designing the case; no part bodies |
| `gen_pcb.py pads REF...` | Prints where a part's pads are, for laying tracks by hand |
| `board-top.png`, `board-bottom.png` | Renders of the bare board |
| `reviews/` | Design reviews |
| `build.sh` | Rebuilds all of it in the `kicad/kicad:9.0` Docker image; `./build.sh route` places and routes again (about 2 minutes) |

The schematic is drawn by label: each pin carries its net's name and there are
no wires. It is laid out in blocks and KiCad checks it like any other, but it
is plainer to look at than a hand-drawn one.

## Not checked yet

- The USB protection chip (U8) now clamps to the always-on 5 V rail through a
  15.7 mm track with no capacitor of its own; ST's example shows a 100 nF
  beside the chip. With POWER IN unplugged, a device that drives a USB data
  line high on the TABLET port could feed a little current into that rail.
  Both are things to measure on the first board (rev D review, finding 1).

- Nothing has been built, so nothing electrical has been measured: the
  detector's voltage and timing, the tablet port's behaviour and its voltage
  under 1.5 A, the regulator's temperature in a closed case, Wi-Fi range
  under the machine.
- What the machine does when the switch changes over in the middle of a
  frame, and whether its receiver accepts what arrives at J1.
- Rev D has not had an independent review. Its routing passes the rule
  check; nobody has looked it over track by track.
- The HRO USB-C sockets' signal lands differ from HRO's drawing (see The
  board); that is a question for the assembler, in `assembly-notes.md`.
- The land patterns of the USB-A, USB-C and JST sockets, the slide switch,
  the TPS25821 and the other ICs were compared with the makers' drawings.
  Not compared: the Alps side button (KiCad's footprint is named for it),
  the BAT54S and SN74LVC1G17 packages (standard SOT-23 and SOT-23-5), the
  two pin headers, the LEDs, the diode and the fuse.
- The slide switch's direction (which end is BYPASS).
- Whether the tablet takes data and charge together with the ESP32 as host,
  and flashing through the TABLET port. Recovery through the UART header
  has not been tried either, though it uses nothing but the ESP32's own
  loader.
- The gap under the machine, on the machine itself, and how much current the
  machine's 5 V can give (see Power).
- The STEP file and the renders show the bare board only: the Docker image
  has no 3D models of the parts, so connector overhang, the header pins past
  the edge and heights have not been checked in a populated model.
- What the assembler says about the overhanging sockets and header pins and
  the antenna at the edge when they panelize the board (questions in
  `assembly-notes.md`).
