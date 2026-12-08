// Host test for rocket_machine.h against a simulated board that behaves like
// the one captured on 2026-10-31 (docs/protocol.md and the phase 3 table).
// g++ -std=c++20 -I components/dwin_tap tests/test_machine.cpp -o /tmp/test_machine && /tmp/test_machine

#include <cstdio>
#include <string>
#include <vector>

#include "dwin_framer.h"
#include "rocket_machine.h"

using namespace esphome::dwin_tap;

static std::vector<uint8_t> frame(std::vector<uint8_t> body) {
  uint16_t crc = crc16_modbus(body.data(), body.size());
  std::vector<uint8_t> out{0x5A, 0xA5, (uint8_t) (body.size() + 2)};
  out.insert(out.end(), body.begin(), body.end());
  out.push_back(crc & 0xFF);
  out.push_back(crc >> 8);
  return out;
}

struct Sim {
  // Machine state.
  int page = PAGE_HOME;
  int mirror = PAGE_HOME;  // VP 1001, what the display reports
  bool steam_on = true, eco = false, standby = false;
  int brew = 95, steam_set = 124;
  // Running clock and the clock screen's edit copy: month, year, day, hour, minute.
  int clk[5] = {10, 26, 1, 20, 14};
  int edit[5] = {0, 0, 0, 0, 0};
  int clock_writes = 0;
  // Calendar: on/off, the day shown, selected field, and per-day schedules
  // (index 1-7), seeded with the captured week.
  int cal_on = 0, cal_day = 1, cal_field = 0;
  int sched[8][8] = {{0}, {5, 1, 10, 1, 13, 1, 15, 1}, {5, 1, 10, 1, 13, 1, 15, 1}, {5, 1, 10, 1, 13, 1, 15, 1},
                     {5, 1, 10, 1, 13, 1, 15, 1}, {6, 0, 11, 0, 14, 0, 16, 0}, {8, 30, 13, 0, 14, 0, 16, 0},
                     {8, 30, 13, 0, 14, 0, 16, 0}};
  int sched_en[8][2] = {{0, 0}, {1, 1}, {1, 1}, {1, 1}, {1, 1}, {1, 0}, {1, 1}, {1, 0}};
  // Board timing.
  uint32_t now = 0, next_poll = 0;
  bool silent = false;  // display unplugged: no polls answered
  uint16_t touch = 0;   // a real touch the display reports at the next poll
  bool ignore_minute = false, ignore_save = false, ignore_cal_updown = false, ignore_notice_ok = false;
  // Relay: one armed press.
  bool armed = false;
  uint16_t key = 0, want_page = 0, claim = NO_CLAIM;
  VpStore vps;
  std::vector<std::string> log;

  void write(uint16_t vp, std::vector<uint16_t> words) {
    std::vector<uint8_t> b{0x82, (uint8_t) (vp >> 8), (uint8_t) vp};
    for (auto w : words) {
      b.push_back(w >> 8);
      b.push_back(w & 0xFF);
    }
    auto f = frame(b);
    vps.on_frame(f.data(), f.size(), now);
  }
  void block() {
    write(0x1100, {1, (uint16_t) eco, (uint16_t) cal_on, (uint16_t) brew, (uint16_t) steam_set, (uint16_t) steam_on, 0, 1,
                   (uint16_t) (brew - 90), (uint16_t) (steam_on ? 7 : 0)});
  }
  void status() {
    write(0x1010, {0, 1096, 1124, 0xD8E0, (uint16_t) steam_set, 0, 0, 1, 2, (uint16_t) (100 + clk[4]),
                   (uint16_t) (100 + clk[3]), (uint16_t) (100 + clk[2]), (uint16_t) (100 + clk[0]),
                   (uint16_t) clk[1], 1000});
  }
  void cal_block() {
    std::vector<uint16_t> w{1, (uint16_t) cal_day, (uint16_t) cal_field};
    for (int i = 0; i < 8; i++)
      w.push_back(100 + sched[cal_day][i]);
    w.push_back(sched_en[cal_day][0]);
    w.push_back(sched_en[cal_day][1]);
    for (int i = 0; i < 7; i++)
      w.push_back(0);
    write(0x1110, w);
  }
  void edit_block() {
    write(0x1200, {(uint16_t) (100 + edit[2]), (uint16_t) (100 + edit[0]), (uint16_t) edit[1],
                   (uint16_t) (100 + edit[3]), (uint16_t) (100 + edit[4])});
  }
  void go(int p) {
    page = mirror = p;
    write(0x0084, {0x5A01, (uint16_t) p});
    write(0x1001, {(uint16_t) p});
  }
  void reply(uint16_t k, uint16_t pg) {
    auto f = frame({0x83, 0x10, 0x00, 0x03, (uint8_t) (k >> 8), (uint8_t) k, (uint8_t) (pg >> 8), (uint8_t) pg, 0, 0});
    vps.on_frame(f.data(), f.size(), now);
  }

  // The board acting on a key read from the display, as captured.
  void act(uint16_t k, int pg) {
    log.push_back("key " + std::to_string(k) + "@" + std::to_string(pg));
    // Opening a page doesn't resend the settings block (captured
    // 18:52:27): it only goes out when a setting changes.
    if (pg == PAGE_HOME && k == KEY_SETTINGS) {
      go(steam_on ? PAGE_SETTINGS : PAGE_SETTINGS_OFF);
    } else if (pg == PAGE_HOME && k == KEY_STEAM_PAGE) {
      if (steam_on)
        go(PAGE_STEAM);
    } else if ((pg == PAGE_SETTINGS || pg == PAGE_SETTINGS_OFF) && (k == KEY_BREW_UP || k == KEY_BREW_DOWN)) {
      int nb = brew + (k == KEY_BREW_UP ? 1 : -1);
      if (nb >= 85 && nb <= 100)
        brew = nb;
      block();
    } else if ((pg == PAGE_SETTINGS || pg == PAGE_SETTINGS_OFF) && k == KEY_BOILER) {
      steam_on = !steam_on;
      block();
      go(steam_on ? PAGE_SETTINGS : PAGE_SETTINGS_OFF);
    } else if (pg == PAGE_STEAM && (k == KEY_STEAM_UP || k == KEY_STEAM_DOWN)) {
      int ns = steam_set + (k == KEY_STEAM_UP ? 1 : -1);
      if (ns >= 115 && ns <= 130)
        steam_set = ns;
      block();
    } else if ((pg == PAGE_SETTINGS || pg == PAGE_SETTINGS_OFF || pg == PAGE_STEAM) && k == KEY_BACK) {
      go(PAGE_HOME);
    } else if (pg == PAGE_MENU && k == KEY_ECO) {
      eco = !eco;
      block();
      mirror = PAGE_MENU;  // the board writes 1001 only; the screen stays
      write(0x1001, {PAGE_MENU});
    } else if (pg == PAGE_SETTINGS && k == KEY_BACK) {
      go(PAGE_HOME);
    } else if (pg == PAGE_MENU_ROOT && k == KEY_STANDBY) {
      standby = true;
      go(PAGE_STANDBY);
    } else if (pg == PAGE_MENU && k == KEY_CAL_OPEN) {
      cal_field = 0;
      cal_block();
      go(PAGE_CAL);
    } else if (pg == PAGE_MENU && k == KEY_CAL_TOGGLE) {
      if (cal_on) {
        cal_on = 0;
        block();
      } else {
        go(PAGE_CAL_NOTICE);
      }
    } else if (pg == PAGE_CAL_NOTICE && k == KEY_CAL_NOTICE_OK && !ignore_notice_ok) {
      cal_on = 1;
      block();
      go(PAGE_MENU);
    } else if (is_cal_page(pg) && k == KEY_CAL_NEXT) {
      cal_day = cal_day % 7 + 1;
      cal_block();
    } else if (is_cal_page(pg) && k >= KEY_CAL_FIELD0 && k < KEY_CAL_FIELD0 + 8) {
      int idx = k - KEY_CAL_FIELD0;
      if (sched_en[cal_day][idx / 4]) {
        cal_field = idx;
        static const int PAGES[4] = {10, 18, 19, 20};
        cal_block();
        go(PAGES[idx / 2]);
      }
    } else if (is_cal_page(pg) && (k == KEY_CAL_UP || k == KEY_CAL_DOWN)) {
      if (sched_en[cal_day][cal_field / 4] && !ignore_cal_updown) {
        int hi = cal_field % 2 ? 59 : 23;
        int &v = sched[cal_day][cal_field];
        v += k == KEY_CAL_UP ? 1 : -1;
        if (v > hi)
          v = 0;
        if (v < 0)
          v = hi;
      }
      cal_block();
    } else if (is_cal_page(pg) && (k == KEY_CAL_EN1 || k == KEY_CAL_EN1 + 1)) {
      int w = k - KEY_CAL_EN1;
      sched_en[cal_day][w] = !sched_en[cal_day][w];
      cal_block();
      if (!sched_en[cal_day][0] && !sched_en[cal_day][1]) {
        go(21);  // both periods off: its own page (captured 21:17:33)
      } else if (w == 0 && !sched_en[cal_day][0] && cal_field < 4) {
        cal_field = 4;
        cal_block();
        go(19);
      }
    } else if (is_cal_page(pg) && k == KEY_CAL_EXIT) {
      go(PAGE_MENU);
    } else if (pg == PAGE_MENU && k == KEY_CLOCK) {
      for (int i = 0; i < 5; i++)
        edit[i] = clk[i];
      edit_block();
      go(PAGE_CLOCK);
    } else if (pg >= 12 && pg <= 17 && k >= 0x000E && k <= 0x0017 && !(ignore_minute && k >= 0x0016)) {
      // field index in CLOCK_FIELDS order, from the key
      static const int FIELD[5] = {2, 0, 1, 3, 4};  // day, month, year, hour, minute by key pair
      int pair = (k - 0x000E) / 2, idx = FIELD[pair];
      int dir = (k - 0x000E) % 2 == 0 ? 1 : -1;
      int lo = idx == 1 ? 0 : (idx == 3 || idx == 4 ? 0 : 1);
      int hi = idx == 0 ? 12 : idx == 1 ? 99 : idx == 2 ? Machine::days_in_month(edit[1], edit[0]) : idx == 3 ? 23 : 59;
      edit[idx] += dir;
      if (edit[idx] > hi)
        edit[idx] = lo;
      if (edit[idx] < lo)
        edit[idx] = hi;
      if (edit[2] > Machine::days_in_month(edit[1], edit[0]))
        edit[2] = Machine::days_in_month(edit[1], edit[0]);
      edit_block();
      mirror = pg;
      write(0x1001, {(uint16_t) pg});
    } else if (pg >= 12 && pg <= 17 && k == KEY_CLOCK_SAVE) {
      for (int i = 0; i < 5 && !ignore_save; i++)
        clk[i] = edit[i];
      clock_writes++;
      go(PAGE_MENU);
    } else if (pg == PAGE_HOME && k == KEY_SETTINGS && page != PAGE_CAL_NOTICE) {
      go(steam_on ? PAGE_SETTINGS : PAGE_SETTINGS_OFF);
    } else if (pg == PAGE_HOME && k == KEY_SETTINGS) {
      // leaving the notice without OK: calendar stays off
      go(steam_on ? PAGE_SETTINGS : PAGE_SETTINGS_OFF);
    } else if (pg == PAGE_STANDBY && k == KEY_WAKE) {
      standby = false;
      page = mirror = PAGE_HOME;
      write(0x1001, {PAGE_HOME});
    }
  }

  // 10 ms of time: maybe a poll, with the relay swapping in an armed press.
  void step() {
    now += 10;
    if (silent || now < next_poll)
      return;
    if (!standby)
      status();
    uint16_t k = touch, pg = (uint16_t) mirror;
    uint16_t real = touch;
    touch = 0;
    if (armed) {
      armed = false;
      if (pg == want_page && !real) {  // a real touch wins (the relay drops the press)
        k = key;
        if (claim != NO_CLAIM)
          pg = claim;
      }
    }
    reply(real, (uint16_t) mirror);  // what the display itself said
    if (k) {
      act(k, pg);  // what the board was told
      next_poll = now + 490;
    } else {
      next_poll = now + 160;
    }
  }

  // go_silent_after: stop answering polls this many presses into the job.
  std::string run(Machine::Goal g, int target, int hint = -1, uint32_t limit_ms = 30000, int go_silent_after = -1) {
    Machine m;
    if (!m.start(g, target, now, hint))
      return m.result();
    uint32_t end = now + limit_ms;
    int presses = 0;
    while (m.busy() && now < end) {
      step();
      m.tick(vps, now, [this, &presses, go_silent_after](uint16_t k, uint16_t p, uint16_t c) {
        if (k == 0) {
          armed = false;  // cancel
          return;
        }
        armed = true;
        key = k;
        want_page = p;
        claim = c;
        if (++presses == go_silent_after)
          silent = true;
      });
    }
    silent = false;
    // Let the last press land and the board settle.
    for (int i = 0; i < 100; i++)
      step();
    return m.busy() ? "still busy" : m.result();
  }
};

static int failures = 0;

static void check(const char *name, bool ok) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", name);
  failures += !ok;
}

int main() {
  {
    Sim s;
    s.step();
    auto r = s.run(Machine::BREW, 97);
    check("brew 95 -> 97, setpoint unknown, no hint (probe down first)",
          r == "ok" && s.brew == 97 && s.page == PAGE_HOME);
    r = s.run(Machine::BREW, 93);
    check("brew 97 -> 93 (now known)", r == "ok" && s.brew == 93 && s.page == PAGE_HOME);
    r = s.run(Machine::BREW, 93);
    check("brew already at target", r == "ok" && s.brew == 93 && s.page == PAGE_HOME);
    auto before = s.log.size();
    r = s.run(Machine::BREW, 94);
    check("brew +1 when known takes open, +, back", r == "ok" && s.brew == 94 && s.log.size() - before == 3);
  }
  {
    Sim s;
    s.step();
    auto before = s.log.size();
    auto r = s.run(Machine::BREW, 97, 95);
    check("brew unknown with a hint probes toward the target", r == "ok" && s.brew == 97 && s.log.size() - before == 4);
  }
  {
    Sim s;
    s.brew = 99;
    s.step();
    auto r = s.run(Machine::BREW, 103);
    check("brew stops at the board's limit and backs out",
          r.find("limit") != std::string::npos && s.brew == 100 && s.page == PAGE_HOME);
  }
  {
    Sim s;
    s.step();
    auto r = s.run(Machine::STEAM, 126);
    check("steam 124 -> 126", r == "ok" && s.steam_set == 126 && s.page == PAGE_HOME);
  }
  {
    Sim s;
    s.steam_on = false;
    s.step();
    auto r = s.run(Machine::STEAM, 126);
    check("steam target with the boiler off fails cleanly",
          r.find("steam boiler off") != std::string::npos && s.steam_set == 124 && s.page == PAGE_HOME);
  }
  {
    Sim s;
    s.step();
    auto r = s.run(Machine::BOILER, 0);
    check("steam boiler off", r == "ok" && !s.steam_on && s.page == PAGE_HOME);
    r = s.run(Machine::BOILER, 0);
    check("steam boiler already off", r == "ok" && !s.steam_on && s.page == PAGE_HOME);
    r = s.run(Machine::BOILER, 1);
    check("steam boiler on", r == "ok" && s.steam_on && s.page == PAGE_HOME);
  }
  {
    Sim s;
    s.step();
    auto r = s.run(Machine::ECO, 1);
    check("eco on, state unknown", r == "ok" && s.eco && s.page == PAGE_HOME && s.mirror == PAGE_HOME);
    r = s.run(Machine::ECO, 0);
    check("eco off", r == "ok" && !s.eco && s.page == PAGE_HOME && s.mirror == PAGE_HOME);
    auto before = s.log.size();
    r = s.run(Machine::ECO, 0);
    check("eco already off: no presses", r == "ok" && !s.eco && s.log.size() == before);
  }
  {
    Sim s;
    s.eco = true;
    s.step();
    auto r = s.run(Machine::ECO, 1);
    check("eco unknown and already on: toggles twice, ends on", r == "ok" && s.eco && s.mirror == PAGE_HOME);
    Sim t;
    t.eco = true;  // the saved hint (off) is stale
    t.step();
    r = t.run(Machine::ECO, 0, 0);
    check("a stale eco hint isn't trusted: ends off", r == "ok" && !t.eco && t.mirror == PAGE_HOME);
  }
  {
    Sim s;
    s.step();
    auto r = s.run(Machine::POWER, 0);
    check("standby", r == "ok" && s.standby && s.page == PAGE_STANDBY);
    r = s.run(Machine::POWER, 1);
    check("wake", r == "ok" && !s.standby && s.page == PAGE_HOME);
  }
  {
    Sim s;
    s.page = s.mirror = PAGE_SHOT;
    s.step();
    auto r = s.run(Machine::BREW, 97);
    check("refuses off the home screen", r.find("home screen") != std::string::npos && s.brew == 95);
  }
  {
    Sim s;
    s.step();
    Machine m;
    m.start(Machine::BREW, 97, s.now);
    check("rejects a second job while busy", !m.start(Machine::ECO, 1, s.now) && m.result() == "busy");
    Machine m2;
    check("rejects an out-of-range target", !m2.start(Machine::BREW, 150, s.now));
    Machine m3, m4;
    check("Fahrenheit ranges: 204 F accepted, 95 rejected",
          m3.start(Machine::BREW, 204, s.now, -1, true) && !m4.start(Machine::BREW, 95, s.now, -1, true));
  }
  {
    Sim s;
    s.page = s.mirror = PAGE_SETTINGS;  // someone is on the settings page
    s.step();
    auto before = s.log.size();
    auto r = s.run(Machine::BREW, 97);
    check("brew refuses a settings page it didn't open, no presses",
          r.find("home screen") != std::string::npos && s.log.size() == before && s.page == PAGE_SETTINGS);
    r = s.run(Machine::ECO, 1);
    check("eco refuses from a user's settings page without pressing back",
          r.find("home screen") != std::string::npos && s.log.size() == before && s.page == PAGE_SETTINGS);
    r = s.run(Machine::BOILER, 0);
    check("boiler refuses a settings page it didn't open", r.find("home screen") != std::string::npos &&
                                                               s.log.size() == before && s.steam_on);
  }
  {
    Sim s;
    s.step();
    auto r = s.run(Machine::POWER, 0, -1, 30000, 1);  // display goes quiet as the press is armed
    check("a failed standby press is cancelled and never lands later",
          r.find("failed") != std::string::npos && !s.standby && s.page == PAGE_HOME);
  }

  {
    Sim s;
    s.step();
    s.silent = true;  // machine unplugged; last page seen was home
    Machine m;
    m.start(Machine::POWER, 1, s.now);
    for (int i = 0; i < 400 && m.busy(); i++) {
      s.now += 10;
      m.tick(s.vps, s.now, [](uint16_t, uint16_t, uint16_t) {});
    }
    check("no success from a stale page when the machine is silent",
          m.result().find("no reply") != std::string::npos);
  }

  {
    Sim s;
    s.step();
    Machine m;
    bool ok = m.start_clock(26, 10, 31, 20, 6, s.now);
    uint32_t end = s.now + 150000;
    while (ok && m.busy() && s.now < end) {
      s.step();
      m.tick(s.vps, s.now, [&s](uint16_t k, uint16_t p, uint16_t c) {
        if (k == 0) {
          s.armed = false;
          return;
        }
        s.armed = true;
        s.key = k;
        s.want_page = p;
        s.claim = c;
      });
    }
    for (int i = 0; i < 100; i++)
      s.step();
    check("clock 20:14 1/10/26 -> 20:06 31/10/26 (day wraps back), then home",
          m.result() == "ok" && s.clk[2] == 31 && s.clk[0] == 10 && s.clk[4] == 6 && s.clk[3] == 20 &&
              s.page == PAGE_HOME && s.clock_writes == 1);
    Machine bad;
    check("rejects an invalid date", !bad.start_clock(26, 2, 30, 10, 0, s.now));
  }

  {
    // A real touch during a job: the touch reaches the board, the job stops.
    Sim s;
    s.step();
    Machine m;
    m.start(Machine::BREW, 98, s.now);
    int presses = 0;
    for (int i = 0; i < 3000 && m.busy(); i++) {
      s.step();
      m.tick(s.vps, s.now, [&s, &presses](uint16_t k, uint16_t p, uint16_t c) {
        if (k == 0) {
          s.armed = false;
          return;
        }
        s.armed = true;
        s.key = k;
        s.want_page = p;
        s.claim = c;
        if (++presses == 2)
          s.touch = KEY_BACK;  // user taps back as the first + is armed
      });
    }
    for (int i = 0; i < 100; i++)
      s.step();
    check("a real touch stops the job and gets through", m.result() == "failed: screen was touched" &&
                                                            s.brew == 95 && s.page == PAGE_HOME);
  }
  {
    auto run_clock = [](Sim &s, Machine &m) {
      m.start_clock(26, 10, 31, 20, 6, s.now);
      for (int i = 0; i < 20000 && m.busy(); i++) {
        s.step();
        m.tick(s.vps, s.now, [&s](uint16_t k, uint16_t p, uint16_t c) {
          if (k == 0) {
            s.armed = false;
            return;
          }
          s.armed = true;
          s.key = k;
          s.want_page = p;
          s.claim = c;
        });
      }
      for (int i = 0; i < 100; i++)
        s.step();
    };
    Sim s;
    s.ignore_minute = true;
    s.step();
    Machine m;
    run_clock(s, m);
    check("a stuck clock edit backs out home without saving",
          m.result().find("didn't change") != std::string::npos && s.page == PAGE_HOME && s.clock_writes == 0);
    Sim t;
    t.ignore_save = true;
    t.clk[4] = 7;  // 20:07 1/10: same minute-ish, wrong day
    t.step();
    Machine m2;
    run_clock(t, m2);
    check("a clock that didn't take is reported", m2.result().find("didn't take") != std::string::npos);
  }

  {
    auto drive = [](Sim &s, Machine &m) {
      for (int i = 0; i < 30000 && m.busy(); i++) {
        s.step();
        m.tick(s.vps, s.now, [&s](uint16_t k, uint16_t p, uint16_t c) {
          if (k == 0) {
            s.armed = false;
            return;
          }
          s.armed = true;
          s.key = k;
          s.want_page = p;
          s.claim = c;
        });
      }
      for (int i = 0; i < 100; i++)
        s.step();
    };
    Sim s;
    s.step();
    Machine m;
    m.start(Machine::CAL_ENABLE, 1, s.now);
    drive(s, m);
    check("calendar on (through the notice), then home", m.result() == "ok" && s.cal_on && s.page == PAGE_HOME);
    Machine m2;
    m2.start(Machine::CAL_ENABLE, 0, s.now);
    drive(s, m2);
    check("calendar off", m2.result() == "ok" && !s.cal_on && s.page == PAGE_HOME);
    auto before = s.log.size();
    Machine m3;
    m3.start(Machine::CAL_READ, 0, s.now);
    drive(s, m3);
    check("read calendar visits all 7 days and returns home",
          m3.result() == "ok" && s.page == PAGE_HOME && s.log.size() - before == 1 + 6 + 1 + 2);
    int t[8] = {6, 30, -1, -1, -1, -1, -1, -1}, en[2] = {-1, -1};
    Machine m4;
    m4.start_cal_set(3, t, en, s.now);
    drive(s, m4);
    check("Wednesday time 1 on 05:01 -> 06:30", m4.result() == "ok" && s.sched[3][0] == 6 && s.sched[3][1] == 30 &&
                                                   s.sched[2][0] == 5 && s.page == PAGE_HOME);
    int t2[8] = {-1, -1, -1, -1, -1, -1, 17, 0}, en2[2] = {-1, -1};
    Machine m5;
    m5.start_cal_set(5, t2, en2, s.now);
    drive(s, m5);
    check("Friday's switched-off time 2 gets a new off time and stays off",
          m5.result() == "ok" && s.sched[5][6] == 17 && !s.sched_en[5][1] && s.page == PAGE_HOME);
    int t3[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, en3[2] = {0, -1};
    Machine m6;
    m6.start_cal_set(1, t3, en3, s.now);
    drive(s, m6);
    check("Monday time 1 switched off", m6.result() == "ok" && !s.sched_en[1][0] && s.sched_en[1][1] &&
                                            s.page == PAGE_HOME);
    int t9[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, en9[2] = {-1, 0};
    Machine m9;
    m9.start_cal_set(1, t9, en9, s.now);
    drive(s, m9);
    check("switching off Monday's last period (page 21) still finishes home",
          m9.result() == "ok" && !s.sched_en[1][0] && !s.sched_en[1][1] && s.page == PAGE_HOME);
    int t4[8] = {5, 59, -1, -1, -1, -1, -1, -1}, en4[2] = {-1, -1};
    Machine m7;
    m7.start_cal_set(2, t4, en4, s.now);
    drive(s, m7);
    check("Tuesday 05:01 -> 05:59 (58 presses) fits the budget", m7.result() == "ok" && s.sched[2][1] == 59);
    // A failed edit on a switched-off period puts the switch back.
    s.ignore_cal_updown = true;
    int t5[8] = {-1, -1, -1, -1, -1, -1, -1, 30}, en5[2] = {-1, -1};
    Machine m8;
    m8.start_cal_set(7, t5, en5, s.now);
    drive(s, m8);
    s.ignore_cal_updown = false;
    check("a failed edit restores the period switch it turned on", m8.result().find("failed") != std::string::npos &&
                                                                       !s.sched_en[7][1] && s.page == PAGE_HOME);
  }
  {
    auto drive = [](Sim &s, Machine &m) {
      for (int i = 0; i < 30000 && m.busy(); i++) {
        s.step();
        m.tick(s.vps, s.now, [&s](uint16_t k, uint16_t p, uint16_t c) {
          if (k == 0) {
            s.armed = false;
            return;
          }
          s.armed = true;
          s.key = k;
          s.want_page = p;
          s.claim = c;
        });
      }
      for (int i = 0; i < 100; i++)
        s.step();
    };
    Sim a;  // calendar really on, ESP doesn't know yet
    a.cal_on = 1;
    a.step();
    Machine m;
    m.start(Machine::CAL_ENABLE, 1, a.now);
    drive(a, m);
    check("calendar on with the state unknown and already on: ends on", m.result() == "ok" && a.cal_on &&
                                                                            a.page == PAGE_HOME);
    Sim b;  // really off, asked for off
    b.step();
    Machine m2;
    m2.start(Machine::CAL_ENABLE, 0, b.now);
    drive(b, m2);
    Sim c;  // the notice's OK gets lost: back out home, report failure
    c.ignore_notice_ok = true;
    c.step();
    Machine m3;
    m3.start(Machine::CAL_ENABLE, 1, c.now);
    drive(c, m3);
    check("a lost notice OK backs out home and fails", m3.result().find("failed") != std::string::npos &&
                                                           !c.cal_on && c.page == PAGE_HOME);
    bool confirmed = false;
    for (auto &l : b.log)
      confirmed |= l == "key " + std::to_string(KEY_CAL_NOTICE_OK) + "@" + std::to_string(PAGE_CAL_NOTICE);
    check("calendar off with the state unknown and already off: ends off, notice never confirmed",
          m2.result() == "ok" && !b.cal_on && b.page == PAGE_HOME && !confirmed);
  }

  return failures ? 1 : 0;
}
