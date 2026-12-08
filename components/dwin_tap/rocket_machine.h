#pragma once

// What the bridge knows about the machine, and how it reaches a goal (brew
// target, steam on/off, ...) by pressing the same buttons a person would.
// No ESPHome dependencies, so tests/test_machine.cpp can drive it against a
// simulated board on the host. Protocol facts are in docs/protocol.md.

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace esphome::dwin_tap {

// Board VPs.
static const uint16_t VP_PAGE_SET = 0x0085;  // the board switches the display's page
static const uint16_t VP_PAGE = 0x1001;      // page mirror (board writes it, display reports it)
static const uint16_t VP_UNIT = 0x1010;      // 0 = Celsius, 1 = Fahrenheit (the display's setting)
// Temperatures and setpoints are in the display's unit: readings are
// 1000 + degC in Celsius but plain degF in Fahrenheit; setpoints are plain in
// both. In Fahrenheit the setpoints move in 1 degF steps.
static const uint16_t VP_COFFEE = 0x1011;    // reading, as the display shows it
static const uint16_t VP_STEAM = 0x1012;     // reading
static const uint16_t VP_STEAM_SET = 0x1014;
static const uint16_t VP_HEATER = 0x1016;
static const uint16_t VP_WATER = 0x1018;  // 2 = tank OK
static const uint16_t VP_SHOT = 0x101E;   // 1000 + seconds
static const uint16_t VP_ECO = 0x1101;
static const uint16_t VP_BREW_SET = 0x1103;
static const uint16_t VP_STEAM_SET_EDIT = 0x1104;
static const uint16_t VP_BOILER = 0x1105;

// Pages, as reported in the key poll reply.
static const int PAGE_STANDBY = 1;
static const int PAGE_HOME = 2;
static const int PAGE_SHOT = 3;
static const int PAGE_MENU = 4;
static const int PAGE_SETTINGS = 5;      // brew settings, steam boiler on
static const int PAGE_SETTINGS_OFF = 6;  // brew settings, steam boiler off
static const int PAGE_STEAM = 7;
static const int PAGE_MENU_ROOT = 23;

// Keys.
static const uint16_t KEY_SETTINGS = 0x0001;
static const uint16_t KEY_STEAM_PAGE = 0x0002;
static const uint16_t KEY_BREW_UP = 0x0003;
static const uint16_t KEY_BREW_DOWN = 0x0004;
static const uint16_t KEY_STEAM_UP = 0x0005;
static const uint16_t KEY_STEAM_DOWN = 0x0006;
static const uint16_t KEY_BOILER = 0x0008;
static const uint16_t KEY_ECO = 0x0009;
static const uint16_t KEY_STANDBY = 0x000A;
static const uint16_t KEY_WAKE = 0x000B;
static const uint16_t KEY_BACK = 0x002F;
static const uint16_t NO_CLAIM = 0xFFFF;

// Clock. The always-on block carries the running clock (1019 minute, 101A
// hour, 101B day, 101C month as 100 + n, 101D year as two digits). Setting
// it: 000D on the menu opens the clock screen with an edit copy (1200-1204);
// each field has its own page (the display switches them by itself) and +/-
// keys; 0019 saves and returns to the menu.
static const uint16_t KEY_CLOCK = 0x000D;
static const uint16_t KEY_CLOCK_SAVE = 0x0019;
static const int PAGE_CLOCK = 12;
static const uint16_t VP_CLOCK_MINUTE = 0x1019;
static const uint16_t VP_CLOCK_HOUR = 0x101A;
static const uint16_t VP_CLOCK_DAY = 0x101B;
static const uint16_t VP_CLOCK_MONTH = 0x101C;
static const uint16_t VP_CLOCK_YEAR = 0x101D;
// Calendar (the machine's own on/off schedule). 1102 = calendar on (menu key
// 002C toggles it; turning it on shows a notice, page 24, confirmed by
// 001B). 001A on the menu opens the schedule (page 10) and sends that day's
// block: 1111 day (1 = Monday), 1112 selected field, 1113-111A the 8 times
// (Time 1 on h/m, off h/m, Time 2 on h/m, off h/m; 100 + n), 111B/111C the
// Time 1/2 switches. 001C next day; 0020-0027 select a field (pages 10, 18,
// 19, 20 for each on/off pair); 0029/0028 +/-; 001E/001F toggle Time 1/2;
// 002B back to the menu. Changes apply as they're made; there's no save.
static const uint16_t VP_CAL_ON = 0x1102;
static const uint16_t VP_CAL_DAY = 0x1111;
static const uint16_t VP_CAL_FIELD = 0x1112;
static const uint16_t VP_CAL_T0 = 0x1113;
static const uint16_t VP_CAL_EN1 = 0x111B;
static const uint16_t KEY_CAL_OPEN = 0x001A;
static const uint16_t KEY_CAL_NOTICE_OK = 0x001B;
static const uint16_t KEY_CAL_NEXT = 0x001C;
static const uint16_t KEY_CAL_EN1 = 0x001E;
static const uint16_t KEY_CAL_FIELD0 = 0x0020;
static const uint16_t KEY_CAL_DOWN = 0x0028;
static const uint16_t KEY_CAL_UP = 0x0029;
static const uint16_t KEY_CAL_EXIT = 0x002B;
static const uint16_t KEY_CAL_TOGGLE = 0x002C;
static const int PAGE_CAL = 10;
static const int PAGE_CAL_NOTICE = 24;
// 21 is the calendar with both periods switched off (seen 21:17:33).
inline bool is_cal_page(int p) { return p == PAGE_CAL || (p >= 18 && p <= 21); }

// Days since 2000-01-01 (Howard Hinnant's days_from_civil, shifted).
inline int32_t days_since_2000(int year, int month, int day) {
  int y = 2000 + year - (month <= 2);
  int era = y / 400;
  int yoe = y - era * 400;
  int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 730425;
}

struct ClockField {
  uint16_t vp;    // edit value
  int page;       // the field's page
  uint16_t up, down;
  int offset;     // 100 for everything but the year
};
// In the order they're set: month and year first, since the board limits
// the day to the month's length.
static const ClockField CLOCK_FIELDS[5] = {
    {0x1201, 14, 0x0010, 0x0011, 100},  // month
    {0x1202, 15, 0x0012, 0x0013, 0},    // year (two digits)
    {0x1200, 12, 0x000E, 0x000F, 100},  // day: wraps within the month
    {0x1203, 16, 0x0014, 0x0015, 100},  // hour
    {0x1204, 17, 0x0016, 0x0017, 100},  // minute
};

// Latest value of every VP the board wrote, plus the page the display last
// reported. seq() orders updates, so "was X written after I pressed?" is a
// comparison with counter() taken at press time.
class VpStore {
 public:
  struct Entry {
    uint16_t value;
    uint32_t seq;
    uint32_t ms;
    uint32_t changed_ms;  // when the value last differed from the one before
    bool moved;           // false until then: a first sighting is not a change
  };

  // A complete frame with a good CRC: header, LEN, payload, CRC.
  void on_frame(const uint8_t *f, size_t n, uint32_t now_ms) {
    if (n < 6 || f[2] + 3u != n)
      return;
    const uint8_t *p = f + 3;
    size_t pl = f[2] - 2;  // payload without CRC
    if (p[0] == 0x82 && pl >= 5 && (pl - 3) % 2 == 0) {
      // Board VP write (the display's "82 4F 4B" ack is too short to match).
      uint16_t vp = (p[1] << 8) | p[2];
      for (size_t i = 0; i < (pl - 3) / 2; i++)
        this->set_(vp + i, (p[3 + 2 * i] << 8) | p[4 + 2 * i], now_ms);
    } else if (p[0] == 0x83 && pl >= 8 && pl == 4u + 2 * p[3] && ((p[1] << 8) | p[2]) == 0x1000) {
      // Display's reply to the key poll: key, page, ...
      int page = (p[6] << 8) | p[7];
      if (page != this->page_) {
        // Coming from unknown (start-up, forget()) is not the page opening.
        this->page_moved_ = this->page_ >= 0;
        this->page_changed_ms_ = now_ms;
      }
      this->page_ = page;
      this->key_ = (p[4] << 8) | p[5];
      this->page_seq_ = ++this->counter_;
      if (this->key_)
        this->touch_seq_ = this->page_seq_;
      this->page_ms_ = now_ms;
    }
  }

  bool known(uint16_t vp) const { return this->vps_.count(vp) != 0; }
  uint16_t value(uint16_t vp) const {
    auto it = this->vps_.find(vp);
    return it == this->vps_.end() ? 0 : it->second.value;
  }
  uint32_t seq(uint16_t vp) const {
    auto it = this->vps_.find(vp);
    return it == this->vps_.end() ? 0 : it->second.seq;
  }
  uint32_t ms(uint16_t vp) const {
    auto it = this->vps_.find(vp);
    return it == this->vps_.end() ? 0 : it->second.ms;
  }
  uint32_t changed_ms(uint16_t vp) const {
    auto it = this->vps_.find(vp);
    return it == this->vps_.end() ? 0 : it->second.changed_ms;
  }
  int page() const { return this->page_; }
  bool moved(uint16_t vp) const {
    auto it = this->vps_.find(vp);
    return it != this->vps_.end() && it->second.moved;
  }
  // The page was seen to change to the current one (and when).
  bool page_moved() const { return this->page_moved_; }
  uint32_t page_changed_ms() const { return this->page_changed_ms_; }
  // Last reply that carried a real touch (the display's own bytes, before
  // any swap), as a seq.
  uint32_t touch_seq() const { return this->touch_seq_; }
  uint32_t page_seq() const { return this->page_seq_; }
  uint32_t page_ms() const { return this->page_ms_; }
  uint32_t counter() const { return this->counter_; }

  // Forgets every value and the page, after traffic was missed: unknown is
  // right until the board sends it again, a stale value is not. The counters
  // keep running so sequence numbers taken earlier stay in the past.
  void forget() {
    this->vps_.clear();
    this->page_ = -1;
    this->page_moved_ = false;
    this->key_ = 0;
  }

 protected:
  void set_(uint16_t vp, uint16_t value, uint32_t now_ms) {
    // Bounded: the board only uses a few dozen VPs, but a stray write range
    // must not grow the map forever.
    if (!this->vps_.count(vp) && this->vps_.size() >= 512)
      return;
    auto it = this->vps_.find(vp);
    bool seen = it != this->vps_.end(), same = seen && it->second.value == value;
    this->vps_[vp] = Entry{value, ++this->counter_, now_ms, same ? it->second.changed_ms : now_ms,
                           same ? it->second.moved : seen};
  }

  std::map<uint16_t, Entry> vps_;
  int page_{-1};
  uint16_t key_{0};
  uint32_t page_seq_{0};
  uint32_t page_changed_ms_{0};
  bool page_moved_{false};
  uint32_t touch_seq_{0};
  uint32_t page_ms_{0};
  uint32_t counter_{0};
};

// The board has no "pump on" value. It opens the shot page when the pump
// starts and counts VP_SHOT up once a second (0.9 to 1.1 s apart on the wire,
// 1.44 s the worst in five weeks of captures), then holds the last second and
// leaves the page up for about 5 s more. So the pump runs while the shot page
// is up and the timer moved, or the page opened, within the last 1.6 s. A
// first sighting after start-up or forget() counts as neither, so a bridge
// that comes up during those 5 s does not report a pump run.
static const uint32_t PUMP_QUIET_MS = 1600;
inline bool pump_running(const VpStore &s, uint32_t now_ms) {
  if (s.page() != PAGE_SHOT)
    return false;
  if (s.page_moved() && now_ms - s.page_changed_ms() < PUMP_QUIET_MS)
    return true;
  return s.moved(VP_SHOT) && now_ms - s.changed_ms(VP_SHOT) < PUMP_QUIET_MS;
}

// Runs one goal at a time as a series of checked presses: press, wait for
// the board to write the VP that proves it acted, wait for the display's
// next poll reply (so the page is current), plan the next press. Anything
// unexpected stops the job and backs out of whatever settings page it
// opened.
class Machine {
 public:
  enum Goal { NONE, BREW, STEAM, BOILER, ECO, POWER, CLOCK, CAL_ENABLE, CAL_READ, CAL_SET };

  static const uint32_t STEP_TIMEOUT_MS = 2500;
  static const uint32_t SETTLE_TIMEOUT_MS = 2500;
  static const uint32_t JOB_TIMEOUT_MS = 40000;
  static const uint8_t MAX_STEPS = 40;
  // A clock set can need one press per minute of difference.
  static const uint32_t CLOCK_TIMEOUT_MS = 180000;
  static const uint8_t CLOCK_MAX_STEPS = 150;

  // Sets the machine clock (year two digits). Same rules as start().
  bool start_clock(int year, int month, int day, int hour, int minute, uint32_t now_ms) {
    if (year < 0 || year > 99 || month < 1 || month > 12 || day < 1 || day > days_in_month(year, month) ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59) {
      this->result_ = "invalid date";
      return false;
    }
    if (!this->start(CLOCK, 0, now_ms))
      return false;
    int t[5] = {month, year, day, hour, minute};
    for (int i = 0; i < 5; i++)
      this->clock_[i] = t[i];
    return true;
  }

  // Calendar day edit: day 1-7, times[8] in CAL field order and enabled[2];
  // -1 anywhere means "leave as it is".
  bool start_cal_set(int day, const int times[8], const int enabled[2], uint32_t now_ms) {
    if (day < 1 || day > 7) {
      this->result_ = "invalid day";
      return false;
    }
    for (int i = 0; i < 8; i++)
      if (times[i] >= 0 && times[i] > (i % 2 ? 59 : 23)) {
        this->result_ = "invalid time";
        return false;
      }
    if (!this->start(CAL_SET, day, now_ms))
      return false;
    for (int i = 0; i < 8; i++)
      this->cal_t_[i] = times[i];
    this->cal_en_[0] = enabled[0];
    this->cal_en_[1] = enabled[1];
    return true;
  }

  static int days_in_month(int year, int month) {
    static const int DAYS[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && year % 4 == 0 ? 29 : DAYS[month - 1];
  }

  // Returns false (and sets result) if a job is running or the target is out
  // of range. target and hint are in the display's unit (fahrenheit says
  // which). hint: last known value of a setting the board hasn't reported
  // since boot (it only sends settings when they change), or -1.
  bool start(Goal goal, int target, uint32_t now_ms, int hint = -1, bool fahrenheit = false) {
    if (this->goal_ != NONE) {
      this->result_ = "busy";
      return false;
    }
    int lo = goal == BREW ? BREW_MIN : STEAM_MIN, hi = goal == BREW ? BREW_MAX : STEAM_MAX;
    if (fahrenheit) {
      lo = lo * 9 / 5 + 32;
      hi = hi * 9 / 5 + 32;
    }
    if ((goal == BREW || goal == STEAM) && (target < lo || target > hi)) {
      this->result_ = "target out of range";
      return false;
    }
    this->goal_ = goal;
    this->target_ = target;
    this->hint_ = hint;
    this->fahrenheit_ = fahrenheit;
    this->job_ = Job{};
    this->job_.started_ms = now_ms;
    this->result_ = "running";
    return true;
  }

  bool busy() const { return this->goal_ != NONE; }
  // Stops a running job for an outside reason (backs out like any failure).
  // now_ms: backing out is timed from here, not from the last tick.
  template<typename Press> void abort(const char *why, const VpStore &vps, uint32_t now_ms, Press &&press) {
    this->now_ms_ = now_ms;
    if (this->goal_ != NONE)
      this->fail_(why, vps, press);
  }
  // Drops what a job worked out for itself, after traffic was missed.
  void forget_learned() { this->learned_cal_on_ = -1; }
  // Calendar state a job worked out without the board reporting it (an off
  // request that found the turn-on notice), or -1.
  int learned_cal_on() const { return this->learned_cal_on_; }
  const std::string &result() const { return this->result_; }

  // press(key, page, claim) arms one press on the relay; press(0, 0, 0)
  // cancels whatever is armed.
  template<typename Press> void tick(const VpStore &vps, uint32_t now_ms, Press &&press) {
    if (this->goal_ == NONE)
      return;
    Job &j = this->job_;
    this->now_ms_ = now_ms;
    if (!j.ticked) {
      // Plan only from a display reply that arrives after the job starts:
      // the last one may be from before the machine lost power.
      j.ticked = true;
      j.settle_seq = vps.counter();
      j.settle_ms = now_ms;
      j.touch_base = vps.touch_seq();
    }
    if (vps.touch_seq() > j.touch_base) {
      // Someone is using the screen: stop at once and press nothing more.
      press(0, 0, 0);
      this->goal_ = NONE;
      this->recovering_ = false;
      this->result_ = "failed: screen was touched";
      return;
    }
    // Clock and calendar edits can need one press per minute of change.
    bool clock = this->goal_ == CLOCK || this->goal_ == CAL_SET || this->goal_ == CAL_READ;
    if ((this->goal_ == BREW || this->goal_ == STEAM) && vps.known(VP_UNIT) &&
        (vps.value(VP_UNIT) == 1) != this->fahrenheit_)
      return this->fail_("display unit changed", vps, press);
    if (now_ms - j.started_ms > (clock ? CLOCK_TIMEOUT_MS : JOB_TIMEOUT_MS))
      return this->fail_("took too long", vps, press);
    if (j.waiting) {
      if (vps.seq(j.expect_vp) > j.base_seq || (j.expect_vp2 && vps.seq(j.expect_vp2) > j.base_seq)) {
        j.waiting = false;
        j.settle_seq = vps.counter();
        j.settle_ms = now_ms;
      } else if (now_ms - j.step_ms > STEP_TIMEOUT_MS) {
        return this->fail_(j.timeout_msg, vps, press);
      }
      return;
    }
    // Plan from a display reply newer than the board's last response, so
    // the page is the one the board just switched to.
    if (vps.page_seq() <= j.settle_seq) {
      if (now_ms - j.settle_ms > SETTLE_TIMEOUT_MS)
        return this->fail_("no reply from the display", vps, press);
      return;
    }
    Step s;
    const char *err = nullptr;
    if (this->recovering_) {
      if (!this->plan_recover_(vps, s) || j.recover_steps++ >= 4) {
        this->goal_ = NONE;
        this->recovering_ = false;
        this->result_ = "failed: " + this->fail_reason_;
        return;
      }
    } else if (!this->plan_(vps, s, err)) {
      if (err)
        return this->fail_(err, vps, press);
      this->goal_ = NONE;
      this->result_ = "ok";
      return;
    }
    if (++j.steps > (clock ? CLOCK_MAX_STEPS : MAX_STEPS))
      return this->fail_("too many presses", vps, press);
    press(s.key, (uint16_t) s.page, s.claim);
    j.waiting = true;
    j.expect_vp = s.expect_vp;
    j.expect_vp2 = s.expect_vp2;
    j.base_seq = vps.counter();
    j.step_ms = now_ms;
    j.timeout_msg = s.timeout_msg;
    j.last_key = s.key;
  }

  // Celsius; converted for a Fahrenheit display.
  static const int BREW_MIN = 80;
  static const int BREW_MAX = 105;
  static const int STEAM_MIN = 100;
  static const int STEAM_MAX = 135;

 protected:
  struct Step {
    uint16_t key{0};
    int page{0};
    uint16_t claim{NO_CLAIM};
    uint16_t expect_vp{0};
    uint16_t expect_vp2{0};  // either one proves the board acted
    const char *timeout_msg{"board didn't respond"};
  };
  struct Job {
    uint32_t started_ms{0};
    bool ticked{false};
    uint32_t touch_base{0};
    uint8_t recover_steps{0};
    bool waiting{false};
    uint16_t expect_vp{0};
    uint16_t expect_vp2{0};
    uint8_t restored{0};  // calendar switches put back while recovering (bit per period)
    uint32_t base_seq{0};
    uint32_t step_ms{0};
    uint32_t settle_seq{0};
    uint32_t settle_ms{0};
    const char *timeout_msg{""};
    uint16_t last_key{0};
    uint8_t steps{0};
    bool opened{false};    // we opened a settings page
    bool finished{false};  // goal reached, backing out
    bool toggled{false};   // pressed a toggle once already
    uint8_t toggles{0};
    bool probed{false};    // pressed +/- once just to learn the setpoint
    uint8_t day_presses{0};
    int orig_en[2]{-1, -1};
    int last_value{-1};    // setpoint before the last +/- press
  };

  static bool is_settings(int p) { return p == PAGE_SETTINGS || p == PAGE_SETTINGS_OFF; }

  static Step step(uint16_t key, int page, uint16_t expect_vp, const char *timeout_msg,
                   uint16_t claim = NO_CLAIM) {
    Step s;
    s.key = key;
    s.page = page;
    s.claim = claim;
    s.expect_vp = expect_vp;
    s.timeout_msg = timeout_msg;
    return s;
  }

  // Next press for the current goal. Returns false when there is nothing
  // left to press: done if err stays null, failed otherwise.
  bool plan_(const VpStore &vps, Step &s, const char *&err) {
    Job &j = this->job_;
    int p = vps.page();
    switch (this->goal_) {
      case BREW:
      case STEAM: {
        bool brew = this->goal_ == BREW;
        bool set_page_ok = brew ? is_settings(p) : p == PAGE_STEAM;
        if (p == PAGE_HOME) {
          if (j.finished)
            return false;
          if (j.opened) {
            err = "settings closed unexpectedly";
            return false;
          }
          j.opened = true;
          s = brew ? step(KEY_SETTINGS, p, VP_PAGE_SET, "brew settings didn't open")
                   : step(KEY_STEAM_PAGE, p, VP_PAGE_SET, "steam settings didn't open (is the steam boiler off?)");
          return true;
        }
        // Only settings pages this job opened: never edit a screen someone
        // is using.
        if (!set_page_ok || !j.opened) {
          err = "machine isn't on the home screen";
          return false;
        }
        // The board sends the settings block only when a setting changes,
        // and every change since boot went through us, so a known value is
        // current.
        // The settings block (1103/1104) is the only reliable source: the
        // always-on copy of the steam setpoint (1014) gets reused by the
        // clock and calendar screens.
        uint16_t vp = brew ? VP_BREW_SET : VP_STEAM_SET_EDIT;
        int cur;
        if (vps.known(vp))
          cur = vps.value(vp);
        else if (!j.probed) {
          // Not reported since boot: one press toward the target (by the
          // last known value, else down) makes the board send it.
          j.probed = true;
          bool up = this->hint_ >= 0 && this->hint_ < this->target_;
          s = step(brew ? (up ? KEY_BREW_UP : KEY_BREW_DOWN) : (up ? KEY_STEAM_UP : KEY_STEAM_DOWN), p, vp,
                   "setpoint didn't change");
          return true;
        } else {
          err = "setpoint not reported";
          return false;
        }
        if (j.last_value >= 0 && cur == j.last_value) {
          err = "board stopped changing the setpoint (limit?)";
          return false;
        }
        if (cur == this->target_) {
          j.finished = true;
          j.last_value = -1;
          s = step(KEY_BACK, p, VP_PAGE_SET, "settings didn't close");
          return true;
        }
        j.last_value = cur;
        bool up = cur < this->target_;
        uint16_t key = brew ? (up ? KEY_BREW_UP : KEY_BREW_DOWN) : (up ? KEY_STEAM_UP : KEY_STEAM_DOWN);
        s = step(key, p, vp, "setpoint didn't change");
        return true;
      }
      case BOILER: {
        if (p == PAGE_HOME) {
          if (j.finished)
            return false;
          if (j.opened) {
            err = "settings closed unexpectedly";
            return false;
          }
          j.opened = true;
          s = step(KEY_SETTINGS, p, VP_PAGE_SET, "settings didn't open");
          return true;
        }
        if (!is_settings(p) || !j.opened) {
          err = "machine isn't on the home screen";
          return false;
        }
        bool on = vps.known(VP_BOILER) && vps.ms(VP_BOILER) >= j.started_ms ? vps.value(VP_BOILER) != 0
                                                                            : p == PAGE_SETTINGS;
        if (on == (this->target_ != 0)) {
          j.finished = true;
          s = step(KEY_BACK, p, VP_PAGE_SET, "settings didn't close");
          return true;
        }
        if (j.toggled) {
          err = "steam boiler didn't switch";
          return false;
        }
        j.toggled = true;
        s = step(KEY_BOILER, p, VP_BOILER, "steam boiler didn't switch");
        return true;
      }
      case ECO: {
        // Only a value the board reported since boot counts as confirmed.
        // A saved hint can be stale (lost power right after a change), so
        // with only a hint the first press finds out where eco really is.
        int want = this->target_ != 0;
        int state = vps.known(VP_ECO) ? vps.value(VP_ECO) != 0 : -1;
        if (p == PAGE_HOME) {
          if (state == want)
            return false;
          if (j.toggles >= 2) {
            err = "eco didn't switch";
            return false;
          }
          // Eco lives on a menu page the display opens by itself, so the
          // press reports that page. With the state unknown, the first
          // press tells us where it landed; a second one fixes it.
          j.toggles++;
          s = step(KEY_ECO, p, VP_ECO, "eco didn't switch", PAGE_MENU);
          return true;
        }
        if (p == PAGE_MENU && j.toggles) {
          // The board now thinks the display is on the menu: back out as if
          // from settings, which sends the display home.
          s = step(KEY_BACK, p, VP_PAGE_SET, "didn't return home", PAGE_SETTINGS);
          return true;
        }
        err = "machine isn't on the home screen";
        return false;
      }
      case POWER: {
        bool want_on = this->target_ != 0;
        if (want_on) {
          if (p != PAGE_STANDBY)
            return false;
          if (j.toggled) {
            err = "machine didn't wake";
            return false;
          }
          j.toggled = true;
          s = step(KEY_WAKE, p, VP_PAGE, "machine didn't wake");
          return true;
        }
        if (p == PAGE_STANDBY)
          return false;
        if (p != PAGE_HOME || j.toggled) {
          err = j.toggled ? "machine didn't go to standby" : "machine isn't on the home screen";
          return false;
        }
        j.toggled = true;
        s = step(KEY_STANDBY, p, VP_PAGE_SET, "machine didn't go to standby", PAGE_MENU_ROOT);
        return true;
      }
      case CLOCK:
        return this->plan_clock_(vps, s, err);
      case CAL_ENABLE:
        return this->plan_cal_enable_(vps, s, err);
      case CAL_READ:
      case CAL_SET:
        return this->plan_cal_(vps, s, err);
      case NONE:
        break;
    }
    return false;
  }

  // Shared by the menu-based jobs once they're done: from the menu, open
  // settings as if from home, then back out (home from the menu is the
  // display's own navigation).
  bool plan_home_from_menu_(int p, Step &s) {
    if (p == PAGE_MENU) {
      s = step(KEY_SETTINGS, p, VP_PAGE_SET, "didn't leave the menu", PAGE_HOME);
      return true;
    }
    if (is_settings(p)) {
      s = step(KEY_BACK, p, VP_PAGE_SET, "settings didn't close");
      return true;
    }
    return false;
  }

  bool plan_cal_enable_(const VpStore &vps, Step &s, const char *&err) {
    Job &j = this->job_;
    int p = vps.page();
    bool want = this->target_ != 0;
    if (p == PAGE_HOME) {
      // With the state unknown (after a restart) a toggle may go either way:
      // turning on shows the notice, turning off applies at once. Keep going
      // until the board reports the wanted state.
      // A notice we backed out of means it was off.
      int state = vps.known(VP_CAL_ON) ? vps.value(VP_CAL_ON) != 0 : (j.finished ? 0 : -1);
      if (state == (int) want)
        return false;
      if (j.toggles >= 3) {
        err = "calendar didn't switch";
        return false;
      }
      j.toggles++;
      j.toggled = true;  // pages from here on are ours to back out of
      // The switch is on the menu, which the display opens by itself.
      s = step(KEY_CAL_TOGGLE, p, VP_PAGE_SET, "calendar didn't switch", PAGE_MENU);
      s.expect_vp2 = VP_CAL_ON;
      return true;
    }
    if (p == PAGE_CAL_NOTICE && j.toggles) {
      if (want) {
        s = step(KEY_CAL_NOTICE_OK, p, VP_CAL_ON, "calendar didn't switch on");
        return true;
      }
      // The notice means it was off, which is what we want: leave without
      // confirming (confirming would also lock eco out).
      j.finished = true;
      this->learned_cal_on_ = 0;
      s = step(KEY_SETTINGS, p, VP_PAGE_SET, "didn't leave the notice", PAGE_HOME);
      return true;
    }
    if (j.toggles && this->plan_home_from_menu_(p, s))
      return true;
    err = "machine isn't on the home screen";
    return false;
  }

  bool plan_cal_(const VpStore &vps, Step &s, const char *&err) {
    Job &j = this->job_;
    int p = vps.page();
    bool read = this->goal_ == CAL_READ;
    if (p == PAGE_HOME) {
      if (!j.opened) {
        j.opened = true;
        s = step(KEY_CAL_OPEN, p, VP_CAL_DAY, "calendar didn't open", PAGE_MENU);
        return true;
      }
      if (!j.finished) {
        err = "calendar closed unexpectedly";
        return false;
      }
      if (read)
        return false;
      // Confirm what the board last reported for that day.
      if (vps.value(VP_CAL_DAY) != this->target_) {
        err = "calendar day changed";
        return false;
      }
      for (int i = 0; i < 8; i++)
        if (this->cal_t_[i] >= 0 && vps.value(VP_CAL_T0 + i) - 100 != this->cal_t_[i]) {
          err = "calendar didn't take the new time";
          return false;
        }
      for (int w = 0; w < 2; w++)
        if (this->cal_en_[w] >= 0 && (vps.value(VP_CAL_EN1 + w) != 0) != (this->cal_en_[w] != 0)) {
          err = "calendar switch didn't change";
          return false;
        }
      return false;
    }
    if (j.finished && this->plan_home_from_menu_(p, s))
      return true;
    if (!is_cal_page(p) || !j.opened || j.finished) {
      err = "machine isn't on the home screen";
      return false;
    }
    if (!vps.known(VP_CAL_DAY) || vps.ms(VP_CAL_DAY) < j.started_ms) {
      err = "calendar not reported";
      return false;
    }
    int day = vps.value(VP_CAL_DAY);
    if (read) {
      // Opening sent one day; step through the other six.
      if (j.day_presses < 6) {
        j.day_presses++;
        s = step(KEY_CAL_NEXT, p, VP_CAL_DAY, "next day didn't load");
        return true;
      }
      j.finished = true;
      s = step(KEY_CAL_EXIT, p, VP_PAGE_SET, "calendar didn't close");
      return true;
    }
    if (day != this->target_) {
      if (++j.day_presses > 7) {
        err = "couldn't reach the day";
        return false;
      }
      s = step(KEY_CAL_NEXT, p, VP_CAL_DAY, "next day didn't load");
      return true;
    }
    int en[2] = {vps.value(VP_CAL_EN1) != 0, vps.value(VP_CAL_EN1 + 1) != 0};
    for (int w = 0; w < 2; w++)
      if (j.orig_en[w] < 0)
        j.orig_en[w] = en[w];
    // A switched-off time's fields can't be edited: switch it on first if
    // it needs changes, and back off at the end if that's the target.
    for (int w = 0; w < 2; w++) {
      bool edits = false;
      for (int i = w * 4; i < w * 4 + 4; i++)
        edits |= this->cal_t_[i] >= 0 && vps.value(VP_CAL_T0 + i) - 100 != this->cal_t_[i];
      if (!en[w] && (this->cal_en_[w] == 1 || edits)) {
        s = step(KEY_CAL_EN1 + w, p, VP_CAL_EN1 + w, "calendar switch didn't change");
        return true;
      }
    }
    for (int i = 0; i < 8; i++) {
      int want = this->cal_t_[i];
      int cur = vps.value(VP_CAL_T0 + i) - 100;
      if (want < 0 || cur == want)
        continue;
      if (vps.value(VP_CAL_FIELD) != i) {
        s = step(KEY_CAL_FIELD0 + i, p, VP_CAL_FIELD, "calendar field didn't select");
        return true;
      }
      if (j.last_value == (i << 8 | (cur & 0xFF))) {
        err = "calendar time didn't change";
        return false;
      }
      j.last_value = i << 8 | (cur & 0xFF);
      s = step(cur < want ? KEY_CAL_UP : KEY_CAL_DOWN, p, VP_CAL_T0 + i, "calendar time didn't change");
      return true;
    }
    for (int w = 0; w < 2; w++) {
      int final_en = this->cal_en_[w] >= 0 ? this->cal_en_[w] : j.orig_en[w];
      if (en[w] != final_en) {
        if (j.toggles++ > 4) {
          err = "calendar switch didn't change";
          return false;
        }
        s = step(KEY_CAL_EN1 + w, p, VP_CAL_EN1 + w, "calendar switch didn't change");
        return true;
      }
    }
    j.finished = true;
    s = step(KEY_CAL_EXIT, p, VP_PAGE_SET, "calendar didn't close");
    return true;
  }

  bool plan_clock_(const VpStore &vps, Step &s, const char *&err) {
    Job &j = this->job_;
    int p = vps.page();
    if (p == PAGE_HOME) {
      if (!j.opened) {
        // The clock lives on the menu, which the display opens by itself.
        j.opened = true;
        s = step(KEY_CLOCK, p, CLOCK_FIELDS[2].vp, "clock settings didn't open", PAGE_MENU);
        return true;
      }
      if (!j.finished) {
        err = "clock settings closed unexpectedly";
        return false;
      }
      // Saved: the running clock must be the target or up to 2 minutes
      // past it (time moves on while we press).
      int32_t got = days_since_2000(vps.value(VP_CLOCK_YEAR), vps.value(VP_CLOCK_MONTH) - 100,
                                    vps.value(VP_CLOCK_DAY) - 100) *
                        1440 +
                    (vps.value(VP_CLOCK_HOUR) - 100) * 60 + vps.value(VP_CLOCK_MINUTE) - 100;
      int32_t want = days_since_2000(this->clock_[1], this->clock_[0], this->clock_[2]) * 1440 +
                     this->clock_[3] * 60 + this->clock_[4];
      if (got - want < 0 || got - want > 2) {
        err = "clock didn't take the new time";
        return false;
      }
      return false;
    }
    if (p == PAGE_MENU && j.finished) {
      // Saving lands on the menu. "Back" from there is the display's own
      // navigation, so open settings as if from home, then back out.
      s = step(KEY_SETTINGS, p, VP_PAGE_SET, "didn't leave the menu", PAGE_HOME);
      return true;
    }
    if (is_settings(p) && j.finished) {
      s = step(KEY_BACK, p, VP_PAGE_SET, "settings didn't close");
      return true;
    }
    bool clock_page = p == PAGE_CLOCK || (p >= 14 && p <= 17);
    if (!clock_page || !j.opened || j.finished) {
      err = "machine isn't on the home screen";
      return false;
    }
    for (int i = 0; i < 5; i++) {
      const ClockField &f = CLOCK_FIELDS[i];
      if (!vps.known(f.vp) || vps.ms(f.vp) < j.started_ms) {
        err = "clock values not reported";
        return false;
      }
      int cur = vps.value(f.vp) - f.offset, want = this->clock_[i];
      if (cur == want)
        continue;
      if (j.last_value == (i << 8 | (cur & 0xFF))) {
        err = "clock value didn't change";
        return false;
      }
      j.last_value = i << 8 | (cur & 0xFF);
      bool up = cur < want;
      if (f.vp == 0x1200) {
        // Day wraps within the month (seen: September 30, + gives 1): take
        // the short way round.
        int n = days_in_month(this->clock_[1], this->clock_[0]);
        up = (want - cur + n) % n <= n / 2;
      }
      s = step(up ? f.up : f.down, p, f.vp, "clock value didn't change", (uint16_t) f.page);
      return true;
    }
    j.finished = true;
    s = step(KEY_CLOCK_SAVE, p, VP_PAGE_SET, "clock didn't save", 15);
    return true;
  }

  template<typename Press> void fail_(const char *why, const VpStore &vps, Press &&press) {
    // A press still armed must not land later, after we've given up.
    press(0, 0, 0);
    if (this->recovering_) {
      // Backing out failed too: stop here.
      this->goal_ = NONE;
      this->recovering_ = false;
      this->result_ = "failed: " + this->fail_reason_;
      return;
    }
    // Back out of pages this job opened (and only those) with checked
    // presses, so the display ends where a person expects it. Nothing is
    // saved on the way out: the clock edit is only committed by its save key.
    Step probe;
    this->fail_reason_ = why;
    if (this->plan_recover_(vps, probe, false)) {
      this->recovering_ = true;
      Job &j = this->job_;
      // Backing out gets its own budget (recover_steps), not what's left of
      // the job's: it may have failed by running out of time or presses.
      j.started_ms = this->now_ms_;
      j.steps = 0;
      j.waiting = false;
      j.settle_seq = vps.counter();
      j.settle_ms = this->now_ms_;
      j.recover_steps = 0;
      return;
    }
    this->goal_ = NONE;
    this->result_ = "failed: " + this->fail_reason_;
  }

  // Next press to get back to the home screen from a page this job opened,
  // or false if there is nothing (more) to do.
  // commit=false only asks whether there's anything to do.
  bool plan_recover_(const VpStore &vps, Step &s, bool commit = true) {
    Job &j = this->job_;
    int p = vps.page();
    if (this->goal_ == CAL_SET && is_cal_page(p) && vps.known(VP_CAL_EN1)) {
      // Put back any period switch this job changed, so a failed edit can't
      // leave the machine scheduling itself.
      for (int w = 0; w < 2; w++) {
        int en = vps.value(VP_CAL_EN1 + w) != 0;
        if (j.orig_en[w] >= 0 && en != j.orig_en[w] && !(j.restored & (1 << w))) {
          if (commit)
            j.restored |= 1 << w;
          s = step(KEY_CAL_EN1 + w, p, VP_CAL_EN1 + w, "calendar switch didn't change");
          return true;
        }
      }
    }
    bool clock_page = p == PAGE_CLOCK || (p >= 14 && p <= 17);
    bool cal_toggle = this->goal_ == CAL_ENABLE && j.toggled;
    if ((j.opened || cal_toggle) && (is_settings(p) || p == PAGE_STEAM)) {
      s = step(KEY_BACK, p, VP_PAGE_SET, "settings didn't close");
      return true;
    }
    if (this->goal_ == ECO && j.toggles && p == PAGE_MENU) {
      s = step(KEY_BACK, p, VP_PAGE_SET, "didn't return home", PAGE_SETTINGS);
      return true;
    }
    bool cal = this->goal_ == CAL_ENABLE || this->goal_ == CAL_READ || this->goal_ == CAL_SET;
    if (cal && (j.opened || j.toggled) && (is_cal_page(p) || p == PAGE_MENU || p == PAGE_CAL_NOTICE)) {
      s = step(KEY_SETTINGS, p, VP_PAGE_SET, "didn't leave the calendar", PAGE_HOME);
      return true;
    }
    if (this->goal_ == CLOCK && j.opened && (clock_page || p == PAGE_MENU)) {
      // Leave without saving: open settings as if from home, then back.
      s = step(KEY_SETTINGS, p, VP_PAGE_SET, "didn't leave the clock", PAGE_HOME);
      return true;
    }
    return false;
  }

  Goal goal_{NONE};
  int target_{0};
  bool fahrenheit_{false};
  bool recovering_{false};
  int learned_cal_on_{-1};
  std::string fail_reason_;
  uint32_t now_ms_{0};
  int clock_[5]{};  // month, year, day, hour, minute (CLOCK_FIELDS order)
  int cal_t_[8]{};
  int cal_en_[2]{};
  int hint_{-1};
  Job job_;
  std::string result_{"idle"};
};

}  // namespace esphome::dwin_tap
