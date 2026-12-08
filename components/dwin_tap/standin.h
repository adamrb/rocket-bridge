#pragma once

// Display stand-in: what the display would answer to one board frame, for
// running the machine with the display unplugged. With D- routed through the
// ESP, only the ESP talks to the board, so it can answer in the display's
// place without ever colliding with a real one: as soon as the display speaks
// again its bytes are passed through instead. No ESPHome dependencies, so
// tests/test_framer.cpp can check it against captured frames.

#include <cstddef>
#include <cstdint>

#include "dwin_framer.h"
#include "rocket_machine.h"

namespace esphome::dwin_tap {

class StandIn {
 public:
  void set_header(uint8_t h0, uint8_t h1) {
    this->h0_ = h0;
    this->h1_ = h1;
  }

  // f: a complete board frame (good CRC). Writes the reply into out (at
  // least 3 + 255 bytes) and returns its length, 0 for no reply. The key
  // word of a key poll reply comes from an armed press on relay (if its page
  // matches); `seen` gets the same reply with key 0, which is what the
  // display itself would have said (for VpStore, which must not mistake our
  // press for a touch). Returns false-y length for frames that need nothing.
  size_t reply(const uint8_t *f, size_t n, const VpStore &vps, Relay &relay, uint8_t *out, uint8_t *seen,
               size_t &seen_len) {
    seen_len = 0;
    if (n < 6 || f[2] + 3u != n)
      return 0;
    const uint8_t *p = f + 3;
    size_t pl = f[2] - 2;
    if (p[0] == 0x82 && pl >= 5) {
      // A write: the display acknowledges with "OK".
      const uint8_t ok[] = {0x82, 0x4F, 0x4B};
      return this->frame_(ok, sizeof(ok), out);
    }
    if (p[0] == 0x83 && pl == 4) {
      uint16_t vp = (p[1] << 8) | p[2];
      uint8_t words = p[3];
      if (words == 0 || words > 120)
        return 0;
      uint8_t body[4 + 2 * 120];
      body[0] = 0x83;
      body[1] = p[1];
      body[2] = p[2];
      body[3] = words;
      for (uint8_t i = 0; i < words; i++) {
        uint16_t v = vps.known(vp + i) ? vps.value(vp + i) : 0;
        if (vp + i == 0x1000)
          v = 0;  // no touches: there's no screen
        if (vp + i == 0x1001 && vps.page() >= 0 && (!vps.known(0x1001) || vps.ms(0x1001) < vps.page_ms()))
          v = vps.page();  // the display's last report is newer than the board's write (or the only one)
        body[4 + 2 * i] = v >> 8;
        body[5 + 2 * i] = v & 0xFF;
      }
      size_t len = 4 + 2 * words;
      seen_len = this->frame_(body, len, seen);
      if (vp == 0x1000 && words >= 2) {
        uint16_t page = (body[6] << 8) | body[7];
        uint16_t key, claim;
        if (relay.take(page, key, claim)) {
          body[4] = key >> 8;
          body[5] = key & 0xFF;
          if (claim != 0xFFFF) {
            body[6] = claim >> 8;
            body[7] = claim & 0xFF;
          }
        }
      }
      return this->frame_(body, len, out);
    }
    return 0;
  }

 protected:
  size_t frame_(const uint8_t *body, size_t len, uint8_t *out) const {
    out[0] = this->h0_;
    out[1] = this->h1_;
    out[2] = len + 2;
    for (size_t i = 0; i < len; i++)
      out[3 + i] = body[i];
    uint16_t crc = crc16_modbus(body, len);
    out[3 + len] = crc & 0xFF;
    out[4 + len] = crc >> 8;
    return 5 + len;
  }

  uint8_t h0_{0x5A};
  uint8_t h1_{0xA5};
};

// When to answer the board in the display's place. Times are 64-bit
// microseconds (esp_timer): 32-bit micros() wraps every 71.6 min, so a
// machine that had been off for an hour could look as if it had just
// spoken, and the stand-in switched itself on overnight.
//
// The board's start-up waits for the display: it repeats a page 0 switch
// every 200 ms until something acknowledges it, then sends its settings
// once. The display takes ~0.8 s to boot. Answering before it does takes
// the settings in its place, and the display then shows its defaults
// (steam boiler off) until a setting changes. So the display gets
// AFTER_US from the moment the board starts talking, and the stand-in
// stops whenever the board goes quiet (machine off), so every start-up
// begins with the display in charge.
class StandinGate {
 public:
  static constexpr uint64_t BOARD_GONE_US = 2000000;  // longest gap seen while on: 0.47 s
  static constexpr uint64_t AFTER_US = 3000000;
  // A display that has been answering (STEADY frames since the board started)
  // and then leaves two requests in a row unanswered was unplugged: no need
  // to wait AFTER_US, during which the board would give up on it (five
  // retries of one frame, five of the next, then its start-up loop). GONE_US
  // keeps a request that is only just out from counting.
  static constexpr uint32_t STEADY = 20;
  static constexpr uint64_t GONE_US = 150000;

  // A good frame from the board.
  void board_frame(uint64_t now_us) {
    if (!this->board_on(now_us)) {
      this->board_since_us_ = now_us;
      this->display_run_ = 0;
    }
    if (this->unanswered_ < 255)
      this->unanswered_++;
    this->board_last_us_ = now_us;
    this->board_seen_ = true;
  }
  // A good frame from the display.
  void display_frame(uint64_t now_us) {
    this->display_last_us_ = now_us;
    this->display_seen_ = true;
    this->unanswered_ = 0;
    if (this->display_run_ < UINT32_MAX)
      this->display_run_++;
  }
  // The display has just been given the line (it was there, but ignored):
  // it starts with the full AFTER_US, like one at start-up.
  void display_back(uint64_t now_us) {
    this->display_last_us_ = now_us;
    this->display_seen_ = true;
    this->unanswered_ = 0;
    this->display_run_ = 0;
  }
  bool board_on(uint64_t now_us) const {
    return this->board_seen_ && now_us - this->board_last_us_ < BOARD_GONE_US;
  }
  // The board is talking and nothing has come from the display for
  // AFTER_US, counted from when the board started (or the display's last
  // frame, if that's later).
  bool display_missing(uint64_t now_us) const {
    if (!this->board_on(now_us))
      return false;
    if (this->display_run_ >= STEADY && this->unanswered_ >= 2 && now_us >= this->display_last_us_ &&
        now_us - this->display_last_us_ >= GONE_US)
      return true;
    uint64_t since = this->board_since_us_;
    if (this->display_seen_ && this->display_last_us_ > since)
      since = this->display_last_us_;
    return now_us >= since && now_us - since >= AFTER_US;
  }

 protected:
  bool board_seen_{false};
  bool display_seen_{false};
  uint64_t board_since_us_{0};
  uint64_t board_last_us_{0};
  uint64_t display_last_us_{0};
  uint32_t display_run_{0};  // display frames since the board started talking
  uint8_t unanswered_{0};    // board frames since the display's last one
};

}  // namespace esphome::dwin_tap
