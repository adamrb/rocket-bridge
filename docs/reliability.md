# Reply timing, and a board that stops hearing

Two things found the hard way on the tested machine. Both matter if you change how the bridge answers the board.

## Reply timing

The board is strict about when a reply arrives, and nothing in the DGUS
documentation says so. Measured on the tested machine with the edge timing
built into the bridge (`edge_timing: true`, rows `#timing` in the capture):

- The stock display starts its reply 4 to 130 us after the last stop bit of
  the board's request (median about 10 us for a key poll, 20 to 30 us for the
  acknowledgement of a status write). Its bytes follow each other with no gaps.
- The board's bit time is 8586 ns (116,470 baud, 1.1 % fast). The display's is
  8675 ns.
- A reply that starts later is usually taken. In sweeps from 0.38 ms to 4.8 ms
  the board took every one. But about once or twice an hour in standby it
  does not take a late reply, most often two status acknowledgements in a row.
  Seen at 0.25 ms, 0.6 ms and 1.1 ms; never in 17 hours of the display's own
  replies. The missed replies were clean on the wire.
- A board that missed a reply asks again 200 ms later. While it is asking
  again it misses more easily. After five misses it gives up on the display
  and runs its start-up sequence, and from that state the tested machine once
  stopped hearing for good (see below).
- No reply at all is harmless by comparison, as long as it does not happen
  five times running.

So every byte the bridge sends to the board has to arrive when the display's
would. Three things follow from that:

- **Wire mode** (`relay: wire: true`). While the display is there, its replies
  go from GPIO5 to GPIO4 through the chip's pin matrix. The firmware is not in
  the path. Before this the bridge read each reply and sent it again 1 to 4 ms
  later, and the machine hung in standby several times in its first weeks.
- **The stand-in answers from the receive interrupt.** The board line's UART
  has its own interrupt handler (`fast_parser.h`, `fast_isr`), which runs from
  RAM. On the last byte of a key poll or a write it puts the prepared reply
  into the transmitter 15 us after the request's stop bit. Measured: 15.4 to
  90 us, also while Wi-Fi, Bluetooth and flash writes keep the rest busy. The
  link task keeps the books afterwards and prepares the next reply, including
  an armed key press.
- **On time or not at all.** Replies the link task still sends itself (rare
  reads, a frame the interrupt could not answer) are checked against the
  hardware-measured age of the request and dropped if they would start more
  than 400 us late (`standin_window`). The board asks again.

The test actions used to find this are still in the firmware: `standin_force`
(the stand-in answers although the display is connected; a key on the display
ends it), `standin_window` (places every reply at a chosen delay),
`standin_fast` (interrupt answers on or off). `tools/standin_sweep.py` and
`tools/standin_soak.py` run them and count the board's retries.

## When the board stops hearing

A board that gets no reply sends the same frame again every 200 ms, five
times, then moves on to the next one. That happens at every start-up (the
display takes about a second to boot) and with the display unplugged. In
normal traffic no frame comes more than twice running.

On 2026-12-02 the tested machine did this for 15 hours: 11 minutes into
standby it repeated a status write five times, then a key poll five times,
then its start-up frame (the version write to 1041) without end, while the
display answered every one and the bridge passed every answer on. It took a
power cycle to bring it back.

The `relay_test_mute` action (drops every reply for up to 10 s) reproduces the
pattern exactly, and shows the board is not trapped by it: muted for 5 s on
2026-12-03, it went status x5, key poll x5, then the 1041 loop, and on the
first reply it heard it sent its start-up blocks (2000, 1100, 1000, page 0)
and was back to normal 20 ms later. So in those 15 hours not one of the
relayed replies reached the board's processor: either its serial receiver had
stopped, or the line into the board (the isolator's board side) had. The
bridge can't tell which; a probe on the board's D- pin could. The firmware
watches for it and puts these rows in the capture:

| Row | Meaning |
|---|---|
| `#board repeat ...` | The same board frame came three times running: the board missed a reply |
| `#board stuck ...` | Ten times running (2 s). The Machine stuck sensor turns on |
| `#board unstuck ...` | Another frame came, or the board went quiet |
| `#revive reinit ...` / `#revive break ...` | A `relay_revive` try (below) |

Each carries `n` (times repeated), `frame` (its first bytes), `board_gap_ms`
(between the board's last two frames), `reply_age_ms` (since bytes last went
to the board), `display_age_ms` (since the display last sent anything),
`standin`, `pending` (armed key presses), `held` (display bytes waiting in the
relay), `tx_total` and `test_delay_us`. A `reply_age_ms` below `board_gap_ms`
means the previous frame was answered and the board repeated it all the same.

`#stat` (every 10 s) also has `tx_bytes` (sent to the board), `board_repeat`
(longest run of one board frame; 2 is normal) and `unanswered` (board frames
that came with nothing sent to the board since the one before).

The `relay_revive` action is for the next time it happens, before the power
cycle. `step: 1` deletes and reinstalls the ESP's D- UART driver and pins;
`step: 2` holds TX low for `ms` (a break; 200 ms at most, 0 = 20 ms) and lets
it go idle again. Each try is a `#revive` row. If a `#board unstuck` row
follows step 1, the fault was in the ESP's UART; if it follows step 2, the
board's receiver (or the isolator's output) was waiting on a line error to
clear; if neither helps, the replies are not reaching the board's processor
at all and only a probe on the board side can say why. The action is refused
while the board is not stuck unless `force: true`: a healthy board has
restarted its processor on bytes it did not expect.

After a restart the firmware keeps the first 8 kB of rows until the recorder
reconnects and sends them between `#boot begin` and `#boot end`, so the
capture shows what the board did while nobody answered it and how it took up
again.
