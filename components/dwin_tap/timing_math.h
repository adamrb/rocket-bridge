#pragma once

// Reads serial bytes, and when exactly they came, out of a list of edge
// times: how long the line stayed low, high, low, ... from the first start
// bit on (what the RMT receiver records). Used to measure, to a fraction of
// a bit, when a reply to the board starts after the request, how its bytes
// are spaced, and the sender's real bit time.
//
// No ESP dependencies: tests/test_timing.cpp runs it on the host.

#include <cstddef>
#include <cstdint>

namespace esphome::dwin_tap {

struct UartTiming {
  static constexpr size_t MAX_BYTES = 130;  // the longest frame seen is 112 bytes
  uint8_t bytes[MAX_BYTES];
  uint8_t n{0};
  bool ok{false};          // every byte had its stop bit, nothing left over
  uint32_t span{0};        // first edge to last edge, in ticks
  uint32_t tail{0};        // last edge to the end of the last stop bit, in ticks
  int32_t max_gap{0};      // longest idle time between a stop bit and the next start bit, in ticks
  uint8_t max_gap_at{0};   // index of the byte after that gap
  int16_t gap[MAX_BYTES];  // idle ticks before each byte (gap[0] = 0)
  float bit{0};            // measured bit time in ticks (0 if not measurable)
};

// seg[i] = ticks the line stayed at one level, starting low (the first start
// bit) and alternating. A trailing zero (the receiver's end marker) is
// ignored. bit = nominal bit time in ticks, used to sample.
inline bool uart_timing(const uint32_t *seg, size_t nseg, float bit, UartTiming &out) {
  out.n = 0;
  out.ok = false;
  out.span = out.tail = 0;
  out.max_gap = 0;
  out.max_gap_at = 0;
  out.bit = 0;
  out.gap[0] = 0;
  while (nseg > 0 && seg[nseg - 1] == 0)
    nseg--;
  if (nseg == 0 || bit <= 0)
    return false;
  // Edge times: edge[0] = 0 is the first falling edge, edge[i] the end of seg[i-1].
  // Level between edge[i] and edge[i+1] is low for even i. After the last edge: high.
  auto level_at = [seg, nseg](float t) -> int {
    float at = 0;
    for (size_t i = 0; i < nseg; i++) {
      at += seg[i];
      if (t < at)
        return (i & 1) ? 1 : 0;
    }
    return 1;
  };
  uint64_t total = 0;
  for (size_t i = 0; i < nseg; i++)
    total += seg[i];
  // The last edge is a rising one only if the capture ends on a low segment
  // that was closed, which is always so for a line that idles high.
  out.span = (nseg & 1) ? (uint32_t) total : (uint32_t) (total - seg[nseg - 1]);

  float start = 0;       // this byte's start edge
  size_t idx = 0;        // segment that starts at `start` (even: a low one)
  float seg_start = 0;   // time seg[idx] starts
  double bits_sum = 0, span_sum = 0;
  float last_rise_end = 0;
  for (;;) {
    if (out.n >= UartTiming::MAX_BYTES)
      return false;
    uint8_t value = 0;
    for (int b = 0; b < 8; b++)
      if (level_at(start + (1.5f + b) * bit))
        value |= 1 << b;
    if (!level_at(start + 9.5f * bit))
      return false;  // no stop bit
    // The last rising edge inside this byte: k+1 bits after the start edge,
    // k = position of the highest low bit among start, d0..d7.
    int k = 0;
    for (int b = 7; b >= 0; b--)
      if (!(value & (1 << b))) {
        k = b + 1;
        break;
      }
    // Find that edge: walk the segments from this byte's start.
    float at = seg_start;
    float rise = -1;
    size_t i = idx;
    for (; i < nseg; i++) {
      at += seg[i];
      if (at > start + 9.75f * bit)
        break;
      if (!(i & 1))
        rise = at;  // end of a low segment
    }
    if (rise < 0)
      return false;
    span_sum += rise - start;
    bits_sum += k + 1;
    last_rise_end = rise + (9 - k) * bit;  // end of this byte's stop bit
    out.bytes[out.n++] = value;
    // The next start bit: the first low segment that begins after the stop
    // bit's middle.
    float t = seg_start;
    size_t j = idx;
    bool found = false;
    for (; j < nseg; j++) {
      if (!(j & 1) && t >= start + 9.5f * bit) {
        found = true;
        break;
      }
      t += seg[j];
    }
    if (!found)
      break;
    int32_t gap = (int32_t) (t - (start + 10 * bit));
    out.gap[out.n] = gap > INT16_MAX ? INT16_MAX : (gap < INT16_MIN ? INT16_MIN : (int16_t) gap);
    if (out.n == 1 || gap > out.max_gap) {
      out.max_gap = gap;
      out.max_gap_at = out.n;
    }
    start = t;
    idx = j;
    seg_start = t;
  }
  if (out.n == 1)
    out.max_gap = 0;
  out.bit = bits_sum > 0 ? (float) (span_sum / bits_sum) : 0;
  float tail = last_rise_end - (float) out.span;
  out.tail = tail > 0 ? (uint32_t) (tail + 0.5f) : 0;
  out.ok = true;
  return true;
}

// The same, in two passes: the first reads the bytes with the nominal bit
// time and measures the sender's own; the second uses the measured one, so a
// sender that runs a little fast or slow doesn't show up as gaps between its
// bytes or as a wrong end of its last stop bit.
inline bool uart_timing_fit(const uint32_t *seg, size_t nseg, float nominal_bit, UartTiming &out) {
  if (!uart_timing(seg, nseg, nominal_bit, out))
    return false;
  float measured = out.bit;
  if (measured > nominal_bit * 0.95f && measured < nominal_bit * 1.05f) {
    if (!uart_timing(seg, nseg, measured, out))
      return uart_timing(seg, nseg, nominal_bit, out);
  }
  return true;
}

}  // namespace esphome::dwin_tap
