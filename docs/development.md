# Tools and tests

- `tools/record.py --host <ip>` records both lines to `captures/YYYY-MM-DD.log`
  (or run it as `systemd/rocket-tap-recorder.service`).
- `tools/decode.py` decodes captures: `--summary` (direction and CRC health),
  `--changes` (what changed when), `--vps`, `--frames`, and `--mark "text"` to
  note an action before you do it.
- `tools/press.py --host <ip> KEY PAGE [--claim PAGE] [--expect VP=VALUE]`
  presses one button and checks the board's response, for mapping new
  buttons.

Tests run on the host:

```
python3 -I tests/test_dwin.py
g++ -std=c++20 -I components/dwin_tap tests/test_framer.cpp -o /tmp/test_framer && /tmp/test_framer
g++ -std=c++20 -I components/dwin_tap tests/test_machine.cpp -o /tmp/test_machine && /tmp/test_machine
g++ -std=c++20 -O2 -I components/dwin_tap tests/test_link.cpp -o /tmp/test_link && /tmp/test_link [captures/*.log]
```

`test_link` checks the link (relay, key presses, stand-in). Given capture
files, it also replays that traffic through the link, re-arms every key press
the firmware armed at the time, and checks that the same presses go out, the
stand-in switches at the same points, and the board gets the display's bytes
unchanged apart from the presses.

`test_machine` runs every Home Assistant control against a simulated board
that behaves like the captured one.
