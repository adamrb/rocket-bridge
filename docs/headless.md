# Running without the display

With D- routed through the ESP32, only the ESP32 talks to the board on that
line, so it can stand in for the display. If the display is silent for 3 s
while the board keeps polling (unplugged, or broken), the ESP32 answers in
its place: it acknowledges the board's writes and answers its reads from
what the board wrote, with no touches unless a control presses a button.
A display that was answering and is then unplugged is replaced sooner, after
two unanswered requests, because the board gives up on a display after ten.
The 3 s wait is long on purpose: at start-up the board repeats its first
message until the display acknowledges it and then sends its settings once,
and the display takes about 0.8 s to boot. Answering sooner would take the
settings in the display's place, and the display would show defaults (steam
boiler off) until a setting changed. The stand-in also stops whenever the
board goes quiet, so every start-up begins with the display in charge.

The board sets the display up when it starts, and again whenever it has
had no reply for 2 s. A display plugged in while the machine runs comes up
on its "initializing" screen and reports page 0, and the bridge can't set
it up itself, because D+ is only tapped. So when a returning display
reports page 0 while the board is on another page, the bridge stops
answering. The board retries ten times, starts the display over as at
power-on, and the display is back on the right screen about 5 s after it
was plugged in. The machine keeps its state throughout. If the board hasn't
started over within 6 s, the bridge answers in the display's place again
and Home Assistant shows Display needs restart; switching the machine off
and on then brings the display back. The `display_reinit` action turns the
restart off.

Tested: a shot pulled with the display unplugged (2026-11-01), and
unplugging and replugging the display with the machine on (2026-12-07).

Known limit: on the hand-wired build, pulling or inserting the display plug
sometimes resets the ESP32 (a power-on reset, seen 2026-12-08). The machine
stays on, and the board sets the display up again once the ESP32 is back a
few seconds later.
