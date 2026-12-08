#pragma once

// Measures, on the wire, when a reply reaches the board: the time from the
// end of the board's request (its last stop bit) to the first start bit of
// the reply, how the reply's bytes are spaced, and both senders' real bit
// times. The pins are the board's line (request) and the pin that drives the
// board (reply), so the numbers are what the board sees whichever way the
// reply got there: the display by wire, the UART relay, or the stand-in.
//
// How: one RMT receiver per pin records every edge of a frame (0.1 us
// steps); an MCPWM capture channel per pin latches the time of each pin's
// latest edge on one shared 80 MHz counter, which ties the two recordings
// together. Nothing here is in the reply path. ESP32-S3 only.

#include <cstddef>
#include <cstdint>

#include "timing_math.h"

namespace esphome::dwin_tap {

struct Exchange {
  enum Class : uint8_t { POLL, STATUS, OTHER, CLASSES };
  static constexpr size_t GAPS = 16;
  uint8_t cls;
  uint8_t req_len;
  uint8_t rep_len;
  uint8_t gap_at;      // reply byte after its longest gap
  bool retry;          // the same kind of request as the one before, 200 ms after it: the board missed a reply
  bool answered;       // false: a retry that got no measurable reply either (only lat/span/gap missing)
  int32_t lat_ns;      // end of the request's last stop bit to the reply's first edge
  uint32_t span_ns;    // reply: first edge to last edge
  int32_t gap_ns;      // reply: longest idle time between two bytes
  int16_t gaps_100ns[GAPS];  // reply: idle time before each of its first bytes, in 0.1 us
  float rep_bit_ns;    // reply sender's bit time
  float req_bit_ns;    // board's bit time
  uint32_t req_gap_ms; // since the request before
  uint32_t ms;         // when the request ended (millis)
};

class EdgeTiming {
 public:
  void set_header(uint8_t h0, uint8_t h1) {
    this->h0_ = h0;
    this->h1_ = h1;
  }
  // False (and nothing left running) if a peripheral could not be set up.
  bool setup(int request_pin, int reply_pin);
  bool running() const { return this->running_; }
  // Nanoseconds since the end of the stop bit of the request whose last byte
  // was `last_byte` (the request pin's latest edge, plus the rest of that
  // byte). Negative: still inside the stop bit. INT64_MIN if not running.
  // For the caller that has just read that request and wants to know how
  // late its answer would be.
  int64_t since_request_end_ns(uint8_t last_byte) const;
  // The same in 80 MHz counts (12.5 ns), integer only, for interrupt code.
  // INT32_MAX if not running.
  static int32_t since_request_end_ticks(uint8_t last_byte);
  // Next measured exchange, if any. Call from one task only.
  bool poll(Exchange &out);
  // Since the last call. bad: recordings that were not one whole valid
  // frame. stale: recordings whose time stamp could not be trusted (an edge
  // after the frame, or the interrupt came late). overrun: recordings
  // dropped because poll() was not called in time. unmatched: requests with
  // no reply measured and replies with no request. rearm: times a receiver
  // could not be started again.
  void take_counts(uint32_t &bad, uint32_t &stale, uint32_t &overrun, uint32_t &unmatched, uint32_t &rearm);

 protected:
  bool frame_ok_(const UartTiming &t) const;
  void unanswered_(Exchange &out);
  bool running_{false};
  uint8_t h0_{0x5A};
  uint8_t h1_{0xA5};
  uint32_t bad_{0};
  uint32_t stale_{0};
  uint32_t unmatched_{0};
  // The request waiting for its reply.
  bool have_req_{false};
  bool req_matched_{false};
  bool req_retry_{false};
  uint8_t req_cls_{0};
  uint8_t req_len_{0};
  uint32_t req_end80_{0};   // end of its last stop bit, 80 MHz counter
  int64_t req_end_us_{0};   // the same on the system clock (coarse)
  float req_bit_{0};
  uint32_t req_gap_ms_{0};
};

}  // namespace esphome::dwin_tap
