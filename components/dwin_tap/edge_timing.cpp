#include "edge_timing.h"

#include "esphome/core/defines.h"

// Set by the component's to_code() when `edge_timing: true` (ESP32-S3 only):
// without it none of this, nor the two IDF drivers it needs, is built.
#ifdef USE_DWIN_TAP_EDGE_TIMING

#include <atomic>

#include "dwin_framer.h"
#include "esp_timer.h"

#include "driver/mcpwm_cap.h"
#include "driver/rmt_rx.h"
#include "esphome/core/log.h"
#include "esp_rom_sys.h"
#include "hal/mcpwm_ll.h"
#include "soc/mcpwm_struct.h"

namespace esphome::dwin_tap {

static const char *const TAG = "edge_timing";

static const uint32_t RMT_HZ = 10000000;                  // 0.1 us
static const float BIT_TICKS = RMT_HZ / 115200.0f;        // nominal, for sampling
static const uint32_t TICK_NS = 1000000000 / RMT_HZ;      // 100
static const uint32_t CAP_PER_TICK = 80000000 / RMT_HZ;   // 80 MHz counts per RMT tick
static const float CAP_NS = 12.5f;
// A frame ends when the line has been quiet this long. Requests come 5 ms
// apart at the closest, so a recording never runs into the next frame.
static const uint32_t IDLE_NS = 1500000;
static const size_t SYMBOLS = 256;  // the longest frame (a 38-byte status write) has under 200
static const uint8_t SLOTS = 6;


struct Slot {
  rmt_symbol_word_t sym[SYMBOLS];
  uint16_t n;
  uint32_t stamp;  // 80 MHz counter at the pin's last edge
  uint32_t age;    // 80 MHz counts from that edge to the interrupt
  int64_t us;      // system clock at the interrupt
};

struct Pin {
  rmt_channel_handle_t rmt{nullptr};
  mcpwm_cap_channel_handle_t cap{nullptr};
  int cap_idx{-1};
  Slot slots[SLOTS];
  std::atomic<uint8_t> head{0};  // the slot being recorded into (ISR)
  std::atomic<uint8_t> tail{0};  // the next slot to read (poll)
  std::atomic<uint32_t> overrun{0};
  std::atomic<uint32_t> rearm_fail{0};
};

static Pin pins[2];  // 0 = request, 1 = reply
// A third capture channel with no pin: a software capture on it reads the
// counter "now".
static mcpwm_cap_channel_handle_t now_cap = nullptr;
static int now_idx = -1;
static bool ticks_ready = false;
static mcpwm_cap_timer_handle_t cap_timer = nullptr;
static rmt_receive_config_t rx_cfg;

static bool on_done(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *ev, void *user) {
  Pin *p = static_cast<Pin *>(user);
  uint8_t head = p->head.load(std::memory_order_relaxed);
  Slot &s = p->slots[head];
  s.n = ev->num_symbols;
  // The pin's last edge, then the counter now. The recording ended because
  // the pin was quiet for IDLE_NS, so the two should be that far apart: if
  // they are closer, an edge came after the recording (a glitch the recorder
  // filtered out, or the next frame because this interrupt ran late) and the
  // stamp is not this frame's last edge. poll() checks.
  s.stamp = MCPWM0.cap_chn[p->cap_idx].capn_value;
  mcpwm_capture_channel_trigger_soft_catch(now_cap);
  s.age = MCPWM0.cap_chn[now_idx].capn_value - s.stamp;
  s.us = esp_timer_get_time();
  uint8_t next = (head + 1) % SLOTS;
  if (next != p->tail.load(std::memory_order_acquire)) {
    p->head.store(next, std::memory_order_release);
    head = next;
  } else {
    p->overrun.fetch_add(1, std::memory_order_relaxed);  // record over the same slot
  }
  if (rmt_receive(ch, p->slots[head].sym, sizeof(p->slots[head].sym), &rx_cfg) != ESP_OK)
    p->rearm_fail.fetch_add(1, std::memory_order_relaxed);
  return false;
}

static bool setup_pin(Pin &p, int gpio) {
  rmt_rx_channel_config_t rc = {};
  rc.gpio_num = (gpio_num_t) gpio;
  rc.clk_src = RMT_CLK_SRC_APB;
  rc.resolution_hz = RMT_HZ;
  rc.mem_block_symbols = 96;
  // Neither driver touches a pin's output side (the reply pin is driven by
  // the UART or the wire, the request pin by the isolator): they only switch
  // the input on and add a signal to it. io_loop_back must stay off: it
  // would turn the request pin into an output.
  if (rmt_new_rx_channel(&rc, &p.rmt) != ESP_OK)
    return false;
  rmt_rx_event_callbacks_t cbs = {};
  cbs.on_recv_done = on_done;
  if (rmt_rx_register_event_callbacks(p.rmt, &cbs, &p) != ESP_OK || rmt_enable(p.rmt) != ESP_OK)
    return false;
  mcpwm_capture_channel_config_t cc = {};
  cc.gpio_num = gpio;
  cc.prescale = 1;
  cc.flags.pos_edge = 1;
  cc.flags.neg_edge = 1;
  cc.flags.pull_up = 1;
  if (mcpwm_new_capture_channel(cap_timer, &cc, &p.cap) != ESP_OK || mcpwm_capture_channel_enable(p.cap) != ESP_OK)
    return false;
  return true;
}

// Which of the three hardware capture channels the driver gave this handle:
// a software capture changes exactly that one's register.
static int find_cap_idx(mcpwm_cap_channel_handle_t cap) {
  for (int tries = 0; tries < 5; tries++) {
    uint32_t before[3];
    for (int i = 0; i < 3; i++)
      before[i] = MCPWM0.cap_chn[i].capn_value;
    if (mcpwm_capture_channel_trigger_soft_catch(cap) != ESP_OK)
      return -1;
    int changed = -1, count = 0;
    for (int i = 0; i < 3; i++)
      if (MCPWM0.cap_chn[i].capn_value != before[i]) {
        changed = i;
        count++;
      }
    if (count == 1)
      return changed;  // more than one: a real edge came on another pin meanwhile, try again
  }
  return -1;
}

static void teardown() {
  for (Pin &p : pins) {
    if (p.rmt != nullptr) {
      rmt_disable(p.rmt);
      rmt_del_channel(p.rmt);
      p.rmt = nullptr;
    }
    if (p.cap != nullptr) {
      mcpwm_capture_channel_disable(p.cap);
      mcpwm_del_capture_channel(p.cap);
      p.cap = nullptr;
    }
  }
  if (now_cap != nullptr) {
    mcpwm_capture_channel_disable(now_cap);
    mcpwm_del_capture_channel(now_cap);
    now_cap = nullptr;
  }
  if (cap_timer != nullptr) {
    mcpwm_capture_timer_stop(cap_timer);
    mcpwm_capture_timer_disable(cap_timer);
    mcpwm_del_capture_timer(cap_timer);
    cap_timer = nullptr;
  }
}

bool EdgeTiming::setup(int request_pin, int reply_pin) {
  const char *why = nullptr;
  mcpwm_capture_timer_config_t tc = {};
  tc.group_id = 0;
  tc.clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT;
  uint32_t hz = 0;
  mcpwm_capture_channel_config_t nc = {};
  nc.gpio_num = -1;
  nc.prescale = 1;
  rx_cfg = {};
  rx_cfg.signal_range_min_ns = 1000;  // a bit is 8680 ns
  rx_cfg.signal_range_max_ns = IDLE_NS;
  if (mcpwm_new_capture_timer(&tc, &cap_timer) != ESP_OK)
    why = "no capture timer";
  else if (mcpwm_capture_timer_get_resolution(cap_timer, &hz) != ESP_OK || hz != 80000000)
    why = "the capture timer is not at 80 MHz";
  else if (!setup_pin(pins[0], request_pin) || !setup_pin(pins[1], reply_pin))
    why = "no receiver or capture channel for a pin";
  else if (mcpwm_new_capture_channel(cap_timer, &nc, &now_cap) != ESP_OK ||
           mcpwm_capture_channel_enable(now_cap) != ESP_OK)
    why = "no spare capture channel";
  else if (mcpwm_capture_timer_enable(cap_timer) != ESP_OK || mcpwm_capture_timer_start(cap_timer) != ESP_OK)
    why = "the capture timer did not start";
  if (why == nullptr) {
    pins[0].cap_idx = find_cap_idx(pins[0].cap);
    pins[1].cap_idx = find_cap_idx(pins[1].cap);
    now_idx = find_cap_idx(now_cap);
    if (pins[0].cap_idx < 0 || pins[1].cap_idx < 0 || now_idx < 0 || pins[0].cap_idx == pins[1].cap_idx ||
        now_idx == pins[0].cap_idx || now_idx == pins[1].cap_idx)
      why = "could not tell the capture channels apart";
  }
  if (why == nullptr) {
    // The counter has to be running: two readings a little apart differ.
    mcpwm_capture_channel_trigger_soft_catch(now_cap);
    uint32_t a = MCPWM0.cap_chn[now_idx].capn_value;
    esp_rom_delay_us(100);
    mcpwm_capture_channel_trigger_soft_catch(now_cap);
    uint32_t d = MCPWM0.cap_chn[now_idx].capn_value - a;
    if (d < 7000 || d > 40000)  // 100 us is 8000 counts
      why = "the capture counter does not count at 80 MHz";
  }
  if (why == nullptr) {
    // From here the interrupts run.
    for (Pin &p : pins)
      if (rmt_receive(p.rmt, p.slots[0].sym, sizeof(p.slots[0].sym), &rx_cfg) != ESP_OK)
        why = "recording did not start";
  }
  if (why == nullptr) {
    ticks_ready = true;
    this->running_ = true;
  }
  if (why != nullptr) {
    this->running_ = false;
    teardown();
    ESP_LOGE(TAG, "Edge timing off: %s", why);
    return false;
  }
  ESP_LOGI(TAG, "Edge timing on GPIO%d (request, capture %d) and GPIO%d (reply, capture %d)", request_pin,
           pins[0].cap_idx, reply_pin, pins[1].cap_idx);
  return true;
}

int64_t EdgeTiming::since_request_end_ns(uint8_t last_byte) const {
  if (!this->running_)
    return INT64_MIN;
  // The byte's last rising edge comes k+1 bits after its start edge, k the
  // highest low bit among start, d0..d7; the stop bit ends 10 bits after.
  int k = 0;
  for (int b = 7; b >= 0; b--)
    if (!(last_byte & (1 << b))) {
      k = b + 1;
      break;
    }
  float bit = this->req_bit_ > 8000 && this->req_bit_ < 9400 ? this->req_bit_ : 8680.6f;
  uint32_t edge = MCPWM0.cap_chn[pins[0].cap_idx].capn_value;
  mcpwm_capture_channel_trigger_soft_catch(now_cap);
  uint32_t now = MCPWM0.cap_chn[now_idx].capn_value;
  return (int64_t) ((uint32_t) (now - edge) * (double) CAP_NS) - (int64_t) ((9 - k) * bit);
}

int32_t IRAM_ATTR EdgeTiming::since_request_end_ticks(uint8_t last_byte) {
  if (!ticks_ready)
    return INT32_MAX;
  int k = 0;
  for (int b = 7; b >= 0; b--)
    if (!(last_byte & (1 << b))) {
      k = b + 1;
      break;
    }
  // The board's bit: 8586 ns = 687 counts.
  // Register accesses only: this runs with the flash cache off.
  uint32_t edge = MCPWM0.cap_chn[pins[0].cap_idx].capn_value;
  mcpwm_ll_trigger_soft_capture(&MCPWM0, now_idx);
  uint32_t now = MCPWM0.cap_chn[now_idx].capn_value;
  return (int32_t) (now - edge) - (9 - k) * 687;
}

void EdgeTiming::take_counts(uint32_t &bad, uint32_t &stale, uint32_t &overrun, uint32_t &unmatched, uint32_t &rearm) {
  bad = this->bad_;
  stale = this->stale_;
  unmatched = this->unmatched_;
  overrun = pins[0].overrun.exchange(0) + pins[1].overrun.exchange(0);
  rearm = pins[0].rearm_fail.exchange(0) + pins[1].rearm_fail.exchange(0);
  this->bad_ = 0;
  this->stale_ = 0;
  this->unmatched_ = 0;
}

// One whole frame: header, the length it declares, a good CRC.
bool EdgeTiming::frame_ok_(const UartTiming &t) const {
  if (t.n < 6 || t.bytes[0] != this->h0_ || t.bytes[1] != this->h1_ || t.bytes[2] != t.n - 3)
    return false;
  uint16_t want = t.bytes[t.n - 2] | (t.bytes[t.n - 1] << 8);
  return crc16_modbus(&t.bytes[3], t.n - 5) == want;
}

// The waiting request was a retry and got no reply we could measure: it
// still has to be reported.
void EdgeTiming::unanswered_(Exchange &out) {
  out = Exchange{};
  out.cls = this->req_cls_;
  out.req_len = this->req_len_;
  out.retry = true;
  out.answered = false;
  out.req_bit_ns = this->req_bit_;
  out.req_gap_ms = this->req_gap_ms_;
  out.ms = (uint32_t) (this->req_end_us_ / 1000);
}

bool EdgeTiming::poll(Exchange &out) {
  if (!this->running_)
    return false;
  static const uint32_t IDLE80 = IDLE_NS / 1000 * 80;
  for (;;) {
    // The recording whose frame ended first. (The two interrupts can run in
    // either order when both are waiting, so not by arrival.)
    int which = -1;
    int64_t best = 0;
    for (int i = 0; i < 2; i++) {
      uint8_t tail = pins[i].tail.load(std::memory_order_relaxed);
      if (tail == pins[i].head.load(std::memory_order_acquire))
        continue;
      const Slot &c = pins[i].slots[tail];
      int64_t ended = c.us - c.age / 80;
      if (which < 0 || ended < best) {
        which = i;
        best = ended;
      }
    }
    if (which < 0)
      return false;
    // A reply's recording arrives after its request's; with only a request
    // waiting and its reply possibly still being recorded, wait for it.
    if (which == 0) {
      uint8_t rt = pins[1].tail.load(std::memory_order_relaxed);
      bool reply_waiting = rt != pins[1].head.load(std::memory_order_acquire);
      if (!reply_waiting && esp_timer_get_time() - best < 20000)
        return false;
    }
    Pin &p = pins[which];
    uint8_t tail = p.tail.load(std::memory_order_relaxed);
    Slot &s = p.slots[tail];
    // Low, high, low, ... durations from the first start bit on.
    static uint32_t seg[2 * SYMBOLS];
    static UartTiming t;
    size_t n = 0;
    bool shape = s.n > 0 && s.n <= SYMBOLS && s.sym[0].level0 == 0;
    for (size_t i = 0; shape && i < s.n; i++) {
      seg[n++] = s.sym[i].duration0;
      if (s.sym[i].duration0 == 0)
        break;
      seg[n++] = s.sym[i].duration1;
      if (s.sym[i].duration1 == 0)
        break;
    }
    uint32_t stamp = s.stamp;
    // The interrupt comes IDLE_NS after the last edge, give or take its own
    // delay. Closer: an edge after the frame. Much later: it was held up.
    bool fresh = s.age + 4000 >= IDLE80 && s.age <= IDLE80 + 80 * 3000;
    int64_t ended_us = best;
    p.tail.store((tail + 1) % SLOTS, std::memory_order_release);
    bool ok = shape && uart_timing_fit(seg, n, BIT_TICKS, t) && this->frame_ok_(t);
    if (!ok)
      this->bad_++;
    else if (!fresh)
      this->stale_++;
    if (which == 0) {
      bool report = this->have_req_ && !this->req_matched_ && this->req_retry_;
      if (report)
        this->unanswered_(out);
      if (this->have_req_ && !this->req_matched_)
        this->unmatched_++;
      if (!ok || !fresh) {
        // A request we can't time: whatever reply follows has nothing to be
        // measured against.
        this->have_req_ = false;
        if (report)
          return true;
        continue;
      }
      uint8_t cls = Exchange::OTHER;
      if (t.bytes[3] == 0x83 && t.bytes[4] == 0x10 && t.bytes[5] == 0x00)
        cls = Exchange::POLL;
      else if (t.bytes[3] == 0x82 && t.bytes[4] == 0x10 && t.bytes[5] == 0x10)
        cls = Exchange::STATUS;
      uint32_t end80 = stamp + t.tail * CAP_PER_TICK;
      int64_t gap_us = this->have_req_ ? ended_us - this->req_end_us_ : INT64_MAX;
      // The counter is exact but wraps every 54 s; the system clock says
      // whether the two requests are close enough to use it.
      uint32_t gap_ms = gap_us < 30000000 ? (uint32_t) (end80 - this->req_end80_) / 80000 : UINT32_MAX;
      // The board sends a request again 200 ms after one that got no reply;
      // nothing else in its traffic has that spacing with the same request
      // twice running (key polls come 160 ms apart, status writes ~220 ms
      // with a poll between).
      this->req_retry_ = this->have_req_ && cls == this->req_cls_ && gap_ms >= 190 && gap_ms <= 210;
      this->req_cls_ = cls;
      this->req_len_ = t.n;
      this->req_end80_ = end80;
      this->req_end_us_ = ended_us;
      this->req_bit_ = t.bit * TICK_NS;
      this->req_gap_ms_ = gap_ms;
      this->have_req_ = true;
      this->req_matched_ = false;
      if (report)
        return true;
      continue;
    }
    if (!ok || !fresh)
      continue;
    // The reply to the waiting request: it starts after the request ends,
    // and the board gives up on a reply after 200 ms.
    int64_t after_us = ended_us - this->req_end_us_;
    if (!this->have_req_ || this->req_matched_ || after_us < 0 || after_us > 200000) {
      this->unmatched_++;
      continue;
    }
    uint32_t start80 = stamp - t.span * CAP_PER_TICK;
    int32_t lat80 = (int32_t) (start80 - this->req_end80_);
    this->req_matched_ = true;
    out = Exchange{};
    out.cls = this->req_cls_;
    out.req_len = this->req_len_;
    out.rep_len = t.n;
    out.gap_at = t.max_gap_at;
    out.retry = this->req_retry_;
    out.answered = true;
    out.lat_ns = (int32_t) (lat80 * CAP_NS);
    out.span_ns = t.span * TICK_NS;
    out.gap_ns = t.max_gap * (int32_t) TICK_NS;
    for (size_t i = 0; i < Exchange::GAPS; i++)
      out.gaps_100ns[i] = i < t.n ? t.gap[i] : 0;
    out.rep_bit_ns = t.bit * TICK_NS;
    out.req_bit_ns = this->req_bit_;
    out.req_gap_ms = this->req_gap_ms_;
    out.ms = (uint32_t) (this->req_end_us_ / 1000);
    return true;
  }
}

}  // namespace esphome::dwin_tap

#else

namespace esphome::dwin_tap {
bool EdgeTiming::setup(int, int) { return false; }
int64_t EdgeTiming::since_request_end_ns(uint8_t) const { return INT64_MIN; }
int32_t EdgeTiming::since_request_end_ticks(uint8_t) { return INT32_MAX; }
void EdgeTiming::take_counts(uint32_t &bad, uint32_t &stale, uint32_t &overrun, uint32_t &unmatched, uint32_t &rearm) {
  bad = stale = overrun = unmatched = rearm = 0;
}
bool EdgeTiming::poll(Exchange &) { return false; }
}  // namespace esphome::dwin_tap

#endif
