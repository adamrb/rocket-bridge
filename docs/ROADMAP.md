# Roadmap

Where the bridge is headed and what the code has to keep true to get there.
The end goal is a shot screen with live pressure, flow, weight, time and
temperature, on a display the bridge drives, with Bluetooth scales and
pressure sensors as inputs. Home Assistant stays a front end alongside it.

## Signal, not buttons

The bridge already works at the signal level. Nothing touches the screen and
there are no relays or solenoids: it speaks the display's own serial protocol
on the cable. A "press" is a key code put into the display's reply to the
board's key poll, byte for byte what the display would send.

What the bridge can't do is set a value directly ("brew 94"). The board only
takes input one way: it reads the display's key variable (VP 0x1000) every
~160 ms and acts on the code. Setpoints, eco and so on live on the board, so
the only way to change them is the key codes the stock UI uses. That's why a
goal is a checked sequence of keys (`rocket_machine.h`). Nothing captured so
far shows the board taking a value written to it.

Two things make that sequence invisible later:

- With the stock display replaced (below), the board's page switches go to
  the ESP32 instead of a screen, so you never see menus flicker while a
  control runs.
- If the board turns out to read other VPs (it reads 111D to 1123 back on
  the calendar copy screen), there may be more direct paths. `tools/press.py`
  and `tools/decode.py` are how to look.

Rule to keep: only send what a display would send (0x83 replies, 0x82 "OK"
acks). Never send unsolicited frames and never write the display's flash.

## Layers

```
 link        Framer, Relay, StandIn            real-time, owns both UARTs
 machine     VpStore, Machine                  board state and goals
 shot        ShotSession (new)                 timeline of one shot
 inputs      Scale, Pressure (new)             BLE or wired, pluggable
 front ends  Home Assistant | local display | stock display
```

Each layer only talks to the one below through plain C++ with no ESPHome
types, like `rocket_machine.h` and `standin.h` today, so it can be tested on
the host. Front ends read state and call goals (`set_brew`, `set_power`,
...). None of them knows about pages or key codes.

## 1. Give the link its own task (do this first)

The UART pass-through used to run in ESPHome's `loop()`, so every byte from
the display to the board waited for the loop to come round. Over a month with
Wi-Fi alone the longest gap between loops was typically 4.4 ms (99.9% under
7.3 ms, worst 31.5 ms). BLE scanning, a GATT connection to a scale and
redrawing a display all run on that loop and can stretch the gap a lot. How
much delay the board tolerates before it rejects a reply is unknown.

Written, not yet run on the machine:

- `link.h` holds the real-time half: the relay, the key press swap and the
  stand-in, with no ESPHome types. `dwin_tap.cpp` runs it in a FreeRTOS task
  on the loop's core at a higher priority, waking every millisecond. `loop()`
  keeps the Machine, entities and the TCP stream; it gets every byte and
  state change through a queue and decodes its own copy.
- `#stat` now also reports `max_task_gap_us` (how long bytes can wait for the
  task) and `lost_events`, so every later feature shows its cost.
  `max_loop_gap_us` stays, but no longer delays replies.
- `tests/test_link.cpp` replays recorded traffic through the link and checks
  it against what the firmware of the day reported.

Still to do, with the machine on and the display plugged in so nothing is
lost:

- Flash it and compare `#stat` with the numbers above.
- Measure the board's limit once: the `relay_test_delay` action holds every
  reply back by a set time for a minute. Step it up until the board resyncs
  (page 0).

Both display set-ups have to keep working through all of this, because both
paths now run in the task: the stock display plugged in (relay), and no
display at all (stand-in). Test each after every change to the link.

## 2. Shot model

A `ShotSession` starts when the board shows the shot page (3) and the timer
(VP 101E) starts moving, and ends when the timer holds. It records samples at
a fixed rate (10 Hz is plenty): time, coffee boiler temperature, heater, plus
weight, flow and pressure when a sensor provides them. Flow comes from the
scale (smoothed change in weight per second) unless a sensor measures it.

Events it raises: shot started (auto-tare and start the scale timer), shot
ended (stop the scale timer, publish the summary). Home Assistant gets the
summary (time, yield, peak pressure, ratio if a dose is set); the local
display gets the live samples.

## 3. Inputs

One interface per kind, so new hardware is a new driver, not a change to the
shot code:

```cpp
struct Scale {          // weight in g, tare, timer, battery, connected
struct PressureSource { // bar, connected
```

- Scales: Acaia (Lunar, Pearl, Pyxis) and Bookoo Themis first. Both need a
  GATT connection, not just advertisements, and a scale takes one connection
  at a time, so the bridge and a phone app can't both be connected. Their
  protocols are public: pyacaia for Acaia, and Bookoo publishes its BLE
  protocol. Open-source espresso projects (GaggiMate, for one) already
  support both and are worth checking before writing drivers.
- Pressure over BLE: Bookoo sells a Bluetooth pressure sensor for the group
  head. Same driver shape.
- Pressure wired: a 0 to 12 bar transducer (0.5 to 4.5 V) on an ADC pin
  through a divider. It's cheaper and has no latency, but it needs plumbing
  into the machine, so it's not the default.
- ESPHome already has `esp32_ble_tracker` and `ble_client`. Wi-Fi and BLE
  share the S3's radio, which is fine for one scale and one sensor once the
  link has its own task.

## 4. Displays

Three options, all reading the same state:

- **Stock display, as is.** Stays the default. The bridge can't draw on it:
  D+ is only tapped, and the stock screens have no place for weight or
  pressure.
- **Display on the ESP32, stock display unplugged.** The stand-in (`standin.h`)
  already answers the board when the display is gone. A display attached to
  the ESP32 then becomes the screen, and its touches call the same goals as
  Home Assistant. ESPHome's LVGL support covers most SPI and parallel
  panels (ST7789, ILI9341, ST7796 at 480x320). An e-ink panel suits an idle
  status screen (temperatures, ready, schedule) but refreshes too slowly for
  a live shot graph, so plan an LCD for the shot screen. A display driver is
  just a front end; swapping panels must not touch the lower layers.
  Prerequisite: the unplugged test of the stand-in.
- **A second ESP32 with the display.** If the bridge runs short of pins, RAM
  or CPU, the display (and maybe BLE) moves to its own board and gets state
  over ESP-NOW or Wi-Fi. Keep the front-end API serializable so this stays
  possible.
- **Reflashing the stock display.** The T5L takes new DGUS projects from an
  SD card, so a new UI on the original screen is possible in principle. It
  must keep every VP and key code the board uses, it risks bricking the
  display, and the original project should be read out first. Later, if ever.

## Running without the stock display

Once another screen does the job (a tablet on the network, or a panel on the
ESP32), the stock display can stay unplugged and the stand-in becomes the
normal way of running, not the fallback. That changes what matters:

- The bridge is then the only thing answering the board, so the stand-in has
  to be as well tested as the relay. The unplugged run on 2026-11-01 (a full
  shot) is the only one so far; repeat it for start-up, standby and wake, the
  schedule, and a power cut.
- Timing decides it ([reliability.md](reliability.md)): the board sometimes refuses a
  reply that starts later than the display's 4 to 130 us, and a board that
  keeps missing replies restarts its display start-up and can stop hearing.
  The stand-in therefore answers from the receive interrupt, 15 us after the
  request. State on 2026-12-06: 1.9 h of standby with the display connected
  but ignored (`standin_force`), 73,000 replies, no retry; before the
  interrupt path the same test failed inside 45 minutes.
- Unplugging and replugging the display with the machine on works since
  2026-12-07 ([headless.md](headless.md)): the stand-in takes
  over after two unanswered requests, and a display plugged back in is set
  up by letting the board start it over. One run of each so far.
- Still to prove, in this order: a night of standby the same way; then the
  display really unplugged, for start-up (the board waits for an answer to
  its first frame, and the stand-in holds back 3 s for a display that is
  booting: decide what a bridge that knows there is no display does), a full
  day with shots, the schedule, a power cut, and an OTA update while headless
  (the stand-in is gone for the seconds the ESP32 restarts; the board retries
  five times, one second in all, so the restart has to be faster than that or
  happen with the machine on, where a start-up sequence is harmless).
- The UART relay as a fallback for a board that repeats frames in wire mode
  is the path that caused the hangs. Remove it, or keep it for tests only.
- Nothing shows the board's state if the bridge is down, so the bridge should
  be boring: no feature in the link task that isn't needed to answer the
  board.
- Keep the plugged-in path working and tested anyway. It is how most people
  will first try the bridge, and it is the way back.

## Hardware: one board for all of it

Today the bridge is a dev board, two digital isolators and a breakout on the
display cable. A small PCB would tidy that up and make the project something
other owners can build:

- ESP32-S3 module, the two isolators (D+ tap, D- through), a 3.3 V supply for
  the isolated side, and the display cable's connectors on both ends so it
  plugs in between board and display with no cut wires.
- A jumper or solder bridge for "display fitted" and "no display".
- USB-C: power in, and the S3's native USB out for a tablet or a local
  display.
- Headers for a wired pressure sensor and an SPI panel.

Design it after the link task, a scale and the no-display mode have run for a
while on the dev board, so the board is laid out for what is known to work.

## Order

1. Unplugged test of the stand-in (done once, 2026-11-01).
2. Link task (written), then flashing it and measuring the board's delay
   limit, with and without the display.
3. Bluetooth for the scale: first as a plain Bluetooth proxy, so Home
   Assistant's own scale integration uses the bridge's radio, then a driver
   on the bridge if the shot model needs it.
4. ShotSession with the machine's own data (time, temperature, heater), in HA.
5. Scale driver (Acaia first, since it's the one on hand), auto-tare,
   weight and flow on the shot.
6. A screen: a tablet over the network, or a local LCD on the ESP32, with
   the shot graph. Then the stock display can come off.
7. Pressure (BLE, or wired).
8. The PCB.
