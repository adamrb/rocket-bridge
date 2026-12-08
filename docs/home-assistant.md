# Home Assistant entities

| Entity | Notes |
|---|---|
| Coffee boiler temperature, Steam boiler temperature | Unknown in standby: the board stops updating them there |
| Coffee heater | On when the heating light is |
| Machine connected | The board is talking; off when the machine is unplugged. Coffee heater, Water tank empty and Brewing read off then |
| Machine stuck | The board keeps repeating one frame although replies are going out: it has stopped hearing the display. Neither the screen nor the bridge can reach it then; switch the machine off and on at the mains. See [reliability.md](reliability.md) |
| Water tank empty | Tank out or empty |
| Brewing, Shot time | Brewing is the pump: on while the shot screen is up and its timer is counting, off about 1.6 s after the last tick (the board keeps the shot screen up about 5 s longer and has no pump value of its own). Shot time is that timer |
| Brew temperature (85 to 100), Steam temperature (115 to 130) | Set by pressing + and - on the settings pages. The board enforces its own limits; a press that doesn't move the value stops the job |
| Steam boiler, Eco mode | Toggles on the settings and menu pages |
| Power | Wake from standby and go to standby |
| Machine clock, Sync clock | The machine's clock, and a button that sets it to Home Assistant's time |
| Calendar | The machine's own on/off schedule. Turning it on also confirms the machine's "ECO mode is disabled" notice |
| Calendar day, Time 1 on/off, Time 2 on/off, Time 1/2 enabled | The schedule for the chosen day: two on/off periods, each with a switch. Read calendar loads all seven days (about 4 s); changes apply on the machine as they're made |
| Auto clock sync | When on, sets the clock whenever it's 2+ minutes off and the machine is on its home screen (at most every 30 min). The machine doesn't follow daylight saving by itself |
| Last action | Result of the last control: running, ok, or failed with a reason |

Notes:

- Controls only start from the home screen and refuse to run while another
  one is running or in the first 20 s after boot.
- Touching the screen while a control runs stops it at once: the touch goes
  through to the board and nothing more is pressed. A control that fails for
  any other reason backs out of the pages it opened (without saving a
  half-set clock) and reports why in Last action.
- The board only sends brew temperature, steam boiler and eco state when one
  of them changes. The ESP32 sees every change while it runs (all touches go
  through it) and saves the last values across restarts for display. Until
  the board reports a value again, a control finds the real state with one
  probing press rather than trusting the saved copy.
- Changing the steam temperature needs the steam boiler on; its settings
  page doesn't open otherwise.
- All four temperatures are reported in °C and tagged as temperatures, so
  Home Assistant shows them in its own unit. The machine's display can be set
  to either unit (the bridge reads which); targets are whole degrees in the
  display's unit.
- Switches use `restore_mode: DISABLED`. The ESPHome default switches a
  template switch off at boot, which here would put the machine in standby.
