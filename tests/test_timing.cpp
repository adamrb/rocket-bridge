// Host test for timing_math.h: builds the edge list a receiver would record
// for given bytes, bit time and gaps, and checks what uart_timing reads back.
// g++ -std=c++20 -I components/dwin_tap tests/test_timing.cpp -o /tmp/test_timing && /tmp/test_timing
#include <cmath>
#include <cstdio>
#include <vector>

#include "timing_math.h"

using namespace esphome::dwin_tap;

static int failures = 0;
static void expect(bool ok, const char *what) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  failures += !ok;
}

// Line levels over time for `bytes` at `bit` ticks per bit, with `gaps[i]`
// idle ticks before byte i (i >= 1), as low/high/low... durations.
static std::vector<uint32_t> edges(const std::vector<uint8_t> &bytes, double bit, const std::vector<double> &gaps) {
  std::vector<std::pair<double, int>> runs;  // (duration, level)
  auto add = [&runs](double d, int level) {
    if (!runs.empty() && runs.back().second == level)
      runs.back().first += d;
    else
      runs.push_back({d, level});
  };
  for (size_t i = 0; i < bytes.size(); i++) {
    if (i && i < gaps.size() + 1 && gaps[i - 1] > 0)
      add(gaps[i - 1], 1);
    add(bit, 0);
    for (int b = 0; b < 8; b++)
      add(bit, (bytes[i] >> b) & 1);
    add(bit, 1);
  }
  std::vector<uint32_t> out;
  double t = 0, done = 0;
  for (size_t i = 0; i < runs.size(); i++) {
    if (i + 1 == runs.size() && runs[i].second == 1)
      break;  // trailing idle: the receiver stops at the last edge
    t += runs[i].first;
    out.push_back((uint32_t) std::lround(t - done));
    done += out.back();
  }
  out.push_back(0);  // end marker
  return out;
}

int main() {
  const double BIT = 86.806;  // 115200 baud in 0.1 us ticks
  {
    std::vector<uint8_t> ack{0x5A, 0xA5, 0x05, 0x82, 0x4F, 0x4B, 0xA5, 0xEF};
    auto e = edges(ack, BIT, {});
    UartTiming t;
    bool ok = uart_timing(e.data(), e.size(), BIT, t);
    expect(ok && t.ok && t.n == ack.size(), "an acknowledgement decodes");
    bool same = true;
    for (size_t i = 0; i < ack.size() && i < t.n; i++)
      same &= t.bytes[i] == ack[i];
    expect(same, "bytes match");
    expect(std::abs(t.max_gap) <= 1, "back to back: no gap");
    expect(std::fabs(t.bit - BIT) < 0.2, "bit time measured");
    // 0xEF = 1110 1111: highest low bit is d4 (k = 5), so the last edge is 6
    // bits after the start edge and the stop bit ends 4 bits later.
    expect(std::abs((int) t.tail - (int) std::lround(4 * BIT)) <= 1, "tail to the end of the stop bit");
    expect(std::abs((int) t.span - (int) std::lround((7 * 10 + 6) * BIT)) <= 2, "span to the last edge");
  }
  {
    std::vector<uint8_t> reply{0x5A, 0xA5, 0x0C, 0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x28, 0xE0};
    std::vector<double> gaps(reply.size() - 1, 0);
    gaps[2] = 400;   // 40 us before byte 3
    gaps[9] = 1500;  // 150 us before byte 10
    auto e = edges(reply, BIT * 1.02, gaps);  // a sender 2 % slow
    UartTiming t;
    bool ok = uart_timing_fit(e.data(), e.size(), BIT, t);
    bool same = ok && t.n == reply.size();
    for (size_t i = 0; same && i < reply.size(); i++)
      same &= t.bytes[i] == reply[i];
    expect(same, "a key reply with gaps and a 2 % slow sender decodes");
    expect(t.max_gap_at == 10 && std::abs(t.max_gap - 1500) < 40, "longest gap found");
    expect(std::fabs(t.bit - BIT * 1.02) < 0.3, "slow sender's bit time measured");
    expect(std::abs(t.gap[1]) <= 3 && std::abs(t.gap[3] - 400) <= 6 && std::abs(t.gap[10] - 1500) <= 6,
           "per-byte gaps, with the sender's own bit time");
    // 0xE0 = 1110 0000: highest low bit is d4, so 4 bits of tail.
    expect(std::abs((int) t.tail - (int) std::lround(4 * BIT * 1.02)) <= 2, "tail with the sender's own bit time");
  }
  {
    // 0x00 bytes: one long low run per byte, edge only at the stop bit.
    std::vector<uint8_t> zeros{0x00, 0x00, 0xFF, 0x00};
    auto e = edges(zeros, BIT, {});
    UartTiming t;
    bool ok = uart_timing(e.data(), e.size(), BIT, t);
    expect(ok && t.n == 4 && t.bytes[0] == 0 && t.bytes[2] == 0xFF && t.bytes[3] == 0, "long runs decode");
  }
  {
    // The longest frame the board sends: 112 bytes.
    std::vector<uint8_t> big(112);
    for (size_t i = 0; i < big.size(); i++)
      big[i] = (uint8_t) (i * 37 + 5);
    auto e = edges(big, BIT, {});
    UartTiming t;
    bool ok = uart_timing_fit(e.data(), e.size(), BIT, t);
    bool same = ok && t.n == big.size();
    for (size_t i = 0; same && i < big.size(); i++)
      same &= t.bytes[i] == big[i];
    expect(same, "a 112-byte frame decodes");
  }
  {
    uint32_t junk[] = {300, 0};  // a glitch too short to be a byte... reads as 0xF8-ish with a stop bit
    UartTiming t;
    uart_timing(junk, 2, BIT, t);
    uint32_t brk[] = {2000, 0};  // a break: low through the stop bit
    expect(!uart_timing(brk, 2, BIT, t), "a break is not a byte");
  }
  printf(failures ? "FAILED\n" : "all ok\n");
  return failures != 0;
}
