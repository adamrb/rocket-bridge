#pragma once

// The link: everything that has to happen on time between the board and the
// display. It passes the display's bytes on to the board (swapping in an armed
// key press), and answers the board itself when no display is connected.
//
// On the device this runs in its own high-priority task (see dwin_tap.cpp), so
// Wi-Fi, Bluetooth, logging and Home Assistant traffic in the main loop can't
// delay a reply. The main loop only watches: it gets every byte and every
// state change as a LinkEvent and keeps its own decoded copy for the entities
// and the job logic.
//
// No ESPHome dependencies, so tests/test_link.cpp can run it on the host
// against recorded traffic.

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "dwin_framer.h"
#include "rocket_machine.h"
#include "standin.h"

namespace esphome::dwin_tap {

static constexpr size_t LINK_DATA_MAX = 3 + 255;  // one full DGUS frame

struct LinkEvent {
  enum Kind : uint8_t {
    BOARD_BYTES,    // bytes read from the board's line
    DISPLAY_BYTES,  // bytes read from the display's line, as the display sent them. note 1: of a display
                    // that is being ignored (Note::DISPLAY_UNSET), for the record only, not to be decoded
    SEEN,           // a frame the stand-in answered with, minus any key press: what a display would have said
    NOTE,           // a state change, see Note
  };
  enum Note : uint8_t {
    STANDIN_ON,               // display silent while the board polls: the link answers in its place
    STANDIN_OFF,              // handed back to the display
    STANDIN_OFF_BOARD_QUIET,  // machine switched off
    HANDOVER,                 // the display is talking again; handing back at the board's next request
    HANDOVER_LOST,            // it went quiet again: answering in its place again
    INJECT_SENT,              // an armed key press went out
    INJECT_CANCELLED,         // dropped: the display was on another page
    INJECT_EXPIRED,           // dropped: no poll from the expected page in time
    BOARD_REPEAT,             // the board sent the same frame REPEAT_NOTE times running: it missed a reply
    BOARD_STUCK,              // ... STUCK_REPEATS times: it hears nothing we send
    BOARD_UNSTUCK,            // it moved on to another frame
    FORCE_ENDED,              // forced stand-in test over: a key was pressed on the display
    DISPLAY_UNSET,            // a display was plugged in with the machine on: it stays ignored, the link answers
    DISPLAY_SET,              // ... and now reports a real page: it can have the line back
    REINIT_WAIT,              // ... not answering the board, so that it starts the display over
    REINIT_DONE,              // the board began its start-up sequence: the display has the line
    REINIT_FAILED,            // it didn't in REINIT_MAX_US: answering in the display's place again
  };
  Kind kind;
  uint8_t note;
  uint16_t len;
  uint32_t ms;
  uint8_t data[LINK_DATA_MAX];
};

// What the link needs from whatever hosts it.
class LinkPort {
 public:
  virtual ~LinkPort() = default;
  // Monotonic microseconds, 64-bit so it can't wrap.
  virtual uint64_t now_us() = 0;
  // Bytes for the board (the display line's transmit side).
  virtual void to_board(const uint8_t *data, size_t n) = 0;
  // The link is about to answer this request itself (the stand-in). False:
  // too late for the board to take it, don't. The board asks again 200 ms
  // later, which never hurts it; an answer at the wrong moment can. May wait
  // (a host test mode that places the answer at a chosen moment).
  virtual bool reply_now(const uint8_t *request, size_t n) { return true; }
  // Something for the observer. Must not block.
  virtual void event(LinkEvent::Kind kind, uint8_t note, const uint8_t *data, size_t n, uint32_t ms) = 0;
};

class Link {
 public:
  enum class Standin : uint8_t { OFF, ON, HANDOVER };

  // A frame's bytes arrive back to back (15 bytes = 1.3 ms at 115200), so a
  // partial frame still held after this long is junk and goes out as is.
  static constexpr uint64_t RELAY_STALL_US = 5000;
  // An armed press lands on the next poll (~160 ms, or ~490 ms after another
  // key). One that hasn't landed after this long is stale: drop it.
  static constexpr uint32_t PRESS_EXPIRY_MS = 1500;
  // A display that sent a little during a handover and then went quiet this
  // long isn't back.
  static constexpr uint64_t HANDOVER_QUIET_US = 500000;
  // A board that gets no reply sends the same frame again every 200 ms, five
  // times, then moves on (seen at every start-up while the display is still
  // booting, and with the display unplugged). In normal traffic a frame comes
  // at most twice running (two key polls between status writes), so three is
  // a missed reply. Ten (2 s) is a board that hears nothing at all: on
  // 2026-12-02 it went on like that for 15 hours, repeating its start-up
  // frame, until the machine was power cycled.
  // A board that gets no reply gives up after ten sends (2 s) and starts the
  // display over, as at power-on: it repeats a write to START_VP until that
  // is acknowledged, then sends its settings, page 0 and the page it is on.
  // The machine carries on as it was (2026-12-06 19:16: display unplugged,
  // start-up sequence 3 s later, back on page 2 after 3 more). That is the
  // only way to set up a display plugged in with the machine on, so when
  // one turns up the link stays silent until the board gets there.
  static constexpr uint16_t START_VP = 0x1041;
  static constexpr uint64_t REINIT_MAX_US = 6000000;
  static constexpr uint16_t REPEAT_NOTE = 3;
  static constexpr uint16_t STUCK_REPEATS = 10;

  void set_header(uint8_t h0, uint8_t h1) {
    this->h0_ = h0;
    this->h1_ = h1;
    this->board_framer_.set_header(h0, h1);
    this->display_framer_.set_header(h0, h1);
    this->handover_framer_.set_header(h0, h1);
    this->relayer_.set_header(h0, h1);
    this->stand_in_.set_header(h0, h1);
  }
  void set_key_vp(uint16_t vp) {
    this->relayer_.set_key_vp(vp);
    this->key_vp_ = vp;
  }
  // False: there is no board line, so the link only relays (no stand-in).
  void set_has_board(bool has) { this->has_board_ = has; }

  // ---- bytes in ----------------------------------------------------------
  // answered: the frame that ends with the last of these bytes has already
  // been answered (by the host's receive interrupt, with the reply
  // peek_poll_reply() gave it, or the "OK" for a write).
  // pressed: that answer carried the armed key press peek_poll_reply() put in it.
  void board_bytes(LinkPort &port, const uint8_t *d, size_t n, uint32_t now_ms, bool answered = false,
                   bool pressed = false) {
    port.event(LinkEvent::BOARD_BYTES, 0, d, n, now_ms);
    uint32_t good = 0, bad = 0;
    for (size_t i = 0; i < n; i++) {
      // Only the frame that ends on the last byte: an earlier frame in the
      // same lot was not answered.
      this->fast_answered_ = answered && i + 1 == n;
      this->fast_pressed_ = pressed && i + 1 == n;
      this->board_framer_.feed(d[i], good, bad, [this, &port, now_ms](const uint8_t *f, size_t len) {
        this->on_board_frame_(port, f, len, now_ms);
      });
    }
    this->fast_answered_ = false;
    this->fast_pressed_ = false;
  }
  // Bytes of the board's line were lost: whatever part of a frame is held
  // does not belong to what comes next.
  void board_lost() { this->board_framer_.clear(); }

  // What the stand-in answers to the board's next key poll, for a host that
  // sends it from its receive interrupt. 0: answer through the link instead
  // (no stand-in right now). pressed: the reply carries the armed key press;
  // the host says so in board_bytes() if it sent it, and must not send the
  // same reply twice.
  size_t peek_poll_reply(uint8_t *out, bool &pressed, uint8_t words = 3) {
    pressed = false;
    if (this->standin_ != Standin::ON || this->wired_ || this->reinit_)
      return 0;
    const uint8_t body[] = {0x83, (uint8_t) (this->key_vp_ >> 8), (uint8_t) (this->key_vp_ & 0xFF), words};
    uint8_t poll[9], seen[LINK_DATA_MAX];
    poll[0] = this->h0_;
    poll[1] = this->h1_;
    poll[2] = sizeof(body) + 2;
    memcpy(poll + 3, body, sizeof(body));
    uint16_t crc = crc16_modbus(body, sizeof(body));
    poll[7] = crc & 0xFF;
    poll[8] = crc >> 8;
    size_t seen_len;
    if (!this->relayer_.pending())
      return this->stand_in_.reply(poll, sizeof(poll), this->vps_, this->no_press_, out, seen, seen_len);
    Relay press = this->relayer_;  // a copy: reply() spends the press
    uint8_t before = press.pending();
    size_t len = this->stand_in_.reply(poll, sizeof(poll), this->vps_, press, out, seen, seen_len);
    pressed = before != 0 && press.injected != this->relayer_.injected;
    // A press for another page would be cancelled by this poll: leave that
    // (and its note) to the link.
    if (before != 0 && !pressed)
      return 0;
    return len;
  }
  // The stand-in is the one answering the board (so a host may answer for it).
  bool standin_answers() const { return this->standin_ == Standin::ON && !this->wired_ && !this->reinit_; }

  void display_bytes(LinkPort &port, const uint8_t *d, size_t n, uint32_t now_ms) {
    if (this->force_standin_ && this->standin_ == Standin::ON) {
      // Someone is at the machine: a key on the display ends the test, so the
      // screen is never dead for longer than one touch.
      bool key = false;
      uint32_t g = 0, b = 0;
      for (size_t k = 0; k < n; k++)
        this->handover_framer_.feed(d[k], g, b, [this, &key](const uint8_t *f, size_t len) {
          if (len >= 9 && f[3] == 0x83 && ((f[4] << 8) | f[5]) == this->key_vp_ && (f[7] | f[8]) != 0)
            key = true;
        });
      if (!key) {
        port.event(LinkEvent::DISPLAY_BYTES, this->display_unset_, d, n, now_ms);
        return;
      }
      this->force_standin_ = false;
      this->handover_framer_.clear();
      port.event(LinkEvent::NOTE, LinkEvent::FORCE_ENDED, nullptr, 0, now_ms);
      if (this->display_unset_) {
        port.event(LinkEvent::DISPLAY_BYTES, 1, d, n, now_ms);
        return;
      }
    } else if (this->display_unset_ && this->standin_ == Standin::ON) {
      // Ignored, as if it were unplugged, until it reports a real page (the
      // board set it up again) or the machine is switched off.
      bool set = false;
      uint32_t g = 0, b = 0;
      for (size_t k = 0; k < n; k++)
        this->handover_framer_.feed(d[k], g, b, [this, &set](const uint8_t *f, size_t len) {
          // Not while waiting for the board to start it over: that wait ends
          // with the board's frame and nothing else.
          if (this->is_poll_reply_(f, len) && ((f[9] << 8) | f[10]) != 0 && !this->reinit_)
            set = true;
        });
      port.event(LinkEvent::DISPLAY_BYTES, 1, d, n, now_ms);
      if (set) {
        // From its next frame on: this one came in pieces, most of them
        // already dropped.
        this->display_unset_ = false;
        this->handover_framer_.clear();
        this->display_framer_.clear();
        port.event(LinkEvent::NOTE, LinkEvent::DISPLAY_SET, nullptr, 0, now_ms);
      }
      return;
    } else if ((this->standin_ != Standin::OFF && !this->reinit_handover_) || this->check_poll_) {
      // A display coming back. One plugged into a running machine was never
      // set up by the board: it sits on its start-up screen and answers every
      // key poll with page 0, and jobs that go by the page can't run (seen
      // 2026-12-06). Its first key poll reply tells: page 0 while the board
      // is on another page. Checked on a copy of the framer, before anything
      // of this frame's end is passed on or decoded.
      Framer probe = this->display_framer_;
      bool poll = false, unset = false;
      uint32_t g = 0, b = 0;
      for (size_t k = 0; k < n; k++)
        probe.feed(d[k], g, b, [this, &poll, &unset](const uint8_t *f, size_t len) {
          if (!this->is_poll_reply_(f, len) || poll)
            return;
          poll = true;
          unset = ((f[9] << 8) | f[10]) == 0 && this->board_page_() > 0;
        });
      if (unset) {
        this->display_unset_ = true;
        this->check_poll_ = false;
        this->standin_ = Standin::ON;
        this->relayer_.clear();
        this->display_framer_.clear();
        this->handover_framer_.clear();
        this->hold_start_us_ = 0;
        port.event(LinkEvent::NOTE, LinkEvent::DISPLAY_UNSET, nullptr, 0, now_ms);
        port.event(LinkEvent::DISPLAY_BYTES, 1, d, n, now_ms);
        if (this->reinit_enabled_) {
          this->reinit_ = true;
          this->reinit_handover_ = false;
          this->reinit_since_us_ = port.now_us();
          port.event(LinkEvent::NOTE, LinkEvent::REINIT_WAIT, nullptr, 0, now_ms);
        }
        return;
      }
      if (poll && this->standin_ == Standin::OFF)
        this->check_poll_ = false;
    }
    port.event(LinkEvent::DISPLAY_BYTES, 0, d, n, now_ms);
    this->display_last_us_ = port.now_us();
    if (this->standin_ == Standin::ON) {
      this->standin_ = Standin::HANDOVER;
      this->handover_ready_ = false;
      this->handover_framer_.clear();
      this->relayer_.clear();
      port.event(LinkEvent::NOTE, LinkEvent::HANDOVER, nullptr, 0, now_ms);
    }
    size_t i = 0;
    if (this->standin_ == Standin::HANDOVER) {
      // Until the handover point the display is answering requests the
      // stand-in already answered. Its bytes are framed but not sent; once the
      // board has asked again and the framer is between frames, the rest goes
      // out normally.
      uint32_t g = 0, b = 0;
      for (; i < n && this->standin_ == Standin::HANDOVER; i++) {
        // Already between frames with the board's new request in: this byte
        // starts the display's answer to it.
        if (this->handover_ready_ && this->handover_framer_.held() == 0) {
          this->standin_ = Standin::OFF;
          // After a restart by the board, page 0 is the display's own word.
          this->check_poll_ = !this->reinit_handover_;
          this->reinit_handover_ = false;
          port.event(LinkEvent::NOTE, LinkEvent::STANDIN_OFF, nullptr, 0, now_ms);
          break;
        }
        this->handover_framer_.feed(d[i], g, b);
        if (this->handover_ready_ && this->handover_framer_.held() == 0) {
          this->standin_ = Standin::OFF;
          // After a restart by the board, page 0 is the display's own word.
          this->check_poll_ = !this->reinit_handover_;
          this->reinit_handover_ = false;
          port.event(LinkEvent::NOTE, LinkEvent::STANDIN_OFF, nullptr, 0, now_ms);
        }
      }
    }
    if (i < n) {
      if (this->wired_)
        this->reply_last_us_ = port.now_us();  // it went by wire
      else
        this->relay_(port, d + i, n - i);
    }
    uint32_t good = 0, bad = 0;
    for (size_t k = 0; k < n; k++)
      this->display_framer_.feed(d[k], good, bad, [this, &port, now_ms](const uint8_t *f, size_t len) {
        this->vps_.on_frame(f, len, now_ms);
        this->gate_.display_frame(port.now_us());
      });
  }

  // Call often (every pass of the task): timeouts and the stand-in switch.
  void tick(LinkPort &port, uint32_t now_ms) {
    uint64_t now = port.now_us();
    // Before anything that calls to_board(): a host may let go of its lock
    // while it sends, and a press armed in that moment is newer than now_ms.
    // The signed difference keeps such a press from looking ancient.
    if (this->relayer_.pending() && (int32_t) (now_ms - this->armed_ms_) > (int32_t) PRESS_EXPIRY_MS) {
      this->relayer_.disarm();
      port.event(LinkEvent::NOTE, LinkEvent::INJECT_EXPIRED, nullptr, 0, now_ms);
    }
    if (this->relayer_.held() && now - this->display_last_us_ > RELAY_STALL_US) {
      if (this->standin_ == Standin::OFF)
        this->relayer_.flush([this, &port](const uint8_t *d, size_t len) { this->send_(port, d, len); });
      else
        this->relayer_.clear();  // stale display bytes the stand-in already answered
      this->hold_start_us_ = 0;
    }
    this->report_(port, now_ms);
    this->update_standin_(port, now, now_ms);
  }

  // ---- commands (from the main loop, under the host's lock) ----------------
  // See Relay::arm.
  void arm(uint16_t key, uint16_t page, uint8_t count, uint16_t claim, uint32_t now_ms) {
    this->relayer_.arm(key, page, count, claim);
    this->armed_ms_ = now_ms;
  }
  void disarm() { this->relayer_.disarm(); }
  uint8_t pending() const { return this->relayer_.pending(); }
  Standin standin() const { return this->standin_; }
  // Display bytes read but not yet passed on, or part of a frame still
  // coming in: the display line is not between frames.
  // A part that has waited RELAY_STALL_US for the rest is junk (a display
  // unplugged mid-reply), not a frame in progress.
  bool display_mid_frame(LinkPort &port) const {
    return (this->relayer_.held() != 0 || this->display_framer_.held() != 0) &&
           port.now_us() - this->display_last_us_ <= RELAY_STALL_US;
  }
  // Part of a frame read on that line, the rest still to come.
  bool board_mid_frame() const { return this->board_framer_.held() != 0; }
  bool display_framer_mid_frame() const {
    // A display that is being ignored is framed by the other framer.
    if (this->standin_ == Standin::ON && (this->display_unset_ || this->force_standin_))
      return this->handover_framer_.held() != 0;
    return this->display_framer_.held() != 0;
  }
  // Times the board's current frame has come running (see REPEAT_NOTE).
  uint16_t repeat() const { return this->repeat_; }
  // Microseconds since the board's last complete frame was read.
  uint64_t board_age_us(LinkPort &port) const {
    return this->board_last_us_ ? port.now_us() - this->board_last_us_ : UINT64_MAX;
  }
  // Wire mode (the host carries the display's bytes to the board itself, as
  // they come): the relay is left out, so nothing is sent twice and an armed
  // press waits until the host gives the line back.
  void set_wired(bool wired) { this->wired_ = wired; }
  // Test: answer in the display's place even though it is there. Its bytes
  // are ignored, as if it were unplugged.
  void set_force_standin(bool on) { this->force_standin_ = on; }
  bool force_standin() const { return this->force_standin_; }
  // A display is connected but ignored: it was plugged in with the machine on.
  bool display_unset() const { return this->display_unset_; }
  // Whether to make the board start such a display over (see START_VP), or
  // only keep answering in its place.
  void set_reinit(bool on) {
    this->reinit_enabled_ = on;
    if (!on)
      this->reinit_ = false;  // a wait in progress ends: answering for the display again
  }
  bool reinit_waiting() const { return this->reinit_; }
  // Stand-in answers held back because they would have come too late, since
  // the last call.
  uint32_t take_late() {
    uint32_t n = this->late_;
    this->late_ = 0;
    return n;
  }
  // The board is repeating one frame and has been for STUCK_REPEATS sends.
  bool board_stuck() const { return this->stuck_; }
  // The link's state at a board note (BOARD_REPEAT and so on), taken as the
  // repeated frame arrives and before it is answered: reply_age is the age of
  // the answer to the frame before it.
  struct Diag {
    uint16_t repeat;       // times the board's current frame has come running
    uint8_t frame[8];      // its first bytes
    uint8_t frame_len;
    uint8_t standin;
    uint8_t pending;       // armed key presses not yet sent
    uint16_t held;         // display bytes waiting in the relay
    uint32_t reply_age_us;  // since the last bytes went to the board
    uint32_t display_age_us;  // since the display last sent anything
    uint32_t board_gap_us;  // between the board's last two frames
  };
  Diag diag(LinkPort &port) const {
    Diag d{};
    uint64_t now = port.now_us();
    auto age = [now](uint64_t t) -> uint32_t {
      if (!t)
        return UINT32_MAX;
      uint64_t a = now - t;
      return a > UINT32_MAX ? UINT32_MAX : (uint32_t) a;
    };
    d.repeat = this->repeat_;
    d.frame_len = this->last_board_len_ < sizeof(d.frame) ? this->last_board_len_ : sizeof(d.frame);
    for (uint8_t i = 0; i < d.frame_len; i++)
      d.frame[i] = this->last_board_[i];
    d.standin = (uint8_t) this->standin_;
    d.pending = this->relayer_.pending();
    d.held = this->relayer_.held();
    d.reply_age_us = age(this->reply_last_us_);
    d.display_age_us = age(this->display_last_us_);
    d.board_gap_us = this->board_gap_us_;
    return d;
  }

  // Relay latency since the last take_stats(): frames passed on, and the
  // longest time one was held between reading its first byte and sending it.
  void take_stats(uint32_t &frames_out, uint32_t &max_hold_us) {
    frames_out = this->frames_out_;
    max_hold_us = this->max_hold_us_;
    this->frames_out_ = 0;
    this->max_hold_us_ = 0;
  }
  // Since the last call: the longest run of one board frame, and the board
  // frames that came with no bytes sent to the board since the frame before.
  void take_board_stats(uint32_t &max_repeat, uint32_t &unanswered) {
    max_repeat = this->max_repeat_;
    unanswered = this->unanswered_;
    this->max_repeat_ = this->repeat_;
    this->unanswered_ = 0;
  }

 protected:
  // The page the board is on, as the stand-in would report it: the display's
  // last report, or what the board wrote to the page VP since.
  int board_page_() const {
    if (this->vps_.known(0x1001) && (this->vps_.page() < 0 || this->vps_.ms(0x1001) >= this->vps_.page_ms()))
      return this->vps_.value(0x1001);
    return this->vps_.page();
  }
  // The display's reply to the key poll, with at least the key and the page.
  bool is_poll_reply_(const uint8_t *f, size_t len) const {
    return len >= 13 && f[3] == 0x83 && ((f[4] << 8) | f[5]) == this->key_vp_ && f[6] >= 2;
  }

  void relay_(LinkPort &port, const uint8_t *d, size_t n) {
    auto emit = [this, &port](const uint8_t *out, size_t len) {
      this->send_(port, out, len);
      if (this->hold_start_us_) {
        uint64_t held = port.now_us() - this->hold_start_us_;
        if (held > this->max_hold_us_)
          this->max_hold_us_ = held > UINT32_MAX ? UINT32_MAX : (uint32_t) held;
        this->hold_start_us_ = 0;
        this->frames_out_++;
      }
    };
    for (size_t i = 0; i < n; i++) {
      bool was_empty = this->relayer_.held() == 0;
      this->relayer_.feed(d[i], emit);
      if (was_empty && this->relayer_.held() > 0 && !this->hold_start_us_)
        this->hold_start_us_ = port.now_us();
    }
  }

  // Everything for the board goes through here.
  void send_(LinkPort &port, const uint8_t *d, size_t n) {
    port.to_board(d, n);
    // After the send: a host may hold a reply back (the delay test), and this
    // is when it went out.
    this->reply_last_us_ = port.now_us();
  }

  // A board note carries the state at that moment (a Diag) as its data: by
  // the time the observer reads the note, the link has moved on.
  void note_board_(LinkPort &port, LinkEvent::Note note, uint32_t now_ms) {
    Diag d = this->diag(port);
    port.event(LinkEvent::NOTE, note, reinterpret_cast<const uint8_t *>(&d), sizeof(d), now_ms);
  }

  void watch_board_(LinkPort &port, const uint8_t *f, size_t n, uint32_t now_ms) {
    uint64_t now = port.now_us();
    if (this->board_last_us_) {
      uint64_t gap = now - this->board_last_us_;
      this->board_gap_us_ = gap > UINT32_MAX ? UINT32_MAX : (uint32_t) gap;
      // Nothing went to the board between its last frame and this one.
      if (this->reply_last_us_ < this->board_last_us_)
        this->unanswered_++;
    }
    this->board_last_us_ = now;
    bool same = n == this->last_board_len_ && n <= LINK_DATA_MAX && memcmp(f, this->last_board_, n) == 0;
    if (same) {
      if (this->repeat_ < UINT16_MAX)
        this->repeat_++;
    } else {
      this->repeat_ = 1;
      this->last_board_len_ = n <= LINK_DATA_MAX ? n : 0;
      memcpy(this->last_board_, f, this->last_board_len_);
      if (this->stuck_) {
        this->stuck_ = false;
        this->note_board_(port, LinkEvent::BOARD_UNSTUCK, now_ms);
      }
    }
    if (this->repeat_ > this->max_repeat_)
      this->max_repeat_ = this->repeat_;
    if (this->repeat_ == REPEAT_NOTE)
      this->note_board_(port, LinkEvent::BOARD_REPEAT, now_ms);
    // Not while the link is silent on purpose: ten sends is what it waits for.
    if (this->repeat_ == STUCK_REPEATS && !this->reinit_) {
      this->stuck_ = true;
      this->note_board_(port, LinkEvent::BOARD_STUCK, now_ms);
    }
  }

  void on_board_frame_(LinkPort &port, const uint8_t *f, size_t n, uint32_t now_ms) {
    this->watch_board_(port, f, n, now_ms);
    this->vps_.on_frame(f, n, now_ms);
    this->gate_.board_frame(port.now_us());
    if (this->standin_ == Standin::HANDOVER) {
      // A new board request: the display answers this one, from the next
      // display frame boundary on. If its reply was cut short by the switch,
      // the board just asks again.
      this->handover_ready_ = true;
      return;
    }
    if (this->standin_ != Standin::ON)
      return;
    if (this->reinit_) {
      // Silent until the board starts the display over. From that frame on
      // the display answers: its acknowledgement of this very frame, or of
      // the next repeat 200 ms on.
      bool pressed = this->fast_answered_ && this->fast_pressed_;
      this->fast_answered_ = false;
      this->fast_pressed_ = false;
      if (pressed) {
        // The host's interrupt answered this one, with the armed press, just
        // before the wait began: the press is spent.
        uint8_t out[LINK_DATA_MAX], seen[LINK_DATA_MAX];
        size_t seen_len;
        this->stand_in_.reply(f, n, this->vps_, this->relayer_, out, seen, seen_len);
        this->report_(port, now_ms);
      }
      if (n >= 8 && f[3] == 0x82 && ((f[4] << 8) | f[5]) == START_VP) {
        // As a handover: whatever the display sent before this frame (its
        // page 0 replies, possibly still unread) is dropped, and it answers
        // from the board's next send on.
        this->reinit_ = false;
        this->display_unset_ = false;
        this->check_poll_ = false;
        this->standin_ = Standin::HANDOVER;
        this->reinit_handover_ = true;
        this->handover_ready_ = false;
        this->display_last_us_ = port.now_us();
        this->relayer_.clear();
        this->display_framer_.clear();
        this->handover_framer_.clear();
        this->gate_.display_back(port.now_us());
        port.event(LinkEvent::NOTE, LinkEvent::REINIT_DONE, nullptr, 0, now_ms);
      }
      return;
    }
    // The host hasn't given the line back yet: an answer now would go
    // nowhere, and would spend an armed press. The board asks again.
    if (this->wired_)
      return;
    // Already answered by the host: only the bookkeeping is left. No press
    // went out with it (the host answers itself only when none is armed, and
    // one armed since then waits for the next poll).
    bool fast = this->fast_answered_, pressed = this->fast_pressed_;
    this->fast_answered_ = false;
    this->fast_pressed_ = false;
    if (!fast && !port.reply_now(f, n)) {
      this->late_++;
      return;
    }
    uint8_t out[LINK_DATA_MAX], seen[LINK_DATA_MAX];
    size_t seen_len;
    size_t len =
        this->stand_in_.reply(f, n, this->vps_, fast && !pressed ? this->no_press_ : this->relayer_, out, seen, seen_len);
    if (len && fast)
      this->reply_last_us_ = port.now_us();
    else if (len)
      this->send_(port, out, len);
    // What the display would have said, so the page and the job logic carry
    // on exactly as with a real display.
    if (seen_len) {
      this->vps_.on_frame(seen, seen_len, now_ms);
      port.event(LinkEvent::SEEN, 0, seen, seen_len, now_ms);
    }
    this->report_(port, now_ms);
  }

  void report_(LinkPort &port, uint32_t now_ms) {
    if (this->relayer_.injected != this->seen_injected_) {
      this->seen_injected_ = this->relayer_.injected;
      port.event(LinkEvent::NOTE, LinkEvent::INJECT_SENT, nullptr, 0, now_ms);
    }
    if (this->relayer_.cancelled != this->seen_cancelled_) {
      this->seen_cancelled_ = this->relayer_.cancelled;
      port.event(LinkEvent::NOTE, LinkEvent::INJECT_CANCELLED, nullptr, 0, now_ms);
    }
  }

  void update_standin_(LinkPort &port, uint64_t now, uint32_t now_ms) {
    if (!this->has_board_)
      return;
    if (!this->gate_.board_on(now)) {
      // Machine off: the board sets the display up at the next start.
      this->display_unset_ = false;
      this->check_poll_ = false;
      this->reinit_ = false;
      this->reinit_handover_ = false;
    }
    if (this->reinit_ && now - this->reinit_since_us_ > REINIT_MAX_US) {
      // The board never started over: back to answering for the display.
      this->reinit_ = false;
      // The repeats during the wait were wanted: the stuck count starts over.
      this->repeat_ = 0;
      this->last_board_len_ = 0;
      port.event(LinkEvent::NOTE, LinkEvent::REINIT_FAILED, nullptr, 0, now_ms);
    }
    if (this->repeat_ && !this->gate_.board_on(now)) {
      // Machine off: whatever it was repeating is over.
      if (this->stuck_) {
        this->stuck_ = false;
        this->note_board_(port, LinkEvent::BOARD_UNSTUCK, now_ms);
      }
      this->repeat_ = 0;
      this->last_board_len_ = 0;
      this->board_last_us_ = 0;
    }
    if (this->standin_ != Standin::OFF && !this->gate_.board_on(now)) {
      // Machine off: the next start-up belongs to the display (StandinGate).
      this->standin_ = Standin::OFF;
      this->relayer_.clear();
      port.event(LinkEvent::NOTE, LinkEvent::STANDIN_OFF_BOARD_QUIET, nullptr, 0, now_ms);
      return;
    }
    if (this->standin_ == Standin::ON)
      return;
    if (this->force_standin_ && this->gate_.board_on(now)) {
      this->standin_ = Standin::ON;
      this->relayer_.clear();
      port.event(LinkEvent::NOTE, LinkEvent::STANDIN_ON, nullptr, 0, now_ms);
      return;
    }
    if (this->standin_ == Standin::HANDOVER) {
      // A display that sent a little and went quiet again isn't back: keep
      // answering in its place rather than leave the board unanswered.
      if (now - this->display_last_us_ > HANDOVER_QUIET_US) {
        this->standin_ = Standin::ON;
        this->reinit_handover_ = false;
        this->relayer_.clear();
        port.event(LinkEvent::NOTE, LinkEvent::HANDOVER_LOST, nullptr, 0, now_ms);
      }
      return;
    }
    if (this->gate_.display_missing(now)) {
      this->standin_ = Standin::ON;
      port.event(LinkEvent::NOTE, LinkEvent::STANDIN_ON, nullptr, 0, now_ms);
    }
  }

  Framer board_framer_, display_framer_;
  // Frames the display's bytes during a handover without touching the relay
  // (which would spend an armed press on a reply that's being dropped).
  Framer handover_framer_;
  Relay relayer_;
  StandIn stand_in_;
  StandinGate gate_;
  // The link's own decoded copy: the stand-in answers from it.
  VpStore vps_;
  Standin standin_{Standin::OFF};
  bool has_board_{true};
  bool wired_{false};
  bool force_standin_{false};
  bool display_unset_{false};  // connected but not set up by the board: ignored
  bool check_poll_{false};     // just handed back: its first key poll reply is still to be looked at
  bool reinit_enabled_{true};
  bool reinit_{false};         // silent, waiting for the board to start the display over
  bool reinit_handover_{false};  // the handover in progress follows such a restart
  uint64_t reinit_since_us_{0};
  bool fast_answered_{false};
  bool fast_pressed_{false};
  Relay no_press_;  // never armed
  uint8_t h0_{0x5A}, h1_{0xA5};
  uint16_t key_vp_{0x1000};
  uint32_t late_{0};
  bool handover_ready_{false};
  uint64_t display_last_us_{0};
  uint32_t armed_ms_{0};
  uint32_t seen_injected_{0};
  uint32_t seen_cancelled_{0};
  uint64_t hold_start_us_{0};
  uint32_t max_hold_us_{0};
  uint32_t frames_out_{0};
  // The board watch (watch_board_).
  uint8_t last_board_[LINK_DATA_MAX];
  uint16_t last_board_len_{0};
  uint16_t repeat_{0};
  uint32_t max_repeat_{0};
  uint32_t unanswered_{0};
  bool stuck_{false};
  uint64_t board_last_us_{0};
  uint64_t reply_last_us_{0};
  uint32_t board_gap_us_{0};
};

}  // namespace esphome::dwin_tap
