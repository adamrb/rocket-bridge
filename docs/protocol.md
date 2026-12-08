# Protocol reference

Captured on the tested machine and checked against what the display showed.
D+ is board to display, D- is display to board.

Always-on block, written by the board as one frame several times a second:

| VP | Value | Meaning |
|---|---|---|
| 1010 | 0 / 1 | Display unit: Celsius / Fahrenheit |
| 1011 | 1000 + degC, or degF | Coffee boiler temperature as the display shows it. Follows the real temperature while heating up, then holds at the setpoint |
| 1012 | 1000 + degC, or degF | Steam boiler temperature |
| 1013 | varies | Not a value: the board never fills it and sends bytes 12-13 of its serial buffer, usually the CRC of the display's last poll reply (D8E0 on page 2, 28E0 on page 1) |
| 1014 | varies | Also buffer leftovers (bytes 14-15): the 5th word of the board's last long write. Equals the steam setpoint only because that's usually the settings block (1104) |
| 1015 | 0 | |
| 1016 | 0 / 1 | Coffee boiler heater (the heating light) |
| 1017 | 1 | |
| 1018 | 2 / 0 | Water tank OK / out or empty (page 56 shows the warning) |
| 1019, 101A | 100 + minute, 100 + hour | Machine clock |
| 101B, 101C, 101D | 100 + day, 100 + month, year | Machine date |
| 101E | 1000 + seconds | Shot timer; back to 1000 as the pump starts, one tick every 0.9 to 1.1 s while it runs, holds after the shot |

Temperatures follow the display's unit setting (VP 1010). In Fahrenheit the
readings lose their 1000 offset and the setpoints step by 1 degF. The bridge
converts everything to degC for Home Assistant, and converts targets back to
the display's unit before pressing.

Settings block, written only when a setting changes:

| VP | Value | Meaning |
|---|---|---|
| 1100 | 1 | Never changes |
| 1101 | 0 / 1 | Eco mode |
| 1102 | 0 / 1 | Calendar on |
| 1103 | degC or degF | Brew setpoint |
| 1104 | degC or degF | Steam setpoint |
| 1105 | 0 / 1 | Steam boiler |
| 1107 | 1 / 11 | 11 while the calendar is on (eco is locked out) |
| 1108 | brew setpoint in degC - 90 | The same in both units (a slider index) |
| 1109 | steam setpoint in degC - 117, or 0 | 0 with the steam boiler off |

Pages and keys. The board switches pages by writing PIC_SET frames (VP
0x0084 = 5A01, then the page) and mirrors the page in VP 1001, which the
display reports back as the second word of its poll reply. Some menu pages
(4 and 23) are opened by the display itself without telling the board.

| Page | Screen |
|---|---|
| 0 | Startup (also shown for ~3 s when the board rejects an unexpected frame) |
| 1 | Standby |
| 2 | Home |
| 3 | Shot |
| 4 | Menu (eco) |
| 5 / 6 | Settings with the steam boiler on / off |
| 7 | Steam temperature |
| 10, 18, 19, 20 | Calendar, by selected field pair |
| 12, 14 to 17 | Clock: day, month, year, hour, minute |
| 24 | Calendar notice |
| 23 | Menu (standby) |
| 56 | Water tank warning |
| 8 | Calendar copy confirmed (5 s, then page 10) |
| 9 | Calendar copy-day |
| 11, 13 | Opened by the display from the menu; something on them is edited on the display side (key 000C makes the board read 1100 to 1109 back) |
| 21 | Calendar with both periods off |

| Key | Page | Action |
|---|---|---|
| 0001 | 2 | Open settings (page 5 or 6) |
| 0002 | 2 | Open steam temperature (page 7; only with the steam boiler on) |
| 0003 / 0004 | 5, 6 | Brew setpoint + / - |
| 0005 / 0006 | 7 | Steam setpoint + / - |
| 0007 | 5, 6 | Toggle the display unit (Celsius / Fahrenheit) |
| 0008 | 5, 6 | Toggle steam boiler |
| 0009 | 4 | Toggle eco |
| 000D | 4 | Open the clock settings (page 12) |
| 000E / 000F | 12 | Day + / - (wraps within the month) |
| 0010 / 0011 | 14 | Month + / - |
| 0012 / 0013 | 15 | Year + / - |
| 0014 / 0015 | 16 | Hour + / - |
| 0016 / 0017 | 17 | Minute + / - |
| 0019 | 12 to 17 | Save the clock (goes to the menu) |
| 001A | 4 | Open the calendar (page 10; sends the day's block) |
| 001B | 24 | OK on the "ECO mode is disabled" notice |
| 001C | 10, 18 to 20 | Next day |
| 001E / 001F | 10, 18 to 20 | Time 1 / Time 2 on/off |
| 0020 to 0027 | 10, 18 to 20 | Select a field: Time 1 on h/m, off h/m, Time 2 on h/m, off h/m |
| 0028 / 0029 | 10, 18 to 20 | Selected field - / + |
| 002B | 10, 18 to 20 | Leave the calendar (goes to the menu) |
| 002C | 4 | Calendar on/off (on shows the notice, page 24) |
| 000A | 23 | Standby |
| 000B | 1 | Wake |
| 002F | 5, 6, 7 | Back |
| 002A | 10, 18 to 21 | Open copy-day (page 9) |
| 002E | 9 | Confirm the copy (the board reads 1110 onwards back) |
| 000C | 11, 13 | Leave; the board reads 1100 to 1109 back and returns to the menu |

Calendar block, written when the calendar opens, on a day change and on
each edit: 1111 day (1 = Monday), 1112 selected field (0 to 7), 1113 to 111A
the eight times (100 + n), 111B / 111C the Time 1 / Time 2 switches. When the
copy screen confirms, the board reads 111D to 1123 back from the display:
the days ticked for copying.

Clock edit block, written when the clock screen opens and on each change:
1200 day, 1201 month, 1203 hour, 1204 minute (all 100 + n) and 1202 year.
1014 is buffer leftovers (see above), so while the clock or calendar is
open it shows a word of their blocks instead of the steam setpoint; the
bridge takes the steam setpoint from the settings block (1104). Saving lands on the menu, and going home from the menu is the
display's own navigation, so the bridge then opens settings as if from home
and backs out.

Eco and standby live on pages the display opens by itself, so the bridge
presses them from the home screen with a reply that reports page 4 or 23.
After an eco press the board sets VP 1001 to 4 without changing the screen;
a following back press reported as page 5 sends the display home cleanly.

Other writes: 1041/1042 = 0001 0005 at start-up, probably the board's
firmware version (1.5; a display that missed start-up shows "firmware 0.0");
a 2000 to 2033 table (0 to 51) at start-up; LED_CONFIG (0x0082) 3F00 at boot
and wake, 0A00 at standby (the backlight); 1110 = 10 x (day - 1) + 1 in the
calendar block. 1015, 1017 and 1106 never change. The only commands on the
link are 0x82 writes, 0x83 reads and the display's "OK".

Start-up: the board sends PIC_SET page 0 every 200 ms until something
acknowledges it, then one frame per ack: 1041, the 2000 table, the 1100
settings block, 1000 = 0, PIC_SET page 0, the first key poll, the 1010
block, LED_CONFIG. After 2 to 3 s on page 0 it switches to page 2. It never
checks the page the display reports, and it doesn't set the display up
again while it runs.

Things that didn't work, for anyone extending this. A key frame sent in the
gap between polls (instead of swapped into a reply) makes the board's
processor restart: it shows the startup page for ~3 s, its first readings
afterwards are 0 degC and the heater drops out. Don't send unrequested
frames. The display repeats a key on
its own if a touch lasts more than about half a second, after the board has
already cleared it, so a firm tap on + or - can count twice; presses from the
bridge are always one step.
