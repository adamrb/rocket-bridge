#pragma once

#include <atomic>
#include <cmath>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "dwin_framer.h"
#include "driver/uart.h"
#include "driver/uart_select.h"
#include "edge_timing.h"
#include "link.h"
#include "rocket_machine.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"

namespace esphome::dwin_tap {

struct Line {
  uart::UARTComponent *uart;
  std::string label;
  Framer framer;
  uint32_t bytes{0};
  uint32_t good{0};
  uint32_t bad{0};
  sensor::Sensor *bytes_sensor{nullptr};
  sensor::Sensor *good_sensor{nullptr};
  sensor::Sensor *bad_sensor{nullptr};
  // Inline mode: bytes read on this line are passed on out of the same UART's
  // TX by the link (link.h), which can swap one key press into a read reply.
  bool relay{false};
  // Read by the link task instead of loop().
  bool in_task{false};
};

class DwinTap : public Component, public LinkPort {
 public:
  void set_port(uint16_t port) { this->port_ = port; }
  void set_header(uint8_t h0, uint8_t h1) {
    this->h0_ = h0;
    this->h1_ = h1;
  }
  void add_line(uart::UARTComponent *parent, const std::string &label);
  void set_relay(size_t i, uint16_t key_vp) {
    this->lines_[i].relay = true;
    this->link_.set_key_vp(key_vp);
    this->fast_key_vp_ = key_vp;
  }
  // Presses a display button: the next read reply from `page` carries `key`
  // (count replies in a row, 1 = a tap). Ignored if no line is inline.
  // claim: report this page instead of the real one (0xFFFF = don't).
  void press_key(uint16_t key, uint16_t page, uint8_t count = 1, uint16_t claim = 0xFFFF);
  // Drops any armed press that hasn't landed yet.
  void cancel_press();
  // Decoded state, for template entities in YAML.
  bool vp_known(uint16_t vp) const { return this->vps_.known(vp); }
  uint16_t vp_value(uint16_t vp) const { return this->vps_.value(vp); }
  // ms since the board last wrote vp (UINT32_MAX if never).
  uint32_t vp_age(uint16_t vp) const;
  // Page the display last reported, -1 if unknown or the display has been
  // silent for 3 s (machine switched off at the mains).
  int page() const;
  // The pump is running (see pump_running() in rocket_machine.h).
  bool pump_running() const;
  // Goals, run as checked press sequences (see rocket_machine.h). Ignored
  // while another one runs; job_result() says what happened.
  // Targets in degC, converted to the display's unit (whole degrees there).
  // hint_c: the last brew setpoint the YAML saved across restarts (NAN =
  // none), only used to pick the direction of a probing press.
  void set_brew(float degc, float hint_c = NAN);
  void set_steam(float degc);
  // Steam boiler on (1) / off (0) / unknown (-1): the settings block, or
  // the settings page itself (5 on, 6 off), whichever the board showed last.
  int steam_boiler_on();
  // The display's unit setting.
  bool fahrenheit() const { return this->vps_.known(VP_UNIT) && this->vps_.value(VP_UNIT) == 1; }
  // A boiler reading (VP 1011/1012) in degC, NAN if unknown.
  float reading_c(uint16_t vp) const;
  // A setpoint (VP 1014/1103/1104) in degC, NAN if unknown.
  float setpoint_c(uint16_t vp) const;
  // Steam setpoint in degC, NAN if not known reliably (see the .cpp).
  float steam_setpoint_c();
  // Calendar. Days 1-7 (Monday first). field 0-3: Time 1 on, Time 1 off,
  // Time 2 on, Time 2 off. Values come from the last time the board showed
  // that day (read_calendar() loads all seven).
  void set_calendar(bool on) { this->start_job_(Machine::CAL_ENABLE, on); }
  void read_calendar() { this->start_job_(Machine::CAL_READ, 0); }
  void set_cal_time(int day, int field, int hour, int minute);
  void set_cal_enabled(int day, int window, bool on);
  // Opens the calendar on that day (so the board sends it) and leaves.
  // False if it can't start now (another job, not on the home screen).
  bool show_cal_day(int day);
  bool cal_time(int day, int field, int &hour, int &minute) const;
  // -1 if unknown.
  int cal_enabled(int day, int window) const;
  // Calendar on (1) / off (0) / unknown (-1): as the board reported it, or
  // as a job established it.
  int calendar_on() const {
    if (this->vps_.known(VP_CAL_ON))
      return this->vps_.value(VP_CAL_ON) != 0;
    return this->machine_.learned_cal_on();
  }
  // Sets the machine clock (year two digits).
  void set_clock(int year, int month, int day, int hour, int minute);
  // Machine clock, from the always-on block: false if unknown.
  bool machine_clock(int &year, int &month, int &day, int &hour, int &minute) const;
  // Machine clock minus (year, month, day, hour, minute), in minutes;
  // INT32_MIN if the machine clock is unknown.
  int32_t clock_offset_min(int year, int month, int day, int hour, int minute) const;
  void set_steam_boiler(bool on) { this->start_job_(Machine::BOILER, on); }
  void set_eco(bool on, int hint = -1) { this->start_job_(Machine::ECO, on, hint); }
  void set_power(bool on) { this->start_job_(Machine::POWER, on); }
  bool job_busy() const { return this->machine_.busy(); }
  // True while the ESP is answering the board in place of an unplugged
  // display.
  bool standin_active() { return this->link_standin_() != Link::Standin::OFF; }
  // The display answers but sits on its start-up page while the board has
  // moved on: it was plugged in while the machine ran, and the board only
  // sets the display up when it starts. The bridge can't write to the
  // display, so the machine needs switching off and on.
  // The link spots it when the display comes back (and keeps answering in
  // its place); the page test is for one it didn't see arrive.
  bool display_blank() {
    // Still sending: one unplugged again since is simply not there.
    bool ignored = this->display_ignored_ && millis() - this->display_ignored_ms_ < 2000;
    return ignored || (this->link_standin_() == Link::Standin::OFF && this->page() == 0 &&
                                      this->vps_.known(VP_PAGE_SET) && this->vps_.value(VP_PAGE_SET) != 0);
  }
  // The board keeps sending one frame, as it does when it gets no reply, and
  // has for two seconds. With replies going out all the while (see the #board
  // rows in the capture), the board has stopped hearing: only switching the
  // machine off and on has brought it back.
  bool board_stuck();
  // For measuring how late a reply the board accepts: holds every reply back
  // by this long. Turns itself off after a minute. 0 = off.
  void set_test_delay_us(uint32_t us);
  // For seeing what the board does when it hears nothing, and whether it
  // takes up again afterwards: drops every reply for this long (10 s at
  // most). If it doesn't take up again, the machine needs a power cycle.
  void set_test_mute_ms(uint32_t ms);
  // For the next time the board stops hearing (board_stuck): two tries at
  // bringing the line to the board back from this side, each written to the
  // capture as a "#revive" row. A "#board unstuck" row after one means it
  // worked, and says where the fault was.
  //   REINIT: delete and reinstall the D- UART driver and its pins (a latched
  //           fault in the ESP's UART or pin routing).
  //   BREAK:  hold TX low for `ms` (200 at most), then idle again (a board
  //           receiver waiting on a line error to clear, or an isolator
  //           output holding the wrong level).
  // Refused unless the board is stuck or `force` is set: a healthy board has
  // restarted its processor on bytes it didn't expect.
  enum class Revive : uint8_t { REINIT = 1, BREAK = 2 };
  // Wire mode: the display's line goes to the board inside the chip (the RX
  // pin's input routed to the TX pin through the GPIO matrix), as a wire
  // would carry it, instead of being read, held for a whole frame and sent
  // again by the UART. The UART gets the pin back, between frames, whenever
  // the bridge has something of its own to send: an armed key press, the
  // stand-in, a test. If the board misses two replies running while wired,
  // the UART takes over for WIRE_HOLDOFF_US ("wire_fallback" in the #stat
  // rows counts these).
  void set_wire(bool on) { this->wire_wanted_.store(on, std::memory_order_relaxed); }
  // Edge timing (edge_timing.h): measures every exchange on the wire and
  // writes "#timing" rows (one per kind of request every 10 s: how long
  // after the request the reply starts, the reply's byte gaps, both bit
  // times). A missed reply writes "#miss" and the exchanges around it as
  // "#x" rows; set_timing_raw() writes every exchange for a while.
  void set_timing(bool on) { this->timing_on_ = on; }
  void set_timing_raw(uint32_t seconds);
  bool wire_wanted() const { return this->wire_wanted_.load(std::memory_order_relaxed); }
  // Whether a board that repeats a frame takes the wire away (see above).
  // Off: the wire stays whatever the board does.
  void set_wire_fallback(bool on) { this->wire_fallback_.store(on, std::memory_order_relaxed); }
  bool revive(Revive step, uint32_t ms, bool force);

  // LinkPort: called by the link, from the link task.
  uint64_t now_us() override;
  void to_board(const uint8_t *data, size_t n) override;
  bool reply_now(const uint8_t *request, size_t n) override;
  // The stand-in answers only if the answer can start no later than `max_us`
  // after the end of the request (measured in hardware, see edge_timing.h),
  // and, for tests, not before `min_us`. Without edge timing: always.
  void set_standin_window(uint32_t min_us, uint32_t max_us) {
    this->standin_min_us_.store(min_us, std::memory_order_relaxed);
    this->standin_max_us_.store(max_us, std::memory_order_relaxed);
  }
  // Test: the stand-in answers although the display is connected.
  void set_force_standin(bool on);
  void set_display_reinit(bool on);
  // Whether the stand-in's everyday answers go out from the board line's
  // receive interrupt (on, the default) or all from the link task.
  void set_standin_fast(bool on) { this->fast_wanted_.store(on, std::memory_order_relaxed); }
  void event(LinkEvent::Kind kind, uint8_t note, const uint8_t *data, size_t n, uint32_t ms) override;
  const std::string &job_result() const { return this->machine_.result(); }
  void set_bytes_sensor(size_t i, sensor::Sensor *s) { this->lines_[i].bytes_sensor = s; }
  void set_good_sensor(size_t i, sensor::Sensor *s) { this->lines_[i].good_sensor = s; }
  void set_bad_sensor(size_t i, sensor::Sensor *s) { this->lines_[i].bad_sensor = s; }
  void set_dropped_sensor(sensor::Sensor *s) { this->dropped_sensor_ = s; }

  void setup() override;
  void loop() override;
  void on_shutdown() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

 protected:
  void open_listener_();
  void accept_client_();
  void close_client_();
  void queue_(const char *data, size_t len);
  void flush_();
  void publish_counters_();
  // One pass over a chunk of bytes from a line: counters, frames, capture.
  void observe_bytes_(Line &line, const uint8_t *data, size_t n, uint32_t ms, bool ignored = false);
  void on_note_(uint8_t note, const uint8_t *data, size_t len, uint32_t ms);
  // One "#board <what> ..." row: what the board is repeating and what this
  // side was doing.
  void queue_diag_(const char *what, const uint8_t *data, size_t len, uint32_t at_ms);
  bool keeping_boot_() const { return !this->had_client_ && !this->boot_full_; }
  static void link_task_trampoline_(void *self);
  void link_task_();
  Link::Standin link_standin_();
  void start_job_(Machine::Goal goal, int target, int hint = -1);
  int native_(float degc) const;
  bool steam_1014_tainted_{false};
  int boiler_page_state_{-1};
  uint32_t boiler_page_ms_{0};
  // Kept across restarts: the board can still be holding a menu value in
  // 1014 when the ESP comes back.
  ESPPreferenceObject taint_pref_;
  void set_steam_taint_(bool tainted);
  struct CalDay {
    bool known{false};
    uint8_t t[8];
    bool en[2];
  };
  CalDay cal_[8];
  // Saved across restarts: with D- inline, the schedule can't change while
  // the ESP is down.
  ESPPreferenceObject cal_pref_;
  bool start_cal_set_(int day, const int times[8], const int enabled[2]);
  void on_frame_(Line &line, const uint8_t *f, size_t n, uint32_t ms);

  uint16_t port_{6638};
  uint8_t h0_{0x5A};
  uint8_t h1_{0xA5};
  std::vector<Line> lines_;
  int listen_fd_{-1};
  int client_fd_{-1};
  // Text waiting to go out to the client. Capped so a stalled client can't eat
  // the heap; anything over the cap is counted as dropped.
  std::string out_;
  uint32_t dropped_{0};
  // Rows from before the first client connected, sent to it once.
  std::string boot_;
  bool boot_full_{false};
  bool had_client_{false};
  // Bytes written to the board. Changed with link_lock_ held.
  uint32_t tx_bytes_{0};
  uint32_t tx_reported_{0};
  sensor::Sensor *dropped_sensor_{nullptr};
  HighFrequencyLoopRequester high_freq_;
  // The main loop's decoded copy of the traffic, built from the link's events.
  VpStore vps_;
  Machine machine_;
  // The real-time half. Runs in link_task_ on its own core priority; every
  // access from loop() takes link_lock_ (held for microseconds at a time).
  Link link_;
  SemaphoreHandle_t link_lock_{nullptr};
  QueueHandle_t events_{nullptr};
  TaskHandle_t task_{nullptr};
  Line *board_line_{nullptr};
  Line *display_line_{nullptr};
  // loop() side: the display's bytes last read were marked as ignored by the
  // link (connected but not set up), and were kept out of the decoded state.
  bool display_ignored_{false};
  uint32_t display_ignored_ms_{0};
  std::atomic<uint32_t> test_delay_us_{0};
  // The stock display starts its answer 4-130 us after the request ends.
  std::atomic<uint32_t> standin_min_us_{0};
  std::atomic<uint32_t> standin_max_us_{STANDIN_MAX_US};
  static constexpr uint32_t STANDIN_MAX_US = 400;
  static void rx_notify_(uart_port_t num, uart_select_notif_t what, BaseType_t *woken);
  // The interrupt-level stand-in (see fast_parser.h). Link task only.
  std::atomic<bool> fast_wanted_{true};
  bool fast_failed_{false};
  void fast_install_();
  void fast_update_(uint32_t gen);
  size_t read_board_(uint8_t *chunk, size_t max, bool &answered, bool &pressed);
  uint16_t fast_key_vp_{0x1000};
  std::atomic<uint64_t> mute_until_us_{0};
  uint32_t muted_bytes_{0};  // link_lock_
  // Edge timing: all of it belongs to loop().
  struct TimingStats {
    static constexpr size_t KEEP = 160;
    uint32_t n{0};
    int32_t lat[KEEP];
    int32_t lat_min{INT32_MAX}, lat_max{INT32_MIN};
    uint32_t span_min{UINT32_MAX}, span_max{0};
    int32_t gap_max{INT32_MIN};
    uint8_t gap_at{0};
    double rep_bit{0}, req_bit{0};
    void clear() { *this = TimingStats{}; }
  };
  static constexpr size_t TIMING_RING = 12;
  void timing_loop_();
  void timing_report_();
  void timing_row_(const Exchange &x, const char *tag);
  char timing_src_();
  bool timing_on_{false};
  EdgeTiming timing_;
  TimingStats timing_stats_[Exchange::CLASSES];
  Exchange timing_ring_[TIMING_RING];
  uint8_t timing_ring_n_{0};
  uint8_t timing_ring_at_{0};
  uint32_t timing_raw_until_{0};
  bool timing_raw_{false};
  uint8_t timing_after_miss_{0};
  char timing_window_src_{0};
  int timing_window_page_{-2};
  bool timing_window_mixed_{false};
  // Wire mode. Everything but wire_wanted_ belongs to the link task (or to
  // whoever holds link_lock_).
  void update_wire_();
  void wire_set_(bool on);
  std::atomic<bool> wire_wanted_{false};
  std::atomic<bool> wire_fallback_{false};
  bool wired_{false};
  std::atomic<bool> wired_now_{false};  // wired_, for readers without the lock
  bool wire_failed_{false};     // no usable pins: never wired
  uint64_t wire_holdoff_until_us_{0};
  uint32_t wire_fallbacks_{0};  // times a board missing replies took the wire away
  int wire_rx_pin_{-1};
  int wire_tx_pin_{-1};
  uint32_t wire_bytes_{0};     // display bytes that went by wire
  uint32_t wire_switches_{0};  // times the pin changed hands
  uint32_t wire_lost_{0};      // bytes of the bridge's own dropped while wired
  // A reply is over this long after the request that asked for it was read.
  static constexpr uint64_t WIRE_QUIET_US = 5000;
  // Longest the two looks at the lines may be apart (see update_wire_).
  static constexpr uint64_t WIRE_LOOK_US = 200;
  static constexpr uint64_t WIRE_HOLDOFF_US = 30000000;
  std::atomic<uint32_t> events_dropped_{0};
  // Bytes gathered into one event per frame (link task only).
  void flush_pending_();
  void flush_pending_if_whole_();
  LinkEvent pend_;
  uint16_t pend_len_{0};
  uint64_t pend_since_us_{0};
  uint32_t seen_dropped_{0};
  // Longest time between two passes of the link task since the last report:
  // bytes can sit in the UART driver this long before the link sees them.
  uint32_t max_task_gap_us_{0};
  std::string reported_result_;
  // Longest gap between loop() runs since the last report. With the link in
  // its own task this no longer delays replies; it shows how busy the loop is.
  uint32_t last_loop_us_{0};
  uint32_t max_loop_gap_us_{0};
  void report_stats_();
};

}  // namespace esphome::dwin_tap
