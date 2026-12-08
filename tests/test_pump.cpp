// Host test for pump_running() (rocket_machine.h) against real captures: every
// visit to the shot page must give exactly one pump run, starting as the page
// opens and ending 1.6 to 2.0 s after the timer's last tick.
//   g++ -std=c++20 -O2 -I components/dwin_tap tests/test_pump.cpp -o /tmp/test_pump && /tmp/test_pump captures/*.log

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "dwin_framer.h"
#include "rocket_machine.h"

using namespace esphome::dwin_tap;

int main(int argc, char **argv) {
  int visits = 0, runs = 0, bad = 0, forgets = 0;
  for (int a = 1; a < argc; a++) {
    std::ifstream in(argv[a]);
    std::string line;
    VpStore store;
    bool on = false, on_page = false, forgot = false;
    int runs_this_visit = 0;
    uint32_t on_ms = 0, page_ms = 0, tick_ms = 0;
    uint16_t timer = 0;
    while (std::getline(in, line)) {
      int h, m, sec, ms;
      if (line.size() < 40 || sscanf(line.c_str() + 11, "%d:%d:%d.%d", &h, &m, &sec, &ms) != 4)
        continue;
      size_t d = line.find(" d_");
      if (d == std::string::npos)
        continue;
      size_t hex = line.rfind(' ');
      std::vector<uint8_t> f;
      for (size_t i = hex + 1; i + 1 < line.size(); i += 2)
        f.push_back((uint8_t) strtoul(line.substr(i, 2).c_str(), nullptr, 16));
      uint32_t now = ((h * 60 + m) * 60 + sec) * 1000u + ms + 1000000u;
      store.on_frame(f.data(), f.size(), now);
      // Losing the decoded state in the 5 s the page stays up after a shot must not start a run.
      if (!on && on_page && now - tick_ms > 2500 && now - tick_ms < 2600 && !forgot) {
        store.forget();
        forgot = true;
        forgets++;
        continue;
      }
      if (store.page() != PAGE_SHOT && store.page() >= 0)
        forgot = false;
      if (forgot && store.page() < 0)
        continue;
      if (store.known(VP_SHOT) && store.value(VP_SHOT) != timer) {
        timer = store.value(VP_SHOT);
        tick_ms = now;
      }
      bool page = store.page() == PAGE_SHOT;
      if (page && !on_page && !forgot) {
        visits++;
        runs_this_visit = 0;
        page_ms = now;
      }
      if (!page && on_page && runs_this_visit != 1) {
        printf("%s: %d pump runs in one visit to the shot page\n", line.substr(0, 23).c_str(), runs_this_visit);
        bad++;
      }
      on_page = page;
      bool run = pump_running(store, now);
      if (run && !on) {
        runs++;
        runs_this_visit++;
        on_ms = now;
        if (now - page_ms > 300) {
          printf("%s: pump on %u ms after the page opened\n", line.substr(0, 23).c_str(), now - page_ms);
          bad++;
        }
      }
      if (!run && on) {
        uint32_t tail = now - tick_ms;
        bool flush = timer <= 1000;  // the timer never moved
        if (!page || (!flush && (tail < 1600 || tail > 2000))) {
          printf("%s: pump off %u ms after the last tick (timer %d s, ran %u ms, page %d)\n", line.substr(0, 23).c_str(),
                 tail, timer - 1000, now - on_ms, store.page());
          bad++;
        }
      }
      on = run;
    }
  }
  printf("%d visits to the shot page, %d pump runs, %d forgets in the tail, %d problems\n", visits, runs, forgets, bad);
  return bad || !visits || visits != runs;
}
