# Design review of rev B, GPT-6.2 Astra via Codex, 2026-12-04, of commit 221a060

## Rev A findings

I reviewed Rev B at `221a060`. All 285 connected reference/pin assignments in the saved PCB agree with `nets.txt` across 66 nets. The saved reports show zero ERC messages, DRC violations and unconnected pads. Coordinates below are millimetres from the top-left board corner, viewed from above. [PCB](../bridge-board.kicad_pcb:80) · [Netlist](../nets.txt:1) · [ERC](../erc.rpt:6) · [DRC](../drc.rpt:5)

| # | Rev A finding | Status | Rev B evidence |
|---|---|---|---|
| 1 | Boot glitch selects ESP TX | **Fixed** for a cold start with healthy machine power | GPIO21 has a 10 kΩ pull-down. From a discharged reservoir, one full rising edge produces about 0.28 V. That is well below U3’s rising threshold. A warm reset while already selected remains a separate failure case. [Heartbeat circuit](../gen_sch.py:295) · [GPIO bias](../gen_sch.py:396) |
| 2 | Firmware drives the read-back pin | **Partly fixed** | J1.2 still feeds U2 through R9. R14 now puts 330 Ω between U2.13 and GPIO7, limiting opposing 3.3 V drivers to about 10 mA. The checked-in firmware still configures GPIO7 as an output. [Nets](../nets.txt:37) · [Firmware](../../../rocket-bridge.yaml:173) |
| 3 | HRO slots and board-edge datum | **Partly fixed** | Front plated slots are now 0.60 × 1.40 mm and rear slots are 0.60 × 1.70 mm. The **datum error got worse**. HRO dimensions the locating pegs at 5.79 mm from the edge. Rev A measured 5.95 mm and Rev B measures 5.26 mm. [HRO land drawing](/tmp/bridge-parts-check/ds/lcsc_C165948/land-1.png) · [J3 pads](../bridge-board.kicad_pcb:16408) |
| 4 | Tablet attach/detach cannot work | **Partly fixed** | R20/R21 now advertise from unswitched 3.3 V. Both CC pins reach ADC1 and R24 holds EN low. A sink can be detected before VBUS turns on. The board lacks VBUS sensing, has an unsuitable permanent off-state discharge, and still needs attach firmware. [J4 circuit](../gen_sch.py:368) |
| 5 | Ambiguous USB assembly variant and incomplete BOM | **Partly fixed** | The cut-and-bridge USB selectors are gone. The placement file has 74 top-side parts and excludes J8, J9, JP3 and JP4. Both buttons have an exact MPN and the shell-soldering instructions are explicit. F1’s listed manufacturer conflicts with its order code, and C4 still says `unconfirmed`. [BOM](../bom.csv:5) · [Placements](../gerbers/positions.csv:66) · [Assembly notes](../assembly-notes.md:15) |
| 6 | USB-A placement and swapped cables | **Partly fixed** | Both stake centres are at `x=9.00`, the mouths project 1.28 mm, and the legends clear the shells. These match GCT’s drawing. Swapping cables can still connect transmitters, although R2 now limits 3.3 V contention to about 7 mA. Cable continuity and enclosure fit remain open. [GCT drawing](https://gct.co/files/drawings/usb1046.pdf) · [J1 footprint](../bridge-board.kicad_pcb:4932) · [R2](../gen_sch.py:289) |
| 7 | BYPASS release and failed machine rail | **Partly fixed** | SW1 closes pads 2–1 and 5–4 together. Releasing a settled BYPASS with HB stuck low no longer triggers a watchdog pulse. U4 and the U2 input taps still load live D− if `3V3_M` fails. An automatic handover can still split a frame. [SW1](../gen_sch.py:307) · [TI U4 operating limits](https://www.ti.com/lit/ds/symlink/sn74lvc1g3157.pdf) |
| 8 | Insufficient tablet voltage margin | **Partly fixed** | F1.2 to U7.5 is now 6.04 mm, down from 40.10 mm. The positive copper path costs roughly 19–32 mV at 1.5 A on individual contact paths. U7 and F1 account for considerably more. [Power copper](../bridge-board.kicad_pcb:19693) · [Stack-up](../gerbers/bridge-board-job.gbrjob:97) |
| 9 | Remote regulator and bypass capacitors | **Fixed** for the layout finding | U5 IN–C11 and OUT–C12 each measure 2.10 mm along the positive trace. U1’s corresponding routes are 1.69 mm. U3–C6 is 2.19 mm and U4–C3 is 2.09 mm. U7 IN–C13 is 3.46 mm routed despite 2.49 mm between centres. U5’s grounded tab has a solid pour connection. [Placement](../gen_pcb.py:74) · [U5 PCB](../bridge-board.kicad_pcb:12912) |
| 10 | USB pair separation and return path | **Partly fixed** | Both signals now stay on top with zero signal vias. Most of the common run is paired. The saved copper shows HB crossing beneath **both** signals at the module, and further reference-plane breaks near U8 and J4. [USB tracks](../bridge-board.kicad_pcb:26886) · [HB crossing](../bridge-board.kicad_pcb:25147) |
| 11 | Isolation gap and optional power backfeed | **Partly fixed** | Both ground pours stop at `x=29.5` and resume at `32.5`. The only tracks entering the strip are the intended jumper approaches, with no vias in it. The 0.30 mm exposed gap at JP3 `(31,9)` and JP4 `(31,12.5)` supports the revised functional-isolation description. Closing both jumpers still energizes J3 VBUS through D5 and F1. [JP3](../bridge-board.kicad_pcb:7906) · [Optional feed](../gen_sch.py:357) |
| 12 | Mechanical fit and RF clearance | **Partly fixed** | H4 `(78.5,12.6)` is now about 15 mm from the antenna corner **to the hole centre**. A metal screw head is closer. The antenna keep-out exists on both layers, but FR-4 remains under the antenna and the STEP contains only the board. J5/J6/J7 mouths are about 0.73–0.74 mm inboard. [Antenna keep-out](../bridge-board.kicad_pcb:3285) · [STEP](../bridge-board.step:44) · [Espressif placement guidance](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32s3/pcb-layout-design.html#general-principles-of-pcb-layout-for-modules-positioning-a-module-on-a-base-board) |
| 13 | One-metre I²C harness needs a specification | **Not fixed** | The socket order remains `GND, 3V3, SDA, SCL`, with 2.2 kΩ pull-ups. The README now specifies 100 kHz. There is still no end-to-end harness definition or far-end measurement. At 400 pF those pull-ups give a calculated 0.75 µs rise time against a 1 µs limit. [Socket wiring](../gen_sch.py:406) · [TI pull-up calculation](https://www.ti.com/lit/an/slva689/slva689.pdf) |
| 14 | Pad 41, test labels and panel tooling | **Partly fixed** | All twelve exposed-pad drills are gone. All nineteen bottom test points carry the correct mirrored net name, including the two grounds. Three fiducials exist, but their arrangement, FID1 clearance and the legend stroke need CAM attention. [Pad 41](../bridge-board.kicad_pcb:3275) · [Bottom labels](../bridge-board.kicad_pcb:19343) · [FID1](../bridge-board.kicad_pcb:11894) |

## New findings, ranked

### Blockers for releasing the build

**1. The tablet source cannot check for externally driven VBUS, and its disabled impedance conflicts with the Type-C specification.** J4 VBUS goes to U7 OUT, C14 and U8 pin 5. There is no MCU sense connection. Type-C R2.0 requires `vSafe0V` and exactly one stable Rd for 100–200 ms before normal source attachment. Table 4-2 also specifies at least **72.4 kΩ** from VBUS to ground for this resistor-Rp source while unattached. With the board powered, the ordered TPS2069CDBVR connects a **470 Ω typical** discharge whenever disabled. Firmware cannot remove it. Fixed Rp also advertises 1.5 A while firmware is absent or the upstream supply cannot support the load. Use a source controller or equivalent circuitry that qualifies CC and VBUS, gates advertisement on available input power, and disconnects the discharge after detach. [VBUS net](../nets.txt:65) · [USB Type-C R2.0, §4.4.2 and §4.5.2.2.8](https://www.usb.org/sites/default/files/USB%20Type-C%20Spec%20R2.0%20-%20August%202019.pdf) · [TI TPS2069C, §§6.7 and 7.3.6](https://www.ti.com/lit/ds/symlink/tps2069c.pdf)

**2. The intended 3 A charger puts an ESP ADC pin in Espressif’s restricted startup voltage range.** J3’s 5.1 kΩ Rd gives approximately 0.42, 0.94 or **1.69 V** with the common 5 V resistor advertisements for default, 1.5 A or 3 A. R18/R19 are series resistors, so essentially that voltage reaches GPIO9 or GPIO10. Espressif calls for ADC GPIOs to stay **at or below 1.4 V or above 2.0 V for the first 5 ms** after `CHIP_PU` reaches 0.75 × VDD. A connected 3 A charger can hold the pin near 1.7 V through that interval. Delaying the first firmware read does not change the pin voltage. Scale or isolate the ADC branch while preserving the actual CC termination, then recalculate the detection thresholds. [J3 circuit](../gen_sch.py:345) · [Espressif ADC hardware guidance](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32s3/schematic-checklist.html#adc)

**3. Both HRO receptacles still need a mechanical correction.** The bottom edge is `y=55.00`. J3/J4 peg centres are at `49.74`, rear slot centres at `49.21`, and front slot centres at `53.39`. HRO’s 5.79 mm arrow ends at the **peg** centreline. Move both complete footprints **0.53 mm inboard**, from origin `y=52.34` to `51.81`, to put the pegs on datum. The current `F.Fab` lip overhang is 0.99 mm and would become 0.46 mm. Also overlay the signal lands before rerouting. HRO shows 0.50 mm from peg centreline to the nearer signal-land edge, versus 0.72 mm on the PCB. A larger land can be intentional, but the present footprint is not an exact drawing match. [HRO enlarged drawing](/tmp/bridge-parts-check/ds/lcsc_C165948/land-1.png) · [HRO full drawing](/tmp/bridge-parts-check/ds/lcsc_C165948/p-1.png) · [Saved J3 geometry](../bridge-board.kicad_pcb:16408)

### Should fix

**4. Use J8 for first flash and recovery, or give J4 a real device mode.** A powered board with U7 disabled **can enumerate through a data-capable A-to-C cable**. The legacy Type-A host already supplies VBUS and detects the ESP’s USB device pull-up on D+. It has no CC attach detector. GPIO19/20 reach J4 in both orientations. With normal factory eFuses, hold BOOT, pulse RESET and release BOOT to enter ROM download with GPIO0 low and GPIO46 at its default low. A source-only Type-C PC port and C-to-C cable see Rp at both ends and generally will not establish that connection. [USB data nets](../nets.txt:56) · [Espressif USB hardware](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32s3/schematic-checklist.html#usb) · [ROM boot selection](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/boot-mode-selection.html)

The A-to-C workaround has three electrical consequences:

- The cable’s 56 kΩ Rp to host VBUS meets the board’s 12 kΩ Rp to 3.3 V. At 5.00 V, the active CC and unloaded ADC input calculate to **3.60 V**. At 5.25 V they reach **3.64 V** before clamping. The 10 kΩ ADC resistor limits clamp current but provides no DC attenuation. Espressif lists `VDD + 0.3 V` as the upper input level. An unpowered board can also receive current through the Rp and input protection. [J4 resistors](../gen_sch.py:375) · [ST AN5225, table 5](https://www.st.com/resource/en/application_note/an5225-introduction-to-usb-typec-and-power-delivery-technologies-stmicroelectronics.pdf) · [Espressif module datasheet, table 6-3](https://www.espressif.com/sites/default/files/documentation/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf)
- Host 5 V goes directly to C14, U7 OUT and U8 VBUS. TI specifies OUT-to-IN blocking while disabled or in UVLO. With J3 powered and EN low, the host nevertheless supplies about **10.6 mA** to U7’s discharge. With J3 absent it should not power the ESP through U7. If firmware enables U7 while the PC is connected, the two 5 V sources can fight through the on-switch. U8 pin 5 is the correct 5 V ESD steering rail. It neither isolates VBUS nor supplies the ESP’s 3.3 V rail. [TI TPS2069C, §§7.3.3 and 7.3.6](https://www.ti.com/lit/ds/symlink/tps2069c.pdf) · [ST USBLC6-2](https://www.st.com/resource/en/datasheet/usblc6-2.pdf)
- For the one-board build, the simplest recovery procedure is J3 power plus a **3.3 V UART** on J8, using GND and crossed TX/RX with the existing buttons. For ordinary tablet operation the board takes the initial host/data role and the tablet the peripheral role. Charging while the *tablet* acts as USB host would require a different role arrangement. [UART header](../gen_sch.py:414) · [ST AN5225, §§4–6](https://www.st.com/resource/en/application_note/an5225-introduction-to-usb-typec-and-power-delivery-technologies-stmicroelectronics.pdf)

**5. Specify the heartbeat waveform and qualify warm resets.** I modeled the circuit as drawn with a 0–3.3 V square wave, 50% duty, nominal capacitors, the actual 1 kΩ charge path, 120 kΩ bleed, and a fixed 0.24 V per conducting BAT54S junction. The calculation includes incomplete charging and resetting of C4 on each half-cycle. For illustrative switching thresholds I interpolated TI’s 3.0 and 4.5 V rows to **1.62–2.08 V rising and 1.01–1.35 V falling**. TI does not specify those interpolated numbers as production limits at 3.3 V. Counts start with both capacitors discharged and count rising pulses. [Circuit](../gen_sch.py:295) · [Nexperia BAT54S, table 7](https://assets.nexperia.com/documents/data-sheet/BAT54S.pdf) · [TI SN74LVC1G17, table 5-1](https://www.ti.com/lit/ds/symlink/sn74lvc1g17.pdf)

| HB frequency | Steady RES, trough–peak | Pulses to arm | Dropout, stopped low | Dropout, stopped high |
|---|---:|---:|---:|---:|
| 250 Hz | 2.43–2.46 V | 10–18 | 154–231 ms | 172–256 ms |
| 500 Hz | 2.61–2.62 V | 10–16 | 173–249 ms | 191–275 ms |
| 1 kHz | 2.69–2.70 V | 11–18 | 181–258 ms | 200–284 ms |

At 500 Hz the first pulse reaches about 0.276 V. The low-state discharge time constant is `120 kΩ × 2.2 µF = 264 ms`. With HB stuck high, the upper diode can keep C4 coupled during discharge, taking the effective time constant toward 290 ms. Both static states eventually select the display. Timing depends on duty cycle as well as frequency. At 500 Hz with 50 µs high pulses the same model peaks at **2.06 V**, enough to miss the upper estimated arming threshold. At 50% duty, an illustrative 3.15 V swing and 0.32 V per diode gives **2.32–2.33 V** at 500 Hz. Effective capacitance, temperature, leakage and actual isolator swing prevent treating “at least nine pulses” or “under 0.3 s” as guarantees. Specify full cycles and minimum high/low widths, and measure TP8 `HB_M`, TP10 `RES`, TP9 `MODE` and TP6 `BRD_DM`. [Timing claims](../README.md:225) · [Probe nets](../gen_sch.py:322)

With machine power already good and ESP power absent, the non-F ISO7762 drives `HB_M` high. When the ESP side powers up, R28 holds the undriven input low and `HB_M` falls. Loss of ESP power can produce one last **rising** edge. Neither event cold-arms the circuit. With the machine side unpowered, TI defines the output as undetermined, including the supply transition region. A brief machine brownout can leave C5 charged, and a watchdog reset of an already selected ESP leaves GPIO4 transients connected until dropout. If immediate reversion on reset is required, add a reset/power-good inhibit. Starting HB between frames also does not establish the frame boundary tens of milliseconds later when U3 actually switches. [TI ISO7762, table 7-2](https://www.ti.com/lit/ds/symlink/iso7762.pdf) · [Takeover sequence](../README.md:68)

In BYPASS, R5 gives roughly **0.22 ms** discharge time constant and about 26 mA initial current from 2.6 V. With HB running at 500 Hz the model peaks near 0.10 V in sustained BYPASS. Closing the metal bypass can therefore briefly parallel the display and ESP drive before MODE falls. Returning to AUTO after a settled discharge requires fresh edges. On a healthy supply the slow RES ramp itself should **not chatter U4**. U3 has genuine Schmitt hysteresis, at least 0.51 V at TI’s 3 V test point, versus about 13 mV modeled ripple at 500 Hz. U4 receives U3’s digital output. Supply collapse and intermittent heartbeat bursts are separate ways to get repeated transitions. [SW1 and R5](../gen_sch.py:304) · [TI Schmitt characteristics](https://www.ti.com/lit/ds/symlink/sn74lvc1g17.pdf)

**6. The USB return-plane check misses actual crossings.** I traced from U6 pad centres to the individual J4 contacts, including the branches at the socket. The README’s 29.5/32.1 mm figures do not describe either complete mating orientation. [Hand routing](../gen_pcb.py:265) · [Saved data copper](../bridge-board.kicad_pcb:26886)

| J4 contact pair | D+ | D− | Skew |
|---|---:|---:|---:|
| A6 / A7 | 28.40 mm | 32.08 mm | 3.68 mm |
| B6 / B7 | 27.40 mm | 29.07 mm | 1.67 mm |

Bottom-layer HB crosses directly beneath both traces at `(47.0,22.78)` and `(47.0,24.05)`, outside the check rectangles. A bottom 3.3 V track crosses both at `y=44.44`. The clearance around `VBUS_TAB` interrupts the reference under the inner socket contacts near `x=44`. The long central section does have the intended ground underneath. Move the crossings, shorten the socket branches, and have PCBWay calculate the impedance from the actual stack-up and coplanar copper. The specified 0.20 mm width and gap over 1.51 mm FR-4 do not establish Espressif’s **90 Ω ±10%** target. Full-speed USB may still work in both orientations. [HB crossing](../bridge-board.kicad_pcb:25147) · [3.3 V crossing](../bridge-board.kicad_pcb:20345) · [VBUS branch](../bridge-board.kicad_pcb:27837) · [Espressif USB layout guidance](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32s3/pcb-layout-design.html#usb)

**7. Close the loaded-voltage and hot-plug budgets.** The actual positive-path lengths are **5.52–9.82 mm** from J3 to F1, **6.04 mm** from F1 to U7, and **11.77–22.97 mm** from U7 to J4. The socket ends include 0.60 mm necks and J4 has a **0.80 mm bottom link**. Summing length/width at 35 µm copper gives 12.6–21.6 mΩ for individual land-to-land paths. Parallel contacts share current. This estimate excludes via barrels, ground return and contacts. U7 adds **114 mV typical**, up to **182 mV** using TI’s 121 mΩ full-temperature maximum. F1’s sheet gives 10 mΩ initial minimum and 40 mΩ post-reflow maximum at 25 °C, equivalent to 15–60 mV at 1.5 A before the board’s own load. Measure J3, J4 and the tablet simultaneously under load. A low input voltage passes straight through these losses. [Power tracks](../bridge-board.kicad_pcb:27635) · [TI switch limits](https://www.ti.com/lit/ds/symlink/tps2069c.pdf) · [RUILON fuse datasheet](/tmp/bridge-parts-check/ds/lcsc_C702820/C702820.pdf)

J3 sees C11 and C13, **20 µF nominal**, through only the fuse. Type-C R2.0 table 4-3 limits sink capacitance to 10 µF before `Attached.SNK`. On the output side, C14 is only 22 µF nominal against TI’s 120 µF USB application guidance. Resolve the intended host-port capacitance and load-step requirement together with first-flash operation: extra output capacitance is exposed directly to the PC during an A-to-C flash. Use controlled input inrush and scope both attach and detach with the intended cables. [Power capacitors](../gen_sch.py:364) · [USB Type-C R2.0, §4.4.2](https://www.usb.org/sites/default/files/USB%20Type-C%20Spec%20R2.0%20-%20August%202019.pdf) · [TI §8.2.2.1](https://www.ti.com/lit/ds/symlink/tps2069c.pdf)

**8. Move J3 CC1 out from under the grounded shell.** `CC1_IN` leaves J3.A5 at `(59.75,48.295)` and runs on top from `(61.057,50.609)` to `(65.599,50.609)`. Solder mask is the insulation where it passes under the shell. Abrasion or solder at the stake can ground CC1 and prevent charger attachment in one orientation. CC2 already escapes to bottom. Reroute CC1 when moving J3, and check the shell underside against the revised lands. [Actual CC1 track](../bridge-board.kicad_pcb:21273)

**9. Correct the PCBWay package.** F1 `C702820` is **RUILON SMD1812P300TF/16**. The BOM names PTTC. For C4, Samsung **CL10B224KO8NNNC** meets 0603, 220 nF, X7R, ±10%, 16 V. D4’s existing `C2286` does resolve to Hubei KENTO `KT-0603R`. Put the approved MPNs and quantities into the quote BOM, retain the U2 non-F and U5 `-33E` restrictions, and have PCBWay confirm availability of the two GCT sockets. [BOM](../bom.csv:22) · [F1 distributor record](https://www.lcsc.com/product-detail/C702820.html) · [Samsung C4 specification](https://product.samsungsem.com/mlcc/CL10B224KO8NNN.do) · [D4 distributor record](https://www.lcsc.com/product-detail/C2286.html) · [PCBWay BOM guidance](https://www.pcbway.com/assembly-file-requirements.html)

The fiducials at `(4.5,45.5)`, `(36,36)` and `(72,9.5)` form a narrow triangle. The middle mark is only 6.44 mm off the line joining the other two. FID1’s copper edge is **4.0 mm** from the outline against PCBWay’s 5 mm guidance, and the plotted `R58` lettering comes within **0.64 mm of its centre**, inside the specified 1.0 mm clear radius. The bottom test names are readable in the render, but their **0.12 mm strokes** are below PCBWay’s published 0.15 mm legend minimum. Move the lettering, thicken the test labels, and request L-arranged panel fiducials, tooling holes and relieved rails clear of the connector mouths. The 0.30 mm ordinary drills and 0.15 mm via rings look compatible with PCBWay’s published process. PCBWay offers to design the panel. These findings can prompt CAM edits or a query without preventing a quote. [Plotted FID1 lettering](../gerbers/bridge-board-F_Silkscreen.gto:18) · [Bottom legend aperture](../gerbers/bridge-board-B_Silkscreen.gbo:14) · [PCBWay fiducial rules](https://www.pcbway.com/helpcenter/design_instruction/PCB_Panelization__Breakaway_Rails__Fiducial_Marks__Tooling_Holes.html) · [Manufacturing tolerances](https://www.pcbway.com/pcb_prototype/PCB_Manufacturing_tolerances.html) · [Panel service](https://www.pcbway.com/pcb_prototype/Panel_Requirements_for_Assembly.html)

### Notes

- **Normal J4 CC readings.** Both open pins sit at 3.3 V. A 5.1 kΩ sink gives `3.3 × 5.1 / (12 + 5.1) = 0.984 V` on the active pin. The other is open, or about 0.25 V with a nominal 1 kΩ Ra. The 10 kΩ sense resistors do not divide a high-impedance ADC input. For the 1.5 A advertisement, use the source-side decision thresholds of **0.40 V and 1.60 V**, distinguish Ra from Rd, and debounce both orientations. Open CC exceeds Espressif’s 2.9 V calibrated range at maximum attenuation, so treat it as an above-threshold reading. [USB Type-C R2.0, table 4-33](https://www.usb.org/sites/default/files/USB%20Type-C%20Spec%20R2.0%20-%20August%202019.pdf) · [Espressif ADC guidance](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32s3/schematic-checklist.html#adc)
- **Straps and startup glitches.** GPIO1/2/9/10 are ADC1 channels 0/1/8/9. Their typical 60 µs low-output glitches can briefly load CC through the sense resistors. GPIO15 has a **low** glitch, consistent with active-high U7 EN and its 10 kΩ pull-down. GPIO21 has no listed power-up glitch. None of those pins is a strap. GPIO0, 3, 45 and 46 are the straps, with only GPIO0 externally controlled here. GPIO41 on J9 is also MTDI/JTAG. GPIO47 is usable at 3.3 V on the specified **N16R8**. The 1.8 V GPIO47/48 caveat applies to the R16V variants. GPIO35–37 are correctly unused for the octal-PSRAM module. [Module pin assignments](../gen_sch.py:386) · [Espressif chip datasheet, tables 2-1 and 2-2](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf) · [Module datasheet, table 3-1](https://www.espressif.com/sites/default/files/documentation/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf)
- **Pad 41 is grounded.** At `(54.5,15.26)` the 3.9 mm square pad has a solid local top-ground fill and a 0.20 mm ground track. Pads 1 and 40 are grounded too. Nine 0.9 mm square paste openings give about **48% area coverage**, with no drills to wick solder. Espressif makes soldering the exposed pad optional for this module and identifies a thermal benefit. I would retain the via-free pad for this prototype and get stencil approval. [Pad 41](../bridge-board.kicad_pcb:3275) · [Ground track](../bridge-board.kicad_pcb:23047) · [Espressif module datasheet, peripheral schematics notes](https://www.espressif.com/sites/default/files/documentation/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf)

## Quote decision and verification limits

**GO for a one-board budgetary quote and PCBWay CAM review. NO-GO for fabrication or parts purchase from these exact files.** Mark the submission *engineering review, fabrication hold*. The items most likely to change the quoted board are J4’s source-control circuit, the input CC sensing and the two HRO placements. Include the corrected F1 identity and request PCBWay’s panel and stencil proposal.

I could not verify ROM enumeration on a physical PC, tablet data and charging together, heartbeat timing over production and temperature limits, or the Rocket receiver’s recovery from a truncated reply. Loaded voltage, hot-plug current, enclosed regulator temperature, RF range, harness operation, actual plug fit, part availability and PCBWay’s final DFM acceptance also remain unmeasured. The saved ERC/DRC reports were reviewed. No files were modified.


---

# What rev C did about it

Added 2026-12-04, after the review above. This section is not part of the
review. Rev C has not been reviewed.

Blockers:

1. Tablet source without VBUS sensing, and the switch's discharge: the
   TPS2069C, the two pull-ups and the firmware attach logic are replaced by
   a TPS25821 Type-C source controller with the switch inside it. It does
   attach, detach and discharge by itself, and TI gives 90 to 250 k from its
   output to ground with nothing attached. Enable is still under firmware
   control (GPIO15, pulled down), so that the port only comes on when the
   charger can supply it. It always advertises 1.5 A.
2. Charger CC voltage on an ADC pin at start-up: the ESP32 now reads half of
   it, through 100 k over 100 k. A 3 A charger gives 0.85 V at the pin.
3. HRO socket position: both sockets moved 0.53 mm inboard, so the two
   locating pegs are 5.79 mm from the board edge. The drawing was re-read at
   700 dpi to settle which feature the dimension runs to; it is the peg
   line. The lands still differ from the drawing in length and offset (see
   the README, The board).

Should fix:

4. First flash and recovery: the UART header is now fitted, as a right-angle
   header on the bottom edge, and is the documented way. Flashing through
   the TABLET socket stays in the README as untried. With the new
   controller, a computer on an A-to-C cable does not look like a device,
   so the port's 5 V stays off; the ADC pins no longer touch the tablet
   socket's CC lines.
5. Heartbeat waveform: specified in the README (square wave near half duty,
   250 to 1000 Hz, each level at least 0.5 ms), with the review's table
   quoted as calculated. No reset inhibit was added: a reset while in line
   still leaves the ESP32 in line until drop-out. A pull-up now holds the
   reply line high during reset.
6. Ground under the USB pair: the heartbeat line is re-laid so that it no
   longer passes under the module's two USB pads, the router is kept out
   from under the whole pair, and the script's check now tests every
   bottom-layer track against every segment of the pair. One crossing
   remains on purpose: the protection chip's supply link, under D+, 2 mm.
   The lengths in the README are now per plug orientation. Impedance is
   still not controlled.
7. Voltage and hot-plug budgets: the capacitance the charger sees is down
   from 20 uF to 9.5 uF, and the tablet side has 4.7 uF. Nothing measured.
   The 120 uF TI suggests at the controller's input is not there, because
   of the 10 uF limit; the README says so.
8. CC1 of POWER IN under the shell: the top layer under both USB-C shells is
   now closed to tracks, and the DRC checks it.
9. BOM and marks: F1's maker corrected to RUILON, C4 is Samsung
   CL10B224KO8NNNC, D4 is confirmed. Fiducials are in an L, 5 mm or more
   from the outline, with nothing near them. Legend strokes are 0.15 mm.
   The notes for the assembler are marked as a quote request and ask about
   rails, panel fiducials, tooling and the stencil.

Not addressed, and listed as open in the README: the machine-side 3.3 V
regulator failing, swapped cables, a changeover cutting a reply, the I2C
cable, RF and fit in the case.

New in rev C and so not covered by the review at all: the TPS25821 and its
hand-laid fan-out (0.25 mm pads at 0.5 mm pitch), CC1 of the tablet socket
routed on the bottom under the socket, the two right-angle headers with
pins past the board edge, the Qwiic sockets moved to the bottom edge, the
board widened to 100 mm, GPIO2 on the expansion header.
