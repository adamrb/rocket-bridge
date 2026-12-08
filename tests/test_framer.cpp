// Host test for the on-device framer.
// g++ -std=c++20 -I components/dwin_tap tests/test_framer.cpp -o /tmp/test_framer && /tmp/test_framer

#include <cstdio>
#include <vector>

#include "dwin_framer.h"
#include "standin.h"

using esphome::dwin_tap::crc16_modbus;
using esphome::dwin_tap::Framer;
using esphome::dwin_tap::Relay;
using esphome::dwin_tap::StandIn;
using esphome::dwin_tap::VpStore;

static std::vector<uint8_t> frame(std::vector<uint8_t> body) {
  uint16_t crc = crc16_modbus(body.data(), body.size());
  std::vector<uint8_t> out{0x5A, 0xA5, (uint8_t) (body.size() + 2)};
  out.insert(out.end(), body.begin(), body.end());
  out.push_back(crc & 0xFF);
  out.push_back(crc >> 8);
  return out;
}

static int failures = 0;

static void check(const char *name, std::vector<uint8_t> stream, uint32_t want_good, uint32_t want_bad) {
  Framer f;
  uint32_t good = 0, bad = 0;
  for (uint8_t b : stream)
    f.feed(b, good, bad);
  bool ok = good == want_good && bad == want_bad;
  printf("%s %s: good=%u bad=%u\n", ok ? "ok  " : "FAIL", name, good, bad);
  failures += !ok;
}

int main() {
  check("real Cinquantotto frame", {0x5A, 0xA5, 0x09, 0x82, 0x10, 0x41, 0x00, 0x01, 0x00, 0x05, 0x16, 0x54}, 1, 0);
  check("bit-flipped frame", {0x5A, 0xA5, 0x09, 0x82, 0x10, 0x41, 0x80, 0x01, 0x00, 0x05, 0x16, 0x54}, 0, 1);

  auto a = frame({0x82, 0x10, 0x41, 0x00, 0x5D});
  auto b = frame({0x82, 0x10, 0x42, 0x00, 0x7B});
  std::vector<uint8_t> junk{0x00, 0x13};
  junk.insert(junk.end(), a.begin(), a.end());
  junk.push_back(0xFF);
  junk.insert(junk.end(), b.begin(), b.end());
  check("junk between frames", junk, 2, 0);

  // Corrupt LEN claims 48 bytes; the good frames inside that span must survive.
  auto bad = frame({0x82, 0x10, 0x41, 0x00, 0x01});
  bad[2] = 0x30;
  std::vector<uint8_t> s = bad;
  for (int i = 0; i < 3; i++) {
    auto g = frame({0x82, 0x10, (uint8_t) (0x42 + i), 0x00, 0x02});
    s.insert(s.end(), g.begin(), g.end());
  }
  s.resize(s.size() + 48, 0);
  check("corrupt LEN does not swallow following frames", s, 3, 1);

  // 255-byte frames back to back: exercises the full buffer.
  std::vector<uint8_t> big_body(253, 0x11);
  big_body[0] = 0x82;
  auto big = frame(big_body);
  std::vector<uint8_t> two = big;
  two.insert(two.end(), big.begin(), big.end());
  check("max-length frames", two, 2, 0);

  // Relay: with nothing armed, output must equal input byte for byte, even
  // with junk, a bad frame and a corrupt LEN in the stream.
  {
    std::vector<uint8_t> in{0x00, 0x5A, 0x13};
    in.insert(in.end(), s.begin(), s.end());
    auto flipped = frame({0x83, 0x10, 0x00, 0x03, 0, 0, 0, 2, 0, 0});
    flipped[5] ^= 0x01;
    in.insert(in.end(), flipped.begin(), flipped.end());
    in.push_back(0x5A);  // trailing lone header byte, held until flush
    Relay r;
    std::vector<uint8_t> out;
    auto emit = [&](const uint8_t *d, size_t n) { out.insert(out.end(), d, d + n); };
    for (uint8_t b : in)
      r.feed(b, emit);
    r.flush(emit);
    bool ok = out == in;
    printf("%s relay passthrough is byte-exact\n", ok ? "ok  " : "FAIL");
    failures += !ok;
  }

  // Relay: an armed press rewrites the key word of the next matching reply
  // only, with a valid CRC, and leaves everything else alone.
  {
    auto reply = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00});
    auto other = frame({0x83, 0x20, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00});
    Relay r;
    r.arm(0x0001, 2, 1);
    std::vector<uint8_t> out;
    auto emit = [&](const uint8_t *d, size_t n) { out.insert(out.end(), d, d + n); };
    for (auto *f : {&other, &reply, &reply})
      for (uint8_t b : *f)
        r.feed(b, emit);
    auto want = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x01, 0x00, 0x02, 0x00, 0x00});
    std::vector<uint8_t> expect = other;
    expect.insert(expect.end(), want.begin(), want.end());
    expect.insert(expect.end(), reply.begin(), reply.end());
    bool ok = out == expect && r.injected == 1 && r.pending() == 0;
    printf("%s relay injects one key press with a fresh CRC\n", ok ? "ok  " : "FAIL");
    failures += !ok;
  }

  // Relay: a reply from a different page cancels the press untouched.
  {
    auto reply = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00});
    Relay r;
    r.arm(0x0001, 2, 1);
    std::vector<uint8_t> out;
    auto emit = [&](const uint8_t *d, size_t n) { out.insert(out.end(), d, d + n); };
    for (uint8_t b : reply)
      r.feed(b, emit);
    bool ok = out == reply && r.injected == 0 && r.cancelled == 1 && r.pending() == 0;
    printf("%s relay cancels a press on the wrong page\n", ok ? "ok  " : "FAIL");
    failures += !ok;
  }

  // Relay: a claimed page replaces the second word too.
  {
    auto reply = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00});
    Relay r;
    r.arm(0x000A, 2, 1, 23);
    std::vector<uint8_t> out;
    auto emit = [&](const uint8_t *d, size_t n) { out.insert(out.end(), d, d + n); };
    for (uint8_t b : reply)
      r.feed(b, emit);
    auto want = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x0A, 0x00, 0x17, 0x00, 0x00});
    bool ok = out == want && r.injected == 1;
    printf("%s relay reports a claimed page\n", ok ? "ok  " : "FAIL");
    failures += !ok;
  }

  // Relay: a real touch in the reply wins over an armed press.
  {
    auto reply = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x2F, 0x00, 0x05, 0x00, 0x00});
    Relay r;
    r.arm(0x0003, 5, 1);
    std::vector<uint8_t> out;
    auto emit = [&](const uint8_t *d, size_t n) { out.insert(out.end(), d, d + n); };
    for (uint8_t b : reply)
      r.feed(b, emit);
    bool ok = out == reply && r.injected == 0 && r.touched == 1 && r.pending() == 0;
    printf("%s relay lets a real touch through and drops the armed press\n", ok ? "ok  " : "FAIL");
    failures += !ok;
  }

  // Stand-in, against frames captured on the machine.
  {
    auto hex = [](const char *h) {
      std::vector<uint8_t> v;
      for (size_t i = 0; h[i] && h[i + 1]; i += 2) {
        unsigned b;
        sscanf(h + i, "%2x", &b);
        v.push_back(b);
      }
      return v;
    };
    VpStore vps;
    Relay r;
    StandIn st;
    uint8_t out[3 + 255], seen[3 + 255];
    size_t seen_len;
    // The board's page mirror: 1000-1002 = 0000 0002 0000, as it writes them.
    auto w = hex("5AA509821000000000020000");
    uint16_t crc = esphome::dwin_tap::crc16_modbus(&w[3], w.size() - 3);
    w[2] = w.size() - 3 + 2;
    w.push_back(crc & 0xFF);
    w.push_back(crc >> 8);
    vps.on_frame(w.data(), w.size(), 0);
    // A write gets the display's captured ack.
    size_t n = st.reply(w.data(), w.size(), vps, r, out, seen, seen_len);
    bool ok = std::vector<uint8_t>(out, out + n) == hex("5AA505824F4BA5EF");
    // The key poll gets the captured idle reply.
    auto poll = hex("5AA506831000036864");
    n = st.reply(poll.data(), poll.size(), vps, r, out, seen, seen_len);
    ok = ok && std::vector<uint8_t>(out, out + n) == hex("5AA50C83100003000000020000D8E0");
    // With a press armed for page 2, the reply carries it; `seen` doesn't.
    r.arm(0x0001, 2, 1);
    n = st.reply(poll.data(), poll.size(), vps, r, out, seen, seen_len);
    ok = ok && std::vector<uint8_t>(out, out + n) == hex("5AA50C83100003000100020000E520") &&
         std::vector<uint8_t>(seen, seen + seen_len) == hex("5AA50C83100003000000020000D8E0") && r.injected == 1;
    printf("%s stand-in matches the display's captured ack and poll replies\n", ok ? "ok  " : "FAIL");
    failures += !ok;
  }

  // Stand-in gate, with timings from the machine (2026-11-01).
  {
    using esphome::dwin_tap::StandinGate;
    const uint64_t S = 1000000;
    bool ok = true;
    // Cold start at 09:02:48.594: the board repeats page 0 every 200 ms and
    // the display first answers 0.708 s in. The stand-in must stay out.
    {
      StandinGate g;
      uint64_t t0 = 5 * 3600 * S;
      for (uint64_t t = t0; t < t0 + 10 * S; t += S / 5) {
        g.board_frame(t);
        if (t >= t0 + 708000)
          g.display_frame(t + 2000);
        ok = ok && !g.display_missing(t);
      }
    }
    // Display unplugged after a long run: missing at the board's first
    // retry (two requests unanswered), not 3 s later.
    {
      StandinGate g;
      uint64_t t = 100 * S;
      for (; t < 110 * S; t += S / 5) {
        g.board_frame(t);
        g.display_frame(t + 20);
        ok = ok && !g.display_missing(t + 150000);  // answered, and the next request not yet out
      }
      g.board_frame(t);
      ok = ok && !g.display_missing(t + 1000) && !g.display_missing(t + 199000);
      g.board_frame(t + S / 5);
      ok = ok && g.display_missing(t + S / 5 + 1000);
    }
    // Display that answered only a few times (still booting) and stops:
    // missing 3 s after its last frame.
    {
      StandinGate g;
      uint64_t t = 100 * S;
      for (; t < 102 * S; t += S / 5) {
        g.board_frame(t);
        g.display_frame(t + 2000);
      }
      uint64_t last = t - S / 5 + 2000;
      for (; t < 120 * S; t += S / 5) {
        g.board_frame(t);
        ok = ok && g.display_missing(t) == (t - last >= StandinGate::AFTER_US);
      }
      ok = ok && g.display_missing(t);
    }
    // Machine off overnight (00:14:36 to 06:00, past several 32-bit micros
    // wraps): the board is off the whole time, and the display gets its 3 s
    // again when the board comes back.
    {
      StandinGate g;
      uint64_t off = 3600 * S;
      g.board_frame(off);
      ok = ok && !g.board_on(off + 2 * S);
      for (uint64_t k = 1; k <= 5; k++)
        ok = ok && !g.board_on(off + k * 4294967296ull) && !g.display_missing(off + k * 4294967296ull);
      uint64_t on = off + 6 * 3600 * S;
      g.board_frame(on);
      ok = ok && g.board_on(on) && !g.display_missing(on + S) && !g.display_missing(on + 2 * S);
      for (uint64_t t = on; t <= on + 4 * S; t += S / 5)
        g.board_frame(t);
      ok = ok && g.display_missing(on + 4 * S);
    }
    printf("%s stand-in waits for a booting display and never wakes on a timer wrap\n", ok ? "ok  " : "FAIL");
    failures += !ok;
  }

  return failures ? 1 : 0;
}
