# rocket-bridge

An ESP32 bridge for the Rocket Espresso R58 Cinquantotto. It sits on the cable
between the machine's control board and its touch display, reads everything
the board tells the display, and presses the display's buttons for you. The
result is a Home Assistant device: boiler temperatures, heater, water tank and
shot timer, plus brew and steam temperature, steam boiler, eco mode and
power (wake and standby) as controls.

![The bridge's data on a Home Assistant dashboard](docs/ha-dashboard.png)

Everything on this dashboard comes from the bridge: live boiler temperatures,
the heater and pump, the shot timer, and controls that press the machine's
own buttons. [docs/dashboard.md](docs/dashboard.md) has the dashboard's YAML.

Built with ESPHome on an ESP32-S3. The bridge never writes anything the
display wouldn't send itself, so the machine's own firmware stays in charge of
limits and safety.

> Unofficial and not affiliated with Rocket Espresso. This means opening a
> connection into a mains-powered appliance's control electronics. The
> machine is never opened and nothing is soldered to it, but you do this at
> your own risk, and it may affect your warranty. Rocket's manual says not to
> plug anything else into the side socket; the bridge sits inline on the
> existing display cable.

## What you get

- Coffee and steam boiler temperatures, heater state, water tank, and a shot
  timer with a pump sensor, all with history.
- Wake and standby, so the machine can warm up on a schedule or from an
  automation, and switch off after the last shot.
- Brew and steam temperature, steam boiler and eco mode as controls.
- The machine's own clock and weekly on/off calendar, readable and settable.
- No cloud and no app. It is an ESPHome device on your network.

Because these are ordinary Home Assistant entities, they work in your own
dashboards and automations. Four that I'd start with, ready to paste from
[docs/dashboard.md](docs/dashboard.md): warm up before you get up, a
notification when the machine is at temperature, standby 20 minutes after the
last shot, and a warning when the water tank is empty.

```yaml
alias: Espresso machine is ready
triggers:
  - trigger: numeric_state
    entity_id: sensor.rocket_espresso_coffee_boiler_temperature
    above: 200
    for: "00:10:00"
actions:
  - action: notify.mobile_app_your_phone
    data:
      message: The espresso machine is up to temperature.
```

Every control works by pressing the display's own buttons, so the machine's
firmware keeps its limits. [docs/home-assistant.md](docs/home-assistant.md)
lists every entity and how the controls behave.

## Which machines

Developed on an R58 Cinquantotto with control board V2.0 (Rocket A199907279)
and the USB type B touch display (A199907280), which is a DWIN
DMT48320C035_06WT (T5L, DGUS II, 3.5" 480x320). Rocket's parts lists put that
board and display on machines built from about February 2021 (serial D2144
on). Other Rocket models with the same display may speak the same protocol,
but nothing else has been tested. The decoder and recorder are useful for
finding out.

## How it works

The display's "USB" cable isn't USB. VBUS and GND power the display, and the
two data pins carry DWIN DGUS serial at 115200 8N1 with CRC-16/Modbus. On the
tested machine D+ carries board to display at 5 V and D- carries display to
board at 3.3 V.

The board is the brain. It writes values to the display (DGUS 0x82 writes)
several times a second and switches its pages. The display never sends
button presses on its own: the board polls the display's key variable (VP
0x1000) every ~160 ms, acts on whatever code it finds there, and clears it.

The bridge taps D+ to read the board's writes and routes D- through the ESP32.
Normally the display's replies cross the chip pin to pin, untouched and with no
delay (see [docs/reliability.md](docs/reliability.md)). To press a button, the ESP32 takes the line for one
exchange and swaps the key code into the display's next poll reply. It checks the page the display
reports first, because key codes mean different things on different pages,
and after each press it waits for the board to write the value that proves
it acted. Anything unexpected stops the sequence and backs out of whatever
settings page it opened. Both lines go through ADuM1201 digital isolators,
so the ESP32's ground and power never touch the machine.

## Hardware

The bridge is an ESP32-S3 dev board and a handful of modules joined with
jumper wires. This is the build everything here was developed and
tested on, and it costs about $50 in parts. The links are the Amazon listings
I bought from (plain links, no affiliate tag). Listings come and go, so the
description matters more than the link.

- ESP32-S3 dev board, ESP32-S3-DevKitC-1 layout. Tested on an N16R8 clone with
  two USB-C ports ([3-pack](https://www.amazon.com/dp/B0CKXJLP4B)).
- 2x ADuM1201 isolator module. The purple HiLetgo boards label every pad by
  name; they ship with 6 header pins for 8 pads
  ([2-pack](https://www.amazon.com/dp/B0725BJMTQ)).
- AMS1117-3.3 module, for the 3.3 V data line
  ([7-pack](https://www.amazon.com/dp/B089MZM12H)).
- USB-A male and female screw-terminal breakouts
  ([2 male + 2 female](https://www.amazon.com/dp/B0F5M93Y3X)).
- A right-angle USB-A extension, so the bridge can sit under or behind the
  machine ([4-pack, up and down](https://www.amazon.com/dp/B07F7Y21GW)).
- Dupont jumpers, M-M, M-F and F-F
  ([120-piece kit](https://www.amazon.com/dp/B01EV70C78)).
- A USB-C charger for the ESP32. Never power it from the machine.
- A soldering iron for the header pins on the modules, and a multimeter.

`hardware/bridge-board` has a single PCB that replaces the modules and the
jumpers. It has not been built or tested yet, and no firmware targets it.
Build the module version unless you want to help bring that board up.

## Wiring

Measure before you wire anything to the isolators: `docs/step_a.png` shows the
pass-through-only setup and the four readings to take (VBUS, D+, D-, and AC
volts between the machine's ground and its body). Each isolator's side 1 must
run at the voltage of the line it reads. If a data line reads about 5 V, that
isolator takes VDD1 from the machine's 5 V; at about 3.3 V it takes VDD1 from
the AMS1117. Stop if anything reads negative, above 5.5 V, or if the AC
reading isn't close to 0.

Then wire `docs/wiring.png` (20 numbered wires, no breadboard). Match isolator
pins by the labels printed on the module, not by position. VOA on isolator 1
stays empty.

![Wiring](docs/wiring.png)

`docs/wiring-phase1.png` is a listen-only variant where D- is only tapped (the
ESP32 can read both lines but can't press anything). `docs/step_c.png` shows
the change from that to the full wiring.

With D- routed through the ESP32, screen touches only reach the board while
the ESP32 is running. If it is unpowered or rebooting (an OTA update takes
about 10 s), the machine keeps running and the screen keeps showing
everything, but taps do nothing until it's back. To go back to a plain cable:
machine off, remove wire 21 first, then reconnect D- straight through (wire 2
in the listen-only diagram).

The bridge can also run the machine with the display unplugged, and it
handles the display being unplugged and plugged back in while the machine is
on. [docs/headless.md](docs/headless.md) has the details.

## Build and flash

```
cp secrets.example.yaml secrets.yaml      # then fill it in
docker run --rm -v "$PWD":/config -w /config ghcr.io/esphome/esphome:2026.9.0 compile rocket-bridge.yaml
# first flash over USB (the board's COM / UART port):
docker run --rm --privileged -v /dev:/dev -v "$PWD":/config -w /config \
  ghcr.io/esphome/esphome:2026.9.0 upload rocket-bridge.yaml --device /dev/ttyACM0
# after that over Wi-Fi:
docker run --rm --network host -v "$PWD":/config -w /config \
  ghcr.io/esphome/esphome:2026.9.0 run rocket-bridge.yaml --device <ip> --no-logs
```

For a fixed IP or other local changes, keep the shared file as is and wrap
it in a gitignored `rocket-bridge.local.yaml`:

```yaml
packages:
  bridge: !include rocket-bridge.yaml
wifi:
  manual_ip:
    static_ip: 192.168.1.50
    gateway: 192.168.1.1
    subnet: 255.255.255.0
```

`esphome upload` doesn't rebuild; run `compile` (or `run`) after changes.
Logs go to the board's UART port (`logger: hardware_uart: UART0`); change that
if your board's USB port is the native one.

## Home Assistant

Add the device with the ESPHome integration (host, plus the API encryption
key from `secrets.yaml`).
The entities, and the rules the controls follow, are in
[docs/home-assistant.md](docs/home-assistant.md).

## More

- [docs/dashboard.md](docs/dashboard.md): the dashboard above and four
  automations to copy.
- [docs/home-assistant.md](docs/home-assistant.md): every entity and control.
- [docs/headless.md](docs/headless.md): running without the display, and
  unplugging it while the machine is on.
- [docs/protocol.md](docs/protocol.md): the DGUS frames, variables, pages and
  key codes the board and display exchange.
- [docs/reliability.md](docs/reliability.md): how strict the board is about
  reply timing, and what happens when it stops hearing the display.
- [docs/development.md](docs/development.md): the recorder, the decoder and
  the host tests.
- [docs/ROADMAP.md](docs/ROADMAP.md): scales, pressure sensors, a shot graph
  and replacement displays.
- [hardware/bridge-board](hardware/bridge-board): a single PCB for all of
  this. Not built yet.

## Prior art

- [mitchell-johnson/rocket-cinquantotto](https://github.com/mitchell-johnson/rocket-cinquantotto),
  the same machine. Its capture is mostly corrupt (bit flips from the tap
  wiring), but the clean frames match this protocol.
- [larszu/bezzera-duo-protocol](https://github.com/larszu/bezzera-duo-protocol),
  an ESP32 bridge for a Bezzera Duo with the same class of DWIN display.

## License

MIT, see `LICENSE`.
