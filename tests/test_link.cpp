// Host test for the link (components/dwin_tap/link.h).
//
//   g++ -std=c++20 -O2 -I components/dwin_tap tests/test_link.cpp -o /tmp/test_link && /tmp/test_link
//
// With capture files as arguments it also replays recorded traffic through the
// link, re-arming every key press the firmware armed at the time, and checks
// the link against what that firmware reported:
//
//   /tmp/test_link captures/2026-11-08.log ...
//
// - the same number of presses go out as were recorded ("#inject sent"),
// - the stand-in switches on and off as often as recorded,
// - with a display connected, the board gets the display's bytes unchanged
//   except for the few bytes of each swapped-in key press.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "fast_parser.h"
#include "link.h"

using namespace esphome::dwin_tap;

static int failures = 0;
static void expect(bool ok, const char *what) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  failures += !ok;
}

static std::vector<uint8_t> frame(std::vector<uint8_t> body) {
  uint16_t crc = crc16_modbus(body.data(), body.size());
  std::vector<uint8_t> out{0x5A, 0xA5, (uint8_t) (body.size() + 2)};
  out.insert(out.end(), body.begin(), body.end());
  out.push_back(crc & 0xFF);
  out.push_back(crc >> 8);
  return out;
}

struct FakePort : LinkPort {
  uint64_t us{1000000};
  std::vector<uint8_t> board;  // everything sent to the board
  std::vector<uint8_t> notes;
  size_t seen{0};
  uint64_t now_us() override { return this->us; }
  void to_board(const uint8_t *d, size_t n) override { this->board.insert(this->board.end(), d, d + n); }
  Link::Diag last_diag{};
  void event(LinkEvent::Kind kind, uint8_t note, const uint8_t *d, size_t n, uint32_t) override {
    if (kind == LinkEvent::NOTE) {
      this->notes.push_back(note);
      if (n == sizeof(this->last_diag))
        memcpy(&this->last_diag, d, n);
    }
    if (kind == LinkEvent::SEEN)
      this->seen++;
    if (kind == LinkEvent::DISPLAY_BYTES && note)
      this->ignored_bytes += n;
  }
  size_t ignored_bytes{0};
  size_t count(uint8_t note) const {
    size_t c = 0;
    for (uint8_t n : this->notes)
      c += n == note;
    return c;
  }
};

// Real frames from a Cinquantotto: the board's key poll, and the display's
// reply from the home page (2) with no key down.
static const std::vector<uint8_t> POLL = frame({0x83, 0x10, 0x00, 0x03});
static const std::vector<uint8_t> REPLY_HOME = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00});

static void unit_tests() {
  {
    // The interrupt's parser: classifies the board's frames on their last byte.
    FastParser fp;
    auto last = [&fp](const std::vector<uint8_t> &f) {
      FastParser::Kind k = FastParser::NONE;
      for (size_t i = 0; i < f.size(); i++) {
        k = fp.feed(f[i]);
        if (i + 1 < f.size() && k != FastParser::NONE)
          return FastParser::Kind(99);  // said something before the end
      }
      return k;
    };
    auto status = frame({0x82, 0x10, 0x10, 0x00, 0x01, 0x00, 0x5A, 0xA5, 0x06, 0x83});
    auto other = frame({0x83, 0x11, 0x10, 0x14});
    auto bad = POLL;
    bad[5] ^= 1;
    expect(last(POLL) == FastParser::POLL, "fast: the key poll");
    expect(last(status) == FastParser::WRITE, "fast: a write, header bytes inside it");
    expect(last(other) == FastParser::OTHER, "fast: another read");
    expect(last(bad) == FastParser::NONE, "fast: bad CRC");
    expect(last(POLL) == FastParser::POLL, "fast: in step again after a bad frame");
    fp.feed(0x5A);
    fp.feed(0xA5);
    fp.feed(0x30);
    fp.reset();
    expect(last(POLL) == FastParser::POLL, "fast: reset drops a frame cut short");
  }
  {
    // A host that answers from its interrupt: the link does the bookkeeping
    // but sends nothing, and a press armed meanwhile is kept.
    Link link;
    FakePort p;
    link.set_force_standin(true);
    uint32_t ms = 100;
    for (int i = 0; i < 20; i++, ms += 160, p.us += 160000) {
      link.board_bytes(p, POLL.data(), POLL.size(), ms);
      link.tick(p, ms + 2);
    }
    uint8_t peek[64];
    bool pressed = true;
    size_t n = link.peek_poll_reply(peek, pressed);
    size_t sent = p.board.size(), seen = p.seen;
    expect(n == REPLY_HOME.size() && !pressed && link.standin_answers(), "fast: a poll reply is ready");
    // A lot of bytes holding an unanswered frame and then an answered one:
    // only the last is skipped.
    auto other = frame({0x83, 0x11, 0x10, 0x02});
    std::vector<uint8_t> two = other;
    two.insert(two.end(), POLL.begin(), POLL.end());
    link.board_bytes(p, two.data(), two.size(), ms, true);
    expect(p.board.size() > sent && p.board[sent + 4] == 0x11 && p.board.size() - sent < 15 && p.seen == seen + 2,
           "fast: the unanswered frame before an answered one still gets its reply");
    sent = p.board.size();
    seen = p.seen;
    // A press armed after the interrupt answered waits for the next poll.
    uint16_t page = (peek[9] << 8) | peek[10];
    link.arm(0x000A, page, 1, 0xFFFF, ms);
    link.board_bytes(p, POLL.data(), POLL.size(), ms, true);
    expect(p.board.size() == sent && p.seen == seen + 1 && link.pending() == 1,
           "fast: answered by the host: nothing sent, the press is kept");
    n = link.peek_poll_reply(peek, pressed);
    expect(n == REPLY_HOME.size() && pressed && peek[8] == 0x0A && link.pending() == 1,
           "fast: the ready reply carries the press, not yet spent");
    link.board_bytes(p, POLL.data(), POLL.size(), ms + 160, true, true);
    expect(p.board.size() == sent && link.pending() == 0 && p.count(LinkEvent::INJECT_SENT) == 1,
           "fast: the host sent the press: spent and noted, nothing sent again");
    link.arm(0x000A, page + 1, 1, 0xFFFF, ms);
    expect(link.peek_poll_reply(peek, pressed) == 0 && link.pending() == 1,
           "fast: a press for another page is left to the link");
  }
  {
    // Forced stand-in (a test mode): the display is there but ignored, until
    // someone presses a key on it.
    Link link;
    FakePort p;
    link.set_force_standin(true);
    uint32_t ms = 100;
    for (int i = 0; i < 20; i++, ms += 160, p.us += 160000) {
      link.board_bytes(p, POLL.data(), POLL.size(), ms);
      link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), ms + 1);
      link.tick(p, ms + 2);
    }
    expect(link.standin() == Link::Standin::ON && p.count(LinkEvent::STANDIN_ON) == 1, "forced: the stand-in is on");
    size_t sent = p.board.size();
    link.board_bytes(p, POLL.data(), POLL.size(), ms);
    expect(p.board.size() == sent + REPLY_HOME.size(), "forced: the stand-in answers the poll");
    sent = p.board.size();
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), ms + 1);
    expect(p.board.size() == sent && link.force_standin(), "forced: the display's reply is ignored");
    auto pressed = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x05, 0x00, 0x02, 0x00, 0x00});
    link.display_bytes(p, pressed.data(), pressed.size(), ms + 2);
    expect(!link.force_standin() && p.count(LinkEvent::FORCE_ENDED) == 1, "forced: a key on the display ends it");
    expect(link.standin() == Link::Standin::HANDOVER, "forced: handing back to the display");
  }
  {
    // Wire mode: the host carries the display's bytes itself. The relay must
    // stay out of it (nothing sent twice), and a press armed meanwhile must
    // wait for the line instead of being spent on a reply the wire carried.
    Link link;
    FakePort p;
    link.set_wired(true);
    link.board_bytes(p, POLL.data(), POLL.size(), 100);
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), 101);
    expect(p.board.empty(), "wired: the relay sends nothing");
    expect(!link.display_mid_frame(p), "wired: between frames after a whole reply");
    link.arm(0x000A, 2, 1, 0, 102);
    link.board_bytes(p, POLL.data(), POLL.size(), 260);
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), 261);
    expect(p.board.empty() && link.pending() == 1 && p.count(LinkEvent::INJECT_SENT) == 0,
           "wired: an armed press is not spent");
    link.set_wired(false);
    link.board_bytes(p, POLL.data(), POLL.size(), 420);
    link.display_bytes(p, REPLY_HOME.data(), 5, 421);
    expect(link.display_mid_frame(p), "part of a reply read: not between frames");
    p.us += 6000;
    expect(!link.display_mid_frame(p), "a part left waiting is not a frame in progress");
    p.us -= 6000;
    link.display_bytes(p, REPLY_HOME.data() + 5, REPLY_HOME.size() - 5, 421);
    link.tick(p, 422);
    expect(p.board.size() == REPLY_HOME.size() && p.board[8] == 0x0A && link.pending() == 0 &&
               p.count(LinkEvent::INJECT_SENT) == 1,
           "line given back: the press goes out once, in the next reply");
  }
  {
    Link link;
    FakePort p;
    for (int i = 0; i < 5; i++) {
      link.board_bytes(p, POLL.data(), POLL.size(), i * 160);
      link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), i * 160 + 2);
      link.tick(p, i * 160 + 3);
      p.us += 160000;
    }
    std::vector<uint8_t> want;
    for (int i = 0; i < 5; i++)
      want.insert(want.end(), REPLY_HOME.begin(), REPLY_HOME.end());
    expect(p.board == want, "display replies pass through unchanged");
    // (Five polls running is not real traffic: the board watch notes the repeat.)
    expect(p.notes.size() == p.count(LinkEvent::BOARD_REPEAT), "no notes in plain pass-through");
  }
  {
    Link link;
    FakePort p;
    link.arm(0x0005, 2, 1, 0xFFFF, 0);
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), 10);
    link.tick(p, 11);
    auto want = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x05, 0x00, 0x02, 0x00, 0x00});
    expect(p.board == want, "an armed press is swapped into the reply");
    expect(p.count(LinkEvent::INJECT_SENT) == 1 && link.pending() == 0, "press reported sent once");
    p.board.clear();
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), 170);
    expect(p.board == REPLY_HOME, "the next reply is untouched");
  }
  {
    Link link;
    FakePort p;
    link.arm(0x0005, 7, 1, 0xFFFF, 0);  // armed for page 7, display is on 2
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), 10);
    link.tick(p, 11);
    expect(p.board == REPLY_HOME && p.count(LinkEvent::INJECT_CANCELLED) == 1, "press for another page is cancelled");
  }
  {
    Link link;
    FakePort p;
    link.arm(0x0005, 2, 1, 0xFFFF, 0);
    link.tick(p, 1600);
    expect(p.count(LinkEvent::INJECT_EXPIRED) == 1 && link.pending() == 0, "press with no poll expires");
  }
  {
    Link link;
    FakePort p;
    link.arm(0x0005, 2, 1, 0xFFFF, 1000);
    link.tick(p, 990);  // the tick read its clock just before the press was armed
    expect(link.pending() == 1 && p.count(LinkEvent::INJECT_EXPIRED) == 0, "press armed during a tick is not expired by it");
  }
  {
    Link link;
    FakePort p;
    // Half a frame, then nothing: goes out as is after the stall time.
    link.display_bytes(p, REPLY_HOME.data(), 6, 0);
    link.tick(p, 1);
    expect(p.board.empty(), "partial frame is held");
    p.us += 6000;
    link.tick(p, 7);
    expect(p.board.size() == 6, "stalled partial frame is flushed");
  }
  {
    // Display unplugged: board polls, nothing answers.
    Link link;
    FakePort p;
    uint32_t ms = 0;
    auto poll = [&]() {
      link.board_bytes(p, POLL.data(), POLL.size(), ms);
      link.tick(p, ms);
      ms += 160;
      p.us += 160000;
    };
    for (int i = 0; i < 18; i++)
      poll();
    expect(link.standin() == Link::Standin::OFF && p.board.empty(), "stand-in waits 3 s for the display");
    for (int i = 0; i < 3; i++)
      poll();
    expect(link.standin() == Link::Standin::ON && p.count(LinkEvent::STANDIN_ON) == 1, "stand-in on after 3 s of silence");
    expect(!p.board.empty() && p.seen > 0, "stand-in answers the key poll");
    // With no display ever seen the page is unknown, so the reply reports page 0.
    auto want = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    std::vector<uint8_t> last(p.board.end() - want.size(), p.board.end());
    expect(last == want, "stand-in reply is a well-formed key reply");
    // A press armed for that page goes out through the stand-in.
    link.arm(0x0007, 0, 1, 0xFFFF, ms);
    poll();
    expect(p.count(LinkEvent::INJECT_SENT) == 1, "press goes out through the stand-in");

    // The display comes back: handed over at the board's next request.
    size_t before = p.board.size();
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), ms);
    expect(link.standin() == Link::Standin::HANDOVER && p.board.size() == before, "returning display is not relayed yet");
    poll();  // the board asks again
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), ms);
    expect(link.standin() == Link::Standin::OFF && p.count(LinkEvent::STANDIN_OFF) == 1, "handed back at a frame boundary");
    before = p.board.size();
    poll();
    link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), ms);
    expect(p.board.size() == before + REPLY_HOME.size(), "display is relayed again after the handover");
  }
  {
    // A display plugged in with the machine on (2026-12-06 21:23): it was never set up by the
    // board and answers every key poll with page 0. The link keeps answering in its place.
    Link link;
    link.set_reinit(false);
    FakePort p;
    uint32_t ms = 0;
    auto REPLY_ZERO = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    auto OK = frame({0x82, 0x4F, 0x4B});
    auto poll = [&](const std::vector<uint8_t> *reply) {
      link.board_bytes(p, POLL.data(), POLL.size(), ms);
      link.tick(p, ms);
      if (reply) {
        // A byte or two at a time, as the UART hands them over.
        for (size_t i = 0; i < reply->size(); i += 2)
          link.display_bytes(p, reply->data() + i, std::min<size_t>(2, reply->size() - i), ms);
      }
      link.tick(p, ms);
      ms += 160;
      p.us += 160000;
    };
    for (int i = 0; i < 30; i++)
      poll(&REPLY_HOME);
    for (int i = 0; i < 4; i++)
      poll(nullptr);
    expect(link.standin() == Link::Standin::ON, "hot plug: stand-in on once the display is unplugged");
    size_t before = p.board.size();
    poll(&REPLY_ZERO);
    expect(link.standin() == Link::Standin::ON && link.display_unset() && p.count(LinkEvent::DISPLAY_UNSET) == 1,
           "hot plug: a display reporting page 0 does not get the line back");
    for (int i = 0; i < 20; i++)
      poll(i % 2 ? &OK : &REPLY_ZERO);
    expect(link.standin() == Link::Standin::ON && p.count(LinkEvent::STANDIN_OFF) == 0 &&
               p.count(LinkEvent::HANDOVER) <= 1 && p.count(LinkEvent::DISPLAY_UNSET) == 1,
           "hot plug: it stays ignored");
    expect(p.board.size() == before + 21 * REPLY_HOME.size(), "hot plug: every poll is answered by the stand-in");
    std::vector<uint8_t> last(p.board.end() - REPLY_HOME.size(), p.board.end());
    expect(last == REPLY_HOME, "hot plug: the stand-in still reports the board's page");
    uint8_t peek[LINK_DATA_MAX];
    bool pressed;
    expect(link.peek_poll_reply(peek, pressed) == REPLY_HOME.size() && peek[10] == 0x02,
           "hot plug: the prepared reply keeps the page too");
    // The board sets the display up again (its start-up frames reach the display whoever
    // answers): it reports a page, and gets the line back.
    poll(&REPLY_HOME);
    expect(!link.display_unset() && p.count(LinkEvent::DISPLAY_SET) == 1, "hot plug: a real page ends it");
    poll(&REPLY_HOME);
    poll(&REPLY_HOME);
    expect(link.standin() == Link::Standin::OFF, "hot plug: handed back once it is set up");
    // Machine off clears it.
    for (int i = 0; i < 4; i++)
      poll(nullptr);
    poll(&REPLY_ZERO);
    expect(link.display_unset(), "hot plug: caught again");
    p.us += 3000000;
    ms += 3000;
    link.tick(p, ms);
    expect(!link.display_unset() && link.standin() == Link::Standin::OFF, "hot plug: forgotten when the machine goes off");
  }
  {
    // Hot plug with the restart: silent until the board starts the display over, then the
    // display has the line.
    Link link;
    FakePort p;
    uint32_t ms = 0;
    auto REPLY_ZERO = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    auto OK = frame({0x82, 0x4F, 0x4B});
    auto START = frame({0x82, 0x10, 0x41, 0x00, 0x01, 0x00, 0x05});
    auto step = [&](const std::vector<uint8_t> &req, const std::vector<uint8_t> *reply, uint32_t gap = 160) {
      link.board_bytes(p, req.data(), req.size(), ms);
      link.tick(p, ms);
      if (reply)
        for (size_t i = 0; i < reply->size(); i += 2)
          link.display_bytes(p, reply->data() + i, std::min<size_t>(2, reply->size() - i), ms);
      link.tick(p, ms);
      ms += gap;
      p.us += gap * 1000ull;
    };
    for (int i = 0; i < 30; i++)
      step(POLL, &REPLY_HOME);
    for (int i = 0; i < 4; i++)
      step(POLL, nullptr);
    // A status write between the polls, as on the machine, so the poll's run starts here.
    step(frame({0x82, 0x10, 0x10, 0x00, 0x01}), nullptr);
    size_t stuck_before = p.count(LinkEvent::BOARD_STUCK);
    step(POLL, &REPLY_ZERO);
    expect(link.reinit_waiting() && p.count(LinkEvent::REINIT_WAIT) == 1 && !link.standin_answers(),
           "reinit: silent once a page 0 display turns up");
    size_t before = p.board.size();
    uint8_t peek[LINK_DATA_MAX];
    bool pressed;
    expect(link.peek_poll_reply(peek, pressed) == 0, "reinit: no prepared reply either");
    for (int i = 0; i < 10; i++)
      step(POLL, &REPLY_ZERO, 200);
    expect(p.board.size() == before && link.reinit_waiting(), "reinit: nothing reaches the board while it retries");
    expect(p.count(LinkEvent::BOARD_STUCK) == stuck_before, "reinit: the wait is not reported as a stuck board");
    step(START, &REPLY_ZERO, 200);  // a page 0 reply still on its way in is dropped
    expect(!link.reinit_waiting() && link.standin() == Link::Standin::HANDOVER && p.count(LinkEvent::REINIT_DONE) == 1 &&
               !link.display_unset() && p.board.size() == before,
           "reinit: the wait ends when the board starts over");
    step(START, &OK, 200);
    expect(link.standin() == Link::Standin::OFF && p.count(LinkEvent::STANDIN_OFF) == 1,
           "reinit: the display has the line from the board's next send");
    expect(p.board.size() == before + OK.size(), "reinit: its acknowledgement goes to the board");
    before = p.board.size();
    for (int i = 0; i < 20; i++)
      step(POLL, &REPLY_ZERO);
    expect(link.standin() == Link::Standin::OFF && p.board.size() == before + 20 * REPLY_ZERO.size() &&
               p.count(LinkEvent::STANDIN_ON) == 1,
           "reinit: page 0 is the display's own word now, and the stand-in stays off");
    // And when the board never starts over: back to answering.
    Link link2;
    FakePort p2;
    ms = 0;
    auto step2 = [&](const std::vector<uint8_t> *reply) {
      link2.board_bytes(p2, POLL.data(), POLL.size(), ms);
      link2.tick(p2, ms);
      if (reply)
        link2.display_bytes(p2, reply->data(), reply->size(), ms);
      link2.tick(p2, ms);
      ms += 160;
      p2.us += 160000;
    };
    for (int i = 0; i < 30; i++)
      step2(&REPLY_HOME);
    for (int i = 0; i < 4; i++)
      step2(nullptr);
    step2(&REPLY_ZERO);
    for (int i = 0; i < 45; i++)
      step2(&REPLY_ZERO);
    expect(!link2.reinit_waiting() && p2.count(LinkEvent::REINIT_FAILED) == 1 && link2.standin_answers() &&
               link2.display_unset(),
           "reinit: gives up after 6 s and answers for the display again");
    // Switching it off ends a wait in progress.
    for (int i = 0; i < 4; i++)
      step2(nullptr);
    link2.set_reinit(true);
    Link link3;
    FakePort p3;
    ms = 0;
    auto step3 = [&](const std::vector<uint8_t> *reply) {
      link3.board_bytes(p3, POLL.data(), POLL.size(), ms);
      link3.tick(p3, ms);
      if (reply)
        link3.display_bytes(p3, reply->data(), reply->size(), ms);
      ms += 160;
      p3.us += 160000;
    };
    for (int i = 0; i < 30; i++)
      step3(&REPLY_HOME);
    for (int i = 0; i < 4; i++)
      step3(nullptr);
    step3(&REPLY_ZERO);
    // A real page during the wait does not hand over on its own.
    step3(&REPLY_HOME);
    step3(&REPLY_HOME);
    expect(link3.reinit_waiting() && link3.standin() == Link::Standin::ON, "reinit: only the board's frame ends the wait");
    link3.set_reinit(false);
    expect(!link3.reinit_waiting() && link3.standin_answers(), "reinit: switching it off ends the wait");
  }
  {
    // The stand-in's last reply said page 0 (no display at start-up), then the board wrote
    // page 2: a display plugged in right then is still caught.
    Link link;
    link.set_reinit(false);
    FakePort p;
    uint32_t ms = 0;
    auto REPLY_ZERO = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    auto PAGE2 = frame({0x82, 0x10, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00});
    auto step = [&](const std::vector<uint8_t> &req) {
      link.board_bytes(p, req.data(), req.size(), ms);
      link.tick(p, ms);
      ms += 160;
      p.us += 160000;
    };
    for (int i = 0; i < 25; i++)
      step(POLL);
    expect(link.standin() == Link::Standin::ON, "stale page: stand-in on with no display");
    step(PAGE2);
    for (size_t i = 0; i < REPLY_ZERO.size(); i += 2)
      link.display_bytes(p, REPLY_ZERO.data() + i, std::min<size_t>(2, REPLY_ZERO.size() - i), ms);
    expect(link.display_unset() && link.standin() == Link::Standin::ON, "stale page: the board's page write counts");
    // Forced stand-in on top: a key on the ignored display still ends the test, and it stays ignored.
    link.set_force_standin(true);
    auto KEY = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00});
    link.display_bytes(p, KEY.data(), KEY.size(), ms);
    expect(!link.force_standin() && p.count(LinkEvent::FORCE_ENDED) == 1 && link.display_unset() &&
               link.standin() == Link::Standin::ON,
           "stale page: a key ends a forced test on an ignored display");
  }
  {
    // The first frame back is an "OK", so the handover completes before a key poll reply
    // is seen: the first one after it still decides.
    Link link;
    link.set_reinit(false);
    FakePort p;
    uint32_t ms = 0;
    auto REPLY_ZERO = frame({0x83, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    auto OK = frame({0x82, 0x4F, 0x4B});
    auto poll = [&](const std::vector<uint8_t> *reply) {
      link.board_bytes(p, POLL.data(), POLL.size(), ms);
      link.tick(p, ms);
      if (reply)
        link.display_bytes(p, reply->data(), reply->size(), ms);
      link.tick(p, ms);
      ms += 160;
      p.us += 160000;
    };
    for (int i = 0; i < 30; i++)
      poll(&REPLY_HOME);
    for (int i = 0; i < 4; i++)
      poll(nullptr);
    poll(&OK);
    poll(&OK);
    poll(&OK);
    expect(link.standin() == Link::Standin::OFF, "hot plug: handed back on acknowledgements alone");
    poll(&REPLY_ZERO);
    expect(link.standin() == Link::Standin::ON && link.display_unset(), "hot plug: caught at the first key poll reply after");
    expect(p.ignored_bytes == REPLY_ZERO.size(), "hot plug: the deciding reply is marked as ignored for the observer");
    poll(nullptr);
    std::vector<uint8_t> last(p.board.end() - REPLY_HOME.size(), p.board.end());
    expect(last == REPLY_HOME, "hot plug: and the board's page is kept");
  }
  {
    // Machine switched off while the stand-in is answering.
    Link link;
    FakePort p;
    uint32_t ms = 0;
    for (int i = 0; i < 25; i++) {
      link.board_bytes(p, POLL.data(), POLL.size(), ms);
      link.tick(p, ms);
      ms += 160;
      p.us += 160000;
    }
    expect(link.standin() == Link::Standin::ON, "stand-in on");
    p.us += 2100000;
    link.tick(p, ms + 2100);
    expect(link.standin() == Link::Standin::OFF && p.count(LinkEvent::STANDIN_OFF_BOARD_QUIET) == 1,
           "stand-in off when the board goes quiet");
  }
  {
    // Normal traffic: poll, poll, status, each answered. Nothing to report.
    Link link;
    FakePort p;
    const std::vector<uint8_t> STATUS = frame({0x82, 0x10, 0x10, 0x00, 0x01});
    const std::vector<uint8_t> ACK = frame({0x82, 0x4F, 0x4B});
    uint32_t ms = 0;
    auto ask = [&](const std::vector<uint8_t> &f, bool answer) {
      link.board_bytes(p, f.data(), f.size(), ms);
      if (answer) {
        const auto &r = &f == &STATUS ? ACK : REPLY_HOME;
        p.us += 2000;
        link.display_bytes(p, r.data(), r.size(), ms + 2);
      }
      link.tick(p, ms + 3);
      ms += 200;
      p.us += 198000;
    };
    for (int i = 0; i < 20; i++) {
      ask(POLL, true);
      ask(POLL, true);
      ask(STATUS, true);
    }
    uint32_t rep, unanswered;
    link.take_board_stats(rep, unanswered);
    expect(p.notes.empty() && !link.board_stuck() && rep == 2 && unanswered == 0, "normal traffic: no repeat notes");
    // The board stops hearing: same frame again and again, though answered.
    ask(STATUS, true);
    expect(p.count(LinkEvent::BOARD_REPEAT) == 0, "two in a row is not a repeat yet");
    ask(STATUS, true);
    expect(p.count(LinkEvent::BOARD_REPEAT) == 1 && !link.board_stuck(), "third identical frame: repeat note");
    // Taken as the third frame arrived: the answer it reports is the one to
    // the second, 198 ms old, not the one sent since.
    Link::Diag d = p.last_diag;
    expect(d.repeat == 3 && d.frame_len == 8 && d.frame[3] == 0x82 && d.board_gap_us == 200000 && d.reply_age_us == 198000,
           "the repeat note carries the state at that moment");
    for (int i = 0; i < 7; i++)
      ask(STATUS, true);
    expect(link.board_stuck() && p.count(LinkEvent::BOARD_STUCK) == 1, "ten identical frames: stuck");
    for (int i = 0; i < 30; i++)
      ask(STATUS, true);
    link.take_board_stats(rep, unanswered);
    expect(p.count(LinkEvent::BOARD_STUCK) == 1 && p.count(LinkEvent::BOARD_REPEAT) == 1 && rep == 40 && unanswered == 0,
           "stuck is reported once, and every frame was answered");
    ask(POLL, true);
    expect(!link.board_stuck() && p.count(LinkEvent::BOARD_UNSTUCK) == 1, "another frame: unstuck");
    // Unanswered polls are counted as such.
    for (int i = 0; i < 4; i++)
      ask(POLL, false);
    link.take_board_stats(rep, unanswered);
    // ... until the stand-in steps in for a display that had been answering
    // steadily: at the second request it leaves unanswered.
    expect(unanswered >= 1 && unanswered <= 2 && link.standin() == Link::Standin::ON,
           "unanswered frames are counted, and a steady display that stops is replaced at once");
  }
  {
    // Stuck, then the machine is switched off.
    Link link;
    FakePort p;
    uint32_t ms = 0;
    for (int i = 0; i < 12; i++) {
      link.board_bytes(p, POLL.data(), POLL.size(), ms);
      link.display_bytes(p, REPLY_HOME.data(), REPLY_HOME.size(), ms + 2);
      link.tick(p, ms + 3);
      ms += 200;
      p.us += 200000;
    }
    expect(link.board_stuck(), "stuck");
    p.us += 2100000;
    link.tick(p, ms + 2100);
    expect(!link.board_stuck() && p.count(LinkEvent::BOARD_UNSTUCK) == 1, "unstuck when the board goes quiet");
    link.board_bytes(p, POLL.data(), POLL.size(), ms + 3000);
    expect(link.diag(p).repeat == 1, "the run starts again after the machine was off");
  }
}

// ---- replay of recorded traffic ---------------------------------------------
struct ReplayPort : LinkPort {
  uint64_t us{0};
  uint64_t out_bytes{0}, sent{0}, cancelled{0}, expired{0}, on{0}, off{0}, off_quiet{0}, lost{0};
  uint64_t repeats{0}, stuck{0}, unstuck{0};
  std::vector<uint32_t> stuck_ms;
  // While the display is connected and in charge, what goes to the board is
  // compared with what the display sent, byte for byte.
  std::vector<uint8_t> pending_display;
  uint64_t compared{0}, differing{0};
  bool comparing{true};
  uint64_t now_us() override { return this->us; }
  void to_board(const uint8_t *d, size_t n) override {
    this->out_bytes += n;
    if (!this->comparing)
      return;
    for (size_t i = 0; i < n; i++) {
      if (this->pending_display.empty()) {
        this->differing++;  // sent something the display never said
        continue;
      }
      this->compared++;
      this->differing += this->pending_display.front() != d[i];
      this->pending_display.erase(this->pending_display.begin());
    }
  }
  void event(LinkEvent::Kind kind, uint8_t note, const uint8_t *d, size_t n, uint32_t ms) override {
    if (kind == LinkEvent::DISPLAY_BYTES && this->comparing)
      this->pending_display.insert(this->pending_display.end(), d, d + n);
    if (kind != LinkEvent::NOTE)
      return;
    switch (note) {
      case LinkEvent::INJECT_SENT: this->sent++; break;
      case LinkEvent::INJECT_CANCELLED: this->cancelled++; break;
      case LinkEvent::INJECT_EXPIRED: this->expired++; break;
      case LinkEvent::STANDIN_ON: this->on++; this->comparing = false; this->pending_display.clear(); break;
      case LinkEvent::STANDIN_OFF: this->off++; this->comparing = true; this->pending_display.clear(); break;
      case LinkEvent::STANDIN_OFF_BOARD_QUIET: this->off_quiet++; this->comparing = true; this->pending_display.clear(); break;
      case LinkEvent::HANDOVER_LOST: this->lost++; break;
      case LinkEvent::BOARD_REPEAT: this->repeats++; break;
      case LinkEvent::BOARD_STUCK: this->stuck++; this->stuck_ms.push_back(ms); break;
      case LinkEvent::BOARD_UNSTUCK: this->unstuck++; break;
      default: break;
    }
  }
};

static int hexval(char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; }

static void replay(const char *path) {
  std::ifstream in(path);
  if (!in) {
    printf("FAIL cannot open %s\n", path);
    failures++;
    return;
  }
  Link *link = new Link();
  ReplayPort p;
  uint64_t rec_sent = 0, rec_on = 0, rec_off = 0, rec_armed = 0, rows = 0, gap_inject = 0;
  uint32_t last_ms = 0;
  bool have_ms = false;
  std::string line;
  std::vector<uint8_t> bytes;
  while (std::getline(in, line)) {
    size_t sp = line.find(' ');
    if (sp == std::string::npos)
      continue;
    const char *rest = line.c_str() + sp + 1;
    if (rest[0] == '#') {
      if (!strncmp(rest, "# dwin_tap hello", 16)) {
        // The firmware restarted (or the recorder reconnected). Its clock may
        // have restarted too, so start from a clean link.
        unsigned ms;
        const char *m = strstr(rest, "millis=");
        if (m && sscanf(m, "millis=%u", &ms) == 1 && have_ms && ms < last_ms) {
          delete link;
          link = new Link();
          p.pending_display.clear();
          p.comparing = true;
          have_ms = false;
        }
      } else if (!strncmp(rest, "#inject armed", 13)) {
        unsigned key, page, count = 1, claim = 0xFFFF;
        if (sscanf(rest, "#inject armed key=%x page=%u count=%u claim=%u", &key, &page, &count, &claim) >= 2) {
          link->arm(key, page, count, claim, last_ms);
          rec_armed++;
        }
      } else if (!strncmp(rest, "#inject sent", 12)) {
        rec_sent++;
      } else if (!strncmp(rest, "#inject gap", 11)) {
        gap_inject++;  // an earlier way of pressing keys that this firmware no longer has
      } else if (!strncmp(rest, "#standin on", 11)) {
        rec_on++;
      } else if (!strncmp(rest, "#standin off", 12)) {
        rec_off++;
      }
      continue;
    }
    bool board = !strncmp(rest, "d_plus ", 7), display = !strncmp(rest, "d_minus ", 8) || !strncmp(rest, "d_minus_ignored ", 16);
    if (!board && !display)
      continue;
    const char *q = strchr(rest, ' ') + 1;
    uint32_t ms = strtoul(q, nullptr, 10);
    const char *hex = strchr(q, ' ');
    if (!hex)
      continue;
    hex++;
    bytes.clear();
    for (; hex[0] && hex[1] && hex[0] != '\r'; hex += 2)
      bytes.push_back(hexval(hex[0]) << 4 | hexval(hex[1]));
    // The task ticks every millisecond; do the same across quiet stretches,
    // far enough to cover every timeout in the link.
    if (have_ms && ms > last_ms) {
      uint32_t gap = ms - last_ms, steps = gap > 6000 ? 6000 : gap;
      for (uint32_t s = 1; s < steps; s += 5) {
        p.us = (uint64_t) (last_ms + s) * 1000;
        link->tick(p, last_ms + s);
      }
    }
    p.us = (uint64_t) ms * 1000;
    last_ms = ms;
    have_ms = true;
    if (board)
      link->board_bytes(p, bytes.data(), bytes.size(), ms);
    else
      link->display_bytes(p, bytes.data(), bytes.size(), ms);
    link->tick(p, ms);
    rows++;
  }
  delete link;
  // 2026-11-01 was recorded while two stand-in bugs were still in the firmware: it switched on
  // at 01:26 with the machine off (a 32-bit timer wrapped) and for half a second during the 09:02
  // start-up. Both were fixed that morning (StandinGate), so only the real unplugged test at 08:44
  // may switch it on here.
  if (strstr(path, "2026-11-01")) {
    rec_on -= 2;
    rec_off -= 2;
  }
  // Each swapped-in press changes at most the key word, the page word and the CRC.
  bool ok = p.sent == rec_sent && p.on == rec_on && p.off + p.off_quiet == rec_off && p.differing <= 6 * p.sent;
  if (gap_inject)
    ok = p.on == rec_on && p.differing <= 6 * (p.sent + gap_inject);  // old press mechanism in this file: counts can't match
  printf("%s %s: rows=%llu presses armed=%llu sent=%llu (recorded %llu) cancelled=%llu expired=%llu | stand-in on=%llu "
         "(recorded %llu) off=%llu+%llu (recorded %llu) | relayed bytes compared=%llu differing=%llu%s\n",
         ok ? "ok  " : "FAIL", path, (unsigned long long) rows, (unsigned long long) rec_armed,
         (unsigned long long) p.sent, (unsigned long long) rec_sent, (unsigned long long) p.cancelled,
         (unsigned long long) p.expired, (unsigned long long) p.on, (unsigned long long) rec_on,
         (unsigned long long) p.off, (unsigned long long) p.off_quiet, (unsigned long long) rec_off,
         (unsigned long long) p.compared, (unsigned long long) p.differing, gap_inject ? " [has old gap presses]" : "");
  failures += !ok;
  // The board watch. The only time the board got stuck in the captures is 2026-12-02 15:33:35
  // (device clock 11052272 ms + 9 more sends), and it was still stuck through the next morning.
  bool watch_ok = p.stuck == 0;
  if (strstr(path, "2026-12-02"))
    watch_ok = p.stuck == 1 && p.unstuck == 0 && p.stuck_ms[0] > 11052272 && p.stuck_ms[0] < 11052272 + 2500;
  if (strstr(path, "2026-12-03"))
    watch_ok = p.stuck == 1 && p.unstuck == 1;  // stuck from midnight until the 06:23 power cycle
  printf("%s %s: board repeats=%llu stuck=%llu unstuck=%llu\n", watch_ok ? "ok  " : "FAIL", path,
         (unsigned long long) p.repeats, (unsigned long long) p.stuck, (unsigned long long) p.unstuck);
  failures += !watch_ok;
}

int main(int argc, char **argv) {
  unit_tests();
  for (int i = 1; i < argc; i++)
    replay(argv[i]);
  printf("%s\n", failures ? "FAILED" : "all ok");
  return failures != 0;
}
