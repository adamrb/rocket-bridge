#include "dwin_tap.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <lwip/sockets.h>

#include "esp_cpu.h"
#include "esp_intr_alloc.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "fast_parser.h"
#include "driver/uart.h"
#include "esp_private/gpio.h"
#include "esp_rom_gpio.h"
#include "hal/uart_ll.h"
#include "soc/gpio_sig_map.h"
#include "soc/uart_periph.h"

#include "esphome/components/uart/uart_component_esp_idf.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::dwin_tap {

static const char *const TAG = "dwin_tap";
static const size_t MAX_OUT = 16 * 1024;
static const size_t READ_CHUNK = 128;
// The link task: above the main loop (priority 1) and on its core, below the
// Wi-Fi and timer tasks. It wakes every millisecond, so a reply waits at most
// that long plus the UART's own receive timeout, whatever the loop is doing.
namespace {
// The UART component keeps its pins to itself.
struct UartPins : uart::UARTComponent {
  static int tx(uart::UARTComponent *u) {
    InternalGPIOPin *p = u->*(&UartPins::tx_pin_);
    return p == nullptr ? -1 : p->get_pin();
  }
  static int rx(uart::UARTComponent *u) {
    InternalGPIOPin *p = u->*(&UartPins::rx_pin_);
    return p == nullptr ? -1 : p->get_pin();
  }
};
}  // namespace

static TaskHandle_t link_task_handle = nullptr;

// ---- the interrupt-level stand-in -------------------------------------------
// Once installed, the board line's UART belongs to fast_isr (ESPHome's driver
// for it is removed): every byte goes through it to the link task, and while
// `on` it answers the key poll and writes itself, at the moment the display
// would. See fast_parser.h.
static const size_t FAST_RING = 1024;         // entries: byte | FAST_ANSWERED
static const uint16_t FAST_ANSWERED = 0x100;  // on a frame's last byte: answered from the interrupt
static const uint16_t FAST_PRESSED = 0x200;   // ... with the reply that carried the armed key press
static const uint16_t VP_STATUS_BLOCK = 0x1010;  // the board's status write: changes nothing a key poll reply shows
static const int32_t FAST_MIN_TICKS = 15 * 80;  // answer 15 us after the request's stop bit ends (80 MHz counts)
static struct {
  bool installed{false};
  uart_dev_t *rx_hw{nullptr}, *tx_hw{nullptr};
  intr_handle_t intr{nullptr};
  FastParser parser;
  uint32_t gap_cycles{0}, last_cycles{0};
  // Set by the link task inside a critical section.
  volatile bool on{false};
  volatile uint8_t poll_len{0};
  volatile bool poll_pressed{false};
  // Counts what makes the prepared poll reply stale (a write other than the
  // status block, a press sent): the link task publishes a new one only if
  // nothing of the kind came since it last read the ring.
  volatile uint32_t gen{0};
  volatile bool lost{false};  // bytes were dropped: tell the link
  volatile int32_t max_ticks{0};
  uint8_t poll[32];
  uint8_t ack[8];
  uint16_t ring[FAST_RING];
  volatile uint32_t head{0}, tail{0};
  // For the "#fast" row; the link task takes and clears them in a critical section.
  volatile uint32_t answered{0}, late{0}, overflow{0}, dropped{0}, tx_bytes{0};
  volatile int32_t age_lo{INT32_MAX}, age_hi{INT32_MIN};
  volatile int64_t age_sum{0};
} fast;
static portMUX_TYPE fast_mux = portMUX_INITIALIZER_UNLOCKED;

static volatile int64_t stage_isr_us = 0;
static void IRAM_ATTR fast_isr(void *) {
  uart_dev_t *hw = fast.rx_hw;
  uint32_t status = uart_ll_get_intsts_mask(hw);
  // A byte with a bad stop bit somewhere in this lot: the CRC does not cover
  // stop bits, so answer nothing from it.
  bool clean = !(status & (UART_INTR_FRAM_ERR | UART_INTR_RXFIFO_OVF));
  uint32_t left = uart_ll_get_rxfifo_len(hw);
  while (left) {
    uint8_t b;
    uart_ll_read_rxfifo(hw, &b, 1);
    left--;
    // Bytes of one frame come back to back; after a pause a new one starts.
    uint32_t cycles = esp_cpu_get_cycle_count();
    if (cycles - fast.last_cycles > fast.gap_cycles)
      fast.parser.reset();
    fast.last_cycles = cycles;
    FastParser::Kind kind = fast.parser.feed(b);
    uint16_t entry = b;
    if (left == 0)
      left = uart_ll_get_rxfifo_len(hw);
    if (kind != FastParser::NONE)
      stage_isr_us = esp_timer_get_time();
    // A write that can change what a key poll reply says (the page): the
    // prepared reply is stale until the link task has seen the write.
    if (kind == FastParser::WRITE && fast.parser.vp() != VP_STATUS_BLOCK) {
      fast.poll_len = 0;
      fast.gen = fast.gen + 1;
    }
    // Only for the byte that just arrived: with more behind it we are late
    // or out of step. And only into an idle transmitter with nothing queued.
    if ((kind == FastParser::POLL || kind == FastParser::WRITE) && left == 0 && clean && fast.on &&
        uart_ll_is_tx_idle(fast.tx_hw)) {
      const uint8_t *out = kind == FastParser::WRITE ? fast.ack : fast.poll;
      uint32_t len = kind == FastParser::WRITE ? sizeof(fast.ack) : fast.poll_len;
      if (len) {
        int32_t age = EdgeTiming::since_request_end_ticks(b);
        // The interrupt comes before the request's stop bit is over. Not
        // before the board is listening: the display never answers earlier
        // than 4 us after it.
        for (int i = 0; age < FAST_MIN_TICKS && i < 2000; i++)
          age = EdgeTiming::since_request_end_ticks(b);
        if (age >= FAST_MIN_TICKS && age <= fast.max_ticks) {
          uart_ll_write_txfifo(fast.tx_hw, out, len);
          entry |= FAST_ANSWERED;
          if (kind == FastParser::POLL && fast.poll_pressed) {
            // A press goes out once.
            entry |= FAST_PRESSED;
            fast.poll_len = 0;
            fast.gen = fast.gen + 1;
          }
          fast.answered = fast.answered + 1;
          fast.tx_bytes = fast.tx_bytes + len;
          fast.age_sum = fast.age_sum + age;
          if (age < fast.age_lo)
            fast.age_lo = age;
          if (age > fast.age_hi)
            fast.age_hi = age;
        } else {
          fast.late = fast.late + 1;
        }
      }
    }
    uint32_t next = (fast.head + 1) % FAST_RING;
    if (next != fast.tail) {
      fast.ring[fast.head] = entry;
      fast.head = next;
    } else {
      fast.dropped = fast.dropped + 1;
      fast.lost = true;
    }
  }
  if (status & UART_INTR_RXFIFO_OVF) {
    uart_ll_rxfifo_rst(hw);
    fast.lost = true;
  }
  if (!clean) {
    fast.parser.reset();
    fast.overflow = fast.overflow + 1;
  }
  uart_ll_clr_intsts_mask(hw, status);
  BaseType_t woken = pdFALSE;
  if (link_task_handle != nullptr)
    vTaskNotifyGiveFromISR(link_task_handle, &woken);
  if (woken)
    portYIELD_FROM_ISR();
}

// Where the stand-in's reply time goes (diagnostic, "#stage" rows): the age
// of the board's request (since the end of its last stop bit) when the
// receive interrupt told us, when the link task woke, when it had read the
// bytes, when it decided to answer, and how long the send call took.
struct Stage {
  int32_t lo{INT32_MAX}, hi{INT32_MIN};
  int64_t sum{0};
  void add(int32_t v) {
    if (v < this->lo)
      this->lo = v;
    if (v > this->hi)
      this->hi = v;
    this->sum += v;
  }
};
static struct {
  Stage isr, wake, read, reply, send;
  uint32_t n{0};
} stages;
static int stage_board_port = -1;
static int64_t stage_wake_us = 0, stage_read_us = 0, stage_reply_us = 0;
static const UBaseType_t LINK_TASK_PRIORITY = 10;
static const BaseType_t LINK_TASK_CORE = 1;
static const uint32_t LINK_TASK_STACK = 8192;
// Events waiting for loop(): about 4 per board poll (every ~160 ms), so this
// covers a loop that stalls for a couple of seconds.
static const UBaseType_t LINK_EVENTS = 64;
// The board polls every ~160 ms, so a reply later than that has missed its
// poll anyway.
static const uint32_t MAX_TEST_DELAY_US = 200000;
static const uint32_t MAX_TEST_MUTE_MS = 10000;
static const uint32_t MAX_REVIVE_BREAK_MS = 200;
// Rows kept from start-up until the first client connects (the recorder takes
// a few seconds to come back after a restart): what the board was doing while
// nobody answered it, and how it took up again.
static const size_t BOOT_KEEP = 8 * 1024;

void DwinTap::add_line(uart::UARTComponent *parent, const std::string &label) {
  Line line;
  line.uart = parent;
  line.label = label;
  this->lines_.push_back(line);
}

void DwinTap::set_steam_taint_(bool tainted) {
  if (tainted == this->steam_1014_tainted_)
    return;
  this->steam_1014_tainted_ = tainted;
  this->taint_pref_.save(&this->steam_1014_tainted_);
}

void DwinTap::setup() {
  this->taint_pref_ = global_preferences->make_preference<bool>(fnv1_hash("dwin_tap_steam_taint"));
  if (!this->taint_pref_.load(&this->steam_1014_tainted_))
    this->steam_1014_tainted_ = false;
  this->cal_pref_ = global_preferences->make_preference<decltype(this->cal_)>(fnv1_hash("dwin_tap_calendar"));
  if (!this->cal_pref_.load(&this->cal_)) {
    for (auto &c : this->cal_)
      c.known = false;
  }
  this->link_.set_header(this->h0_, this->h1_);
  for (auto &line : this->lines_) {
    line.framer.set_header(this->h0_, this->h1_);
    if (line.relay && this->display_line_ == nullptr)
      this->display_line_ = &line;
    else if (!line.relay && this->board_line_ == nullptr)
      this->board_line_ = &line;
  }
  if (this->display_line_ != nullptr) {
    // Inline: the link runs in its own task and owns both lines' UARTs from
    // here on. loop() only sees what it reports.
    this->display_line_->in_task = true;
    if (this->board_line_ != nullptr)
      this->board_line_->in_task = true;
    this->link_.set_has_board(this->board_line_ != nullptr);
    this->link_lock_ = xSemaphoreCreateMutex();
    this->events_ = xQueueCreate(LINK_EVENTS, sizeof(LinkEvent));
    if (this->link_lock_ == nullptr || this->events_ == nullptr ||
        xTaskCreatePinnedToCore(link_task_trampoline_, "dwin_link", LINK_TASK_STACK, this, LINK_TASK_PRIORITY,
                                &this->task_, LINK_TASK_CORE) != pdPASS) {
      ESP_LOGE(TAG, "Could not start the link task");
      this->mark_failed();
      return;
    }
    // Keeps the events (and so the entities and the job logic) current.
    this->high_freq_.start();
    if (this->timing_on_ && this->board_line_ != nullptr) {
      int req = UartPins::rx(this->board_line_->uart), rep = UartPins::tx(this->display_line_->uart);
      this->timing_.set_header(this->h0_, this->h1_);
      if (req < 0 || rep < 0 || !this->timing_.setup(req, rep))
        ESP_LOGW(TAG, "Edge timing is not running");
    }
  }
  this->open_listener_();
  this->set_interval("listener_retry", 10000, [this]() {
    if (this->listen_fd_ < 0)
      this->open_listener_();
  });
  this->set_interval("counters", 10000, [this]() { this->publish_counters_(); });
  this->set_interval("relay_stats", 10000, [this]() { this->report_stats_(); });
  // Keeps an idle connection visibly alive (machine off = no serial bytes),
  // so the recorder can tell silence from a dead link without reconnecting.
  this->set_interval("tick", 30000, [this]() {
    char tick[32];
    int n = snprintf(tick, sizeof(tick), "#tick %u\n", (unsigned) millis());
    this->queue_(tick, n);
  });
}

void DwinTap::open_listener_() {
  int fd = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (fd < 0) {
    ESP_LOGE(TAG, "socket() failed: errno %d", errno);
    // Capture is optional; the relay must keep running. setup() retries
    // every 10 s.
    return;
  }
  int one = 1;
  lwip_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  struct sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(this->port_);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  if (lwip_bind(fd, (struct sockaddr *) &addr, sizeof(addr)) != 0 || lwip_listen(fd, 1) != 0) {
    ESP_LOGE(TAG, "bind/listen on %u failed: errno %d", this->port_, errno);
    lwip_close(fd);
    // Capture is optional; the relay must keep running. setup() retries
    // every 10 s.
    return;
  }
  lwip_fcntl(fd, F_SETFL, lwip_fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
  this->listen_fd_ = fd;
}

void DwinTap::accept_client_() {
  struct sockaddr_in peer {};
  socklen_t peer_len = sizeof(peer);
  int fd = lwip_accept(this->listen_fd_, (struct sockaddr *) &peer, &peer_len);
  if (fd < 0)
    return;
  if (this->client_fd_ >= 0) {
    // One client at a time; the newest one wins (a recorder that reconnects
    // after a network blip shouldn't be locked out by its own dead socket).
    this->close_client_();
  }
  lwip_fcntl(fd, F_SETFL, lwip_fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
  int one = 1;
  lwip_setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  this->client_fd_ = fd;
  this->out_.clear();
  char hello[128];
  // reset: why the chip last started (esp_reset_reason: 1 power-on, 3 software such as an OTA, 4 panic,
  // 5/6/7 watchdogs, 9 brownout).
  int n = snprintf(hello, sizeof(hello), "# dwin_tap hello millis=%u reset=%d header=%02X%02X lines=",
                   (unsigned) millis(), (int) esp_reset_reason(), this->h0_, this->h1_);
  this->queue_(hello, n);
  for (size_t i = 0; i < this->lines_.size(); i++) {
    if (i)
      this->queue_(",", 1);
    this->queue_(this->lines_[i].label.data(), this->lines_[i].label.size());
  }
  this->queue_("\n", 1);
  if (!this->had_client_) {
    // Rows have their own device time, so they still line up after the fact.
    this->had_client_ = true;
    char mark[64];
    n = snprintf(mark, sizeof(mark), "#boot begin bytes=%u%s\n", (unsigned) this->boot_.size(),
                 this->boot_full_ ? " (cut short)" : "");
    this->queue_(mark, n);
    this->queue_(this->boot_.data(), this->boot_.size());
    static const char END[] = "#boot end\n";
    this->queue_(END, sizeof(END) - 1);
    std::string().swap(this->boot_);
  }
  ESP_LOGI(TAG, "Client connected from %s", inet_ntoa(peer.sin_addr));
}

void DwinTap::close_client_() {
  if (this->client_fd_ >= 0)
    lwip_close(this->client_fd_);
  this->client_fd_ = -1;
  this->out_.clear();
}

void DwinTap::queue_(const char *data, size_t len) {
  if (this->client_fd_ < 0) {
    if (this->keeping_boot_()) {
      if (this->boot_.size() + len <= BOOT_KEEP)
        this->boot_.append(data, len);
      else
        this->boot_full_ = true;
    }
    return;
  }
  if (this->out_.size() + len > MAX_OUT) {
    this->dropped_ += len;
    return;
  }
  this->out_.append(data, len);
}

void DwinTap::flush_() {
  if (this->client_fd_ < 0 || this->out_.empty())
    return;
  ssize_t sent = lwip_send(this->client_fd_, this->out_.data(), this->out_.size(), 0);
  if (sent > 0) {
    this->out_.erase(0, sent);
  } else if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
    ESP_LOGW(TAG, "Client send failed (errno %d), closing", errno);
    this->close_client_();
  }
}

void DwinTap::loop() {
  uint32_t loop_now = micros();
  if (this->last_loop_us_ && loop_now - this->last_loop_us_ > this->max_loop_gap_us_)
    this->max_loop_gap_us_ = loop_now - this->last_loop_us_;
  this->last_loop_us_ = loop_now;
  if (this->listen_fd_ >= 0)
    this->accept_client_();

  if (this->client_fd_ >= 0) {
    // The client never needs to talk; drain whatever it sends and notice EOF.
    char sink[32];
    ssize_t r = lwip_recv(this->client_fd_, sink, sizeof(sink), 0);
    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
      ESP_LOGI(TAG, "Client disconnected");
      this->close_client_();
    }
  }

  this->timing_loop_();

  // What the link task saw since the last pass.
  if (this->events_ != nullptr) {
    static LinkEvent ev;  // 264 bytes: kept off the loop task's stack
    while (xQueueReceive(this->events_, &ev, 0) == pdTRUE) {
      switch (ev.kind) {
        case LinkEvent::BOARD_BYTES:
          this->observe_bytes_(*this->board_line_, ev.data, ev.len, ev.ms);
          break;
        case LinkEvent::DISPLAY_BYTES:
          // An ignored display's frame may be cut where the link started or
          // stopped ignoring it: the two kinds never share a frame.
          if ((ev.note != 0) != this->display_ignored_) {
            this->display_ignored_ = ev.note != 0;
            this->display_line_->framer.clear();
          }
          if (this->display_ignored_)
            this->display_ignored_ms_ = millis();
          this->observe_bytes_(*this->display_line_, ev.data, ev.len, ev.ms, this->display_ignored_);
          break;
        case LinkEvent::SEEN:
          // What the display would have said, so the page and the job logic
          // carry on exactly as with a real display.
          this->vps_.on_frame(ev.data, ev.len, ev.ms);
          break;
        case LinkEvent::NOTE:
          this->on_note_(ev.note, ev.data, ev.len, ev.ms);
          break;
      }
    }
  }
  uint32_t lost = this->events_dropped_.load(std::memory_order_relaxed);
  if (lost != this->seen_dropped_) {
    // loop() stalled long enough for the queue to fill, so it missed traffic.
    // The link itself kept answering the board; only this side's picture is
    // incomplete. A missed settings write or touch would otherwise look like
    // "nothing happened", so stop any job and forget what was known: the
    // entities read unknown until the board sends each value again.
    ESP_LOGW(TAG, "Missed %u link events: forgetting the decoded state", (unsigned) (lost - this->seen_dropped_));
    this->seen_dropped_ = lost;
    this->machine_.abort("missed traffic from the machine", this->vps_, millis(), [this](uint16_t key, uint16_t page, uint16_t claim) {
      if (key == 0)
        this->cancel_press();
      else
        this->press_key(key, page, 1, claim);
    });
    this->vps_.forget();
    // A missed clock or calendar screen would leave its numbers in 1014
    // looking like the steam setpoint: not trusted until the settings block
    // agrees with it again.
    this->set_steam_taint_(true);
    // And everything worked out from it: a missed calendar edit or boiler
    // switch would otherwise live on in these, the calendar across restarts.
    this->machine_.forget_learned();
    this->boiler_page_state_ = -1;
    for (auto &c : this->cal_)
      c.known = false;
    this->cal_pref_.save(&this->cal_);
    for (auto &line : this->lines_)
      line.framer.clear();
    static const char MSG[] = "#lost events: state forgotten\n";
    this->queue_(MSG, sizeof(MSG) - 1);
  }
  // Lines the link doesn't own (plain taps) are read here.
  uint8_t chunk[READ_CHUNK];
  for (auto &line : this->lines_) {
    if (line.in_task)
      continue;
    size_t avail = line.uart->available();
    while (avail > 0) {
      size_t n = avail < READ_CHUNK ? avail : READ_CHUNK;
      if (!line.uart->read_array(chunk, n))
        break;
      avail -= n;
      this->observe_bytes_(line, chunk, n, millis());
    }
  }
  this->machine_.tick(this->vps_, millis(), [this](uint16_t key, uint16_t page, uint16_t claim) {
    if (key == 0)
      this->cancel_press();
    else
      this->press_key(key, page, 1, claim);
  });
  if (this->machine_.result() != this->reported_result_) {
    this->reported_result_ = this->machine_.result();
    ESP_LOGI(TAG, "Job: %s", this->reported_result_.c_str());
    std::string msg = "#job " + this->reported_result_ + "\n";
    this->queue_(msg.data(), msg.size());
  }
  this->flush_();
}

void DwinTap::observe_bytes_(Line &line, const uint8_t *data, size_t n, uint32_t ms, bool ignored) {
  line.bytes += n;
  // Ignored: bytes of a display the link is not listening to (see
  // LinkEvent::DISPLAY_UNSET). They go into the capture under their own
  // label and are not decoded, so the page and the entities stay the board's.
  if (!ignored)
    for (size_t i = 0; i < n; i++)
      line.framer.feed(data[i], line.good, line.bad,
                       [this, &line, ms](const uint8_t *f, size_t len) { this->on_frame_(line, f, len, ms); });
  if (this->client_fd_ < 0 && !this->keeping_boot_())
    return;
  // label + millis + hex + separators
  char text[32 + 12 + LINK_DATA_MAX * 2 + 4];
  int len = snprintf(text, sizeof(text), "%.15s%s %u ", line.label.c_str(), ignored ? "_ignored" : "", (unsigned) ms);
  static const char HEX_DIGITS[] = "0123456789ABCDEF";
  for (size_t i = 0; i < n; i++) {
    text[len++] = HEX_DIGITS[data[i] >> 4];
    text[len++] = HEX_DIGITS[data[i] & 0x0F];
  }
  text[len++] = '\n';
  this->queue_(text, len);
}

void DwinTap::on_note_(uint8_t note, const uint8_t *data, size_t len, uint32_t ms) {
  const char *label = this->display_line_->label.c_str();
  char msg[64];
  int n = 0;
  switch (note) {
    case LinkEvent::STANDIN_ON:
      ESP_LOGW(TAG, "Display is silent while the board polls: answering in its place");
      n = snprintf(msg, sizeof(msg), "#standin on\n");
      break;
    case LinkEvent::DISPLAY_UNSET:
      ESP_LOGW(TAG, "A display was plugged in with the machine on. It is not set up until the machine is "
                    "power cycled: still answering in its place");
      n = snprintf(msg, sizeof(msg), "#standin kept: the display is not set up (page 0)\n");
      break;
    case LinkEvent::REINIT_WAIT:
      ESP_LOGW(TAG, "Not answering the board for a moment, so that it starts the display over");
      n = snprintf(msg, sizeof(msg), "#display reinit: silent until the board starts over\n");
      break;
    case LinkEvent::REINIT_DONE:
      ESP_LOGI(TAG, "The board is starting the display over: handing the line to the display");
      n = snprintf(msg, sizeof(msg), "#display reinit: board started over\n");
      break;
    case LinkEvent::REINIT_FAILED:
      ESP_LOGW(TAG, "The board did not start the display over: answering in its place again");
      n = snprintf(msg, sizeof(msg), "#display reinit: gave up\n");
      break;
    case LinkEvent::DISPLAY_SET:
      ESP_LOGI(TAG, "The display reports a page again");
      n = snprintf(msg, sizeof(msg), "#standin: the display is set up again\n");
      break;
    case LinkEvent::STANDIN_OFF:
      ESP_LOGI(TAG, "Handed back to the display: stand-in off");
      n = snprintf(msg, sizeof(msg), "#standin off\n");
      break;
    case LinkEvent::STANDIN_OFF_BOARD_QUIET:
      ESP_LOGI(TAG, "Board went quiet: stand-in off");
      n = snprintf(msg, sizeof(msg), "#standin off (board quiet)\n");
      break;
    case LinkEvent::HANDOVER:
      ESP_LOGI(TAG, "Display is talking again: handing back at the board's next request");
      break;
    case LinkEvent::HANDOVER_LOST:
      ESP_LOGW(TAG, "Display went quiet during handover: answering in its place again");
      break;
    case LinkEvent::INJECT_SENT:
      ESP_LOGI(TAG, "Key press sent on %s", label);
      n = snprintf(msg, sizeof(msg), "#inject sent %s\n", label);
      break;
    case LinkEvent::INJECT_CANCELLED:
      ESP_LOGW(TAG, "Key press cancelled on %s: display is on another page", label);
      n = snprintf(msg, sizeof(msg), "#inject cancelled %s (wrong page)\n", label);
      break;
    case LinkEvent::INJECT_EXPIRED:
      ESP_LOGW(TAG, "Key press on %s expired without a poll from the expected page", label);
      n = snprintf(msg, sizeof(msg), "#inject expired\n");
      break;
    case LinkEvent::FORCE_ENDED:
      ESP_LOGI(TAG, "Key pressed on the display: forced stand-in test ended");
      n = snprintf(msg, sizeof(msg), "#test force_standin=0 (key on the display)\n");
      break;
    case LinkEvent::BOARD_REPEAT:
      ESP_LOGW(TAG, "The board is repeating a frame: it missed a reply");
      this->queue_diag_("repeat", data, len, ms);
      break;
    case LinkEvent::BOARD_STUCK:
      ESP_LOGE(TAG, "The board keeps repeating one frame: it hears nothing from this side");
      this->queue_diag_("stuck", data, len, ms);
      break;
    case LinkEvent::BOARD_UNSTUCK:
      ESP_LOGI(TAG, "The board moved on");
      this->queue_diag_("unstuck", data, len, ms);
      break;
  }
  if (n > 0)
    this->queue_(msg, n);
}

void DwinTap::queue_diag_(const char *what, const uint8_t *data, size_t len, uint32_t at_ms) {
  // The link's state when it happened, carried in the note.
  Link::Diag d{};
  if (len == sizeof(d))
    memcpy(&d, data, sizeof(d));
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  uint32_t tx = this->tx_bytes_;
  xSemaphoreGive(this->link_lock_);
  char hex[2 * sizeof(d.frame) + 1];
  static const char HEX_DIGITS[] = "0123456789ABCDEF";
  for (uint8_t i = 0; i < d.frame_len; i++) {
    hex[2 * i] = HEX_DIGITS[d.frame[i] >> 4];
    hex[2 * i + 1] = HEX_DIGITS[d.frame[i] & 0x0F];
  }
  hex[2 * d.frame_len] = 0;
  // Ages in ms, -1 = never. reply_age below board_gap means the frame before
  // this one was answered and the board repeated it all the same.
  auto ms = [](uint32_t us) { return us == UINT32_MAX ? -1 : (int) (us / 1000); };
  char msg[224];
  int n = snprintf(msg, sizeof(msg),
                   "#board %s millis=%u n=%u frame=%s board_gap_ms=%d reply_age_ms=%d display_age_ms=%d standin=%u "
                   "pending=%u held=%u tx_total=%u test_delay_us=%u\n",
                   what, (unsigned) at_ms, (unsigned) d.repeat, hex, ms(d.board_gap_us), ms(d.reply_age_us),
                   ms(d.display_age_us), (unsigned) d.standin, (unsigned) d.pending, (unsigned) d.held, (unsigned) tx,
                   (unsigned) this->test_delay_us_.load(std::memory_order_relaxed));
  if (n >= (int) sizeof(msg))
    n = sizeof(msg) - 1;
  this->queue_(msg, n);
}

bool DwinTap::board_stuck() {
  if (this->link_lock_ == nullptr)
    return false;
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  bool stuck = this->link_.board_stuck();
  xSemaphoreGive(this->link_lock_);
  return stuck;
}

// ---- the link task --------------------------------------------------------
void DwinTap::link_task_trampoline_(void *self) { static_cast<DwinTap *>(self)->link_task_(); }

void DwinTap::link_task_() {
  uint8_t chunk[READ_CHUNK];
  // Wake on received bytes instead of once a tick (this replaces ESPHome's
  // own callback on these two ports, which only wakes the main loop).
  link_task_handle = xTaskGetCurrentTaskHandle();
  if (this->board_line_ != nullptr)
    stage_board_port = static_cast<uart::IDFUARTComponent *>(this->board_line_->uart)->get_hw_serial_number();
  for (Line *line : {this->board_line_, this->display_line_})
    if (line != nullptr)
      uart_set_select_notif_callback(
          (uart_port_t) static_cast<uart::IDFUARTComponent *>(line->uart)->get_hw_serial_number(), rx_notify_);
  uint64_t last = esp_timer_get_time();
  for (;;) {
    xSemaphoreTake(this->link_lock_, portMAX_DELAY);
    uint64_t now = esp_timer_get_time();
    stage_wake_us = now;
    if (now - last > this->max_task_gap_us_)
      this->max_task_gap_us_ = now - last;
    last = now;
    if (!fast.installed && !this->fast_failed_ && this->board_line_ != nullptr && this->timing_.running())
      this->fast_install_();
    // Board first, then display: a reply is never looked at before the
    // request it answers.
    uint32_t fast_gen = fast.gen;  // before the ring is read
    if (fast.lost) {
      portENTER_CRITICAL(&fast_mux);
      fast.lost = false;
      portEXIT_CRITICAL(&fast_mux);
      this->link_.board_lost();
    }
    if (this->board_line_ != nullptr) {
      bool answered, pressed;
      size_t n;
      while ((n = this->read_board_(chunk, READ_CHUNK, answered, pressed)) > 0) {
        stage_read_us = esp_timer_get_time();
        this->link_.board_bytes(*this, chunk, n, millis(), answered, pressed);
      }
    }
    {
      Line *line = this->display_line_;
      size_t avail = line->uart->available();
      while (avail > 0) {
        size_t n = avail < READ_CHUNK ? avail : READ_CHUNK;
        if (!line->uart->read_array(chunk, n))
          break;
        avail -= n;
        if (this->wired_)
          this->wire_bytes_ += n;
        this->link_.display_bytes(*this, chunk, n, millis());
      }
    }
    this->link_.tick(*this, millis());
    this->flush_pending_if_whole_();
    this->update_wire_();
    this->fast_update_(fast_gen);
    xSemaphoreGive(this->link_lock_);
    // Until a byte arrives on either line (the UART interrupt wakes us), or
    // one tick for the timeouts.
    ulTaskNotifyTake(pdTRUE, 1);
  }
}

// Link task, link_lock_ held. Takes the board line's UART away from the
// ESPHome driver and gives it to fast_isr.
void DwinTap::fast_install_() {
#ifdef CONFIG_IDF_TARGET_ESP32S3
  auto *b_uart = static_cast<uart::IDFUARTComponent *>(this->board_line_->uart);
  auto *d_uart = static_cast<uart::IDFUARTComponent *>(this->display_line_->uart);
  uart_port_t num = (uart_port_t) b_uart->get_hw_serial_number();
  int rx = UartPins::rx(this->board_line_->uart);
  if (rx < 0) {
    this->fast_failed_ = true;
    return;
  }
  uart_set_select_notif_callback(num, nullptr);
  uart_driver_delete(num);
  uart_config_t cfg = {};
  cfg.baud_rate = (int) b_uart->get_baud_rate();
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_DISABLE;
  cfg.stop_bits = UART_STOP_BITS_1;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_DEFAULT;
  fast.rx_hw = UART_LL_GET_HW(num);
  fast.tx_hw = UART_LL_GET_HW((uart_port_t) d_uart->get_hw_serial_number());
  fast.parser.h0 = this->h0_;
  fast.parser.h1 = this->h1_;
  fast.parser.key_vp = this->fast_key_vp_;
  fast.gap_cycles = esp_rom_get_cpu_ticks_per_us() * 2000;
  const uint8_t ok[] = {0x82, 0x4F, 0x4B};
  fast.ack[0] = this->h0_;
  fast.ack[1] = this->h1_;
  fast.ack[2] = sizeof(ok) + 2;
  memcpy(fast.ack + 3, ok, sizeof(ok));
  uint16_t crc = crc16_modbus(ok, sizeof(ok));
  fast.ack[6] = crc & 0xFF;
  fast.ack[7] = crc >> 8;
  bool ok_setup = uart_param_config(num, &cfg) == ESP_OK &&
                  uart_set_pin(num, UART_PIN_NO_CHANGE, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK;
  if (ok_setup) {
    uart_ll_disable_intr_mask(fast.rx_hw, UART_LL_INTR_MASK);
    uart_ll_set_rxfifo_full_thr(fast.rx_hw, 1);
    uart_ll_rxfifo_rst(fast.rx_hw);
    uart_ll_clr_intsts_mask(fast.rx_hw, UART_LL_INTR_MASK);
    // Allocated here, so it runs on the link task's core (not the radio's).
    // IRAM: it keeps answering while the flash is being written (everything
    // it calls is inline or in RAM).
    ok_setup = esp_intr_alloc(uart_periph_signal[num].irq, ESP_INTR_FLAG_LEVEL3 | ESP_INTR_FLAG_IRAM, fast_isr,
                              nullptr, &fast.intr) == ESP_OK;
  }
  if (!ok_setup) {
    // Back to the UART driver, as before.
    this->fast_failed_ = true;
    b_uart->load_settings(false);
    uart_set_select_notif_callback(num, rx_notify_);
    static const char MSG[] = "#fast install failed: the link task answers\n";
    this->queue_(MSG, sizeof(MSG) - 1);
    return;
  }
  fast.installed = true;
  uart_ll_ena_intr_mask(fast.rx_hw, UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_OVF | UART_INTR_FRAM_ERR);
  static const char MSG[] = "#fast installed\n";
  this->queue_(MSG, sizeof(MSG) - 1);
#endif
}

// Link task, link_lock_ held, once a pass: what the interrupt may answer.
void DwinTap::fast_update_(uint32_t gen) {
  if (!fast.installed)
    return;
  bool pressed = false;
  uint8_t poll[LINK_DATA_MAX];
  bool on = this->fast_wanted_.load(std::memory_order_relaxed) && this->link_.standin_answers() &&
            this->test_delay_us_.load(std::memory_order_relaxed) == 0 &&
            this->standin_min_us_.load(std::memory_order_relaxed) == 0 &&
            (uint64_t) esp_timer_get_time() >= this->mute_until_us_.load(std::memory_order_relaxed);
  size_t n = on ? this->link_.peek_poll_reply(poll, pressed) : 0;
  if (n > sizeof(fast.poll))
    n = 0;
  int32_t max_ticks = (int32_t) this->standin_max_us_.load(std::memory_order_relaxed) * 80;
  if (!on && !fast.on)
    return;
  portENTER_CRITICAL(&fast_mux);
  fast.on = on;
  fast.max_ticks = max_ticks;
  if (fast.gen != gen) {
    // Something the link task has not read yet made this reply stale. The
    // interrupt has woken the task: the next pass publishes.
    fast.poll_len = 0;
  } else {
    fast.poll_len = n;
    fast.poll_pressed = pressed;
    memcpy(fast.poll, poll, n);
  }
  portEXIT_CRITICAL(&fast_mux);
}

// The board line's bytes: from the interrupt's ring once it is installed
// (stops after a frame the interrupt answered, so the link can be told),
// else from the UART driver.
size_t DwinTap::read_board_(uint8_t *chunk, size_t max, bool &answered, bool &pressed) {
  answered = pressed = false;
  if (!fast.installed) {
    size_t avail = this->board_line_->uart->available();
    size_t n = avail < max ? avail : max;
    if (n == 0 || !this->board_line_->uart->read_array(chunk, n))
      return 0;
    return n;
  }
  size_t n = 0;
  while (n < max && fast.tail != fast.head) {
    uint16_t entry = fast.ring[fast.tail];
    fast.tail = (fast.tail + 1) % FAST_RING;
    chunk[n++] = entry & 0xFF;
    if (entry & FAST_ANSWERED) {
      answered = true;
      pressed = entry & FAST_PRESSED;
      break;
    }
  }
  return n;
}

// ---- wire mode ------------------------------------------------------------

void DwinTap::wire_set_(bool on) {
#ifdef CONFIG_IDF_TARGET_ESP32S3
  auto *uart = static_cast<uart::IDFUARTComponent *>(this->display_line_->uart);
  uart_port_t num = (uart_port_t) uart->get_hw_serial_number();
  // Through the matrix either way, also on a pin the UART could reach
  // directly.
  gpio_func_sel((gpio_num_t) this->wire_tx_pin_, PIN_FUNC_GPIO);
  if (on) {
    // The RX pin keeps feeding the UART as well: an input can go to any
    // number of signals. SIG_IN_FUNC212 is one of the matrix's spare
    // signals that exist only to join an input to an output.
    esp_rom_gpio_connect_in_signal(this->wire_rx_pin_, SIG_IN_FUNC212_IDX, false);
    esp_rom_gpio_connect_out_signal(this->wire_tx_pin_, SIG_IN_FUNC212_IDX, false, false);
  } else {
    esp_rom_gpio_connect_out_signal(this->wire_tx_pin_, UART_PERIPH_SIGNAL(num, SOC_UART_TX_PIN_IDX), false, false);
  }
  this->wired_ = on;
  this->wired_now_.store(on, std::memory_order_relaxed);
  this->link_.set_wired(on);
  this->wire_switches_++;
#endif
}

// Link task, link_lock_ held, once a pass.
void DwinTap::update_wire_() {
#ifdef CONFIG_IDF_TARGET_ESP32S3
  if (this->wire_failed_)
    return;
  if (this->wire_tx_pin_ < 0) {
    if (!this->wire_wanted_.load(std::memory_order_relaxed))
      return;
    this->wire_rx_pin_ = UartPins::rx(this->display_line_->uart);
    this->wire_tx_pin_ = UartPins::tx(this->display_line_->uart);
    if (this->wire_rx_pin_ < 0 || this->wire_tx_pin_ < 0 || this->board_line_ == nullptr) {
      this->wire_tx_pin_ = -1;
      this->wire_failed_ = true;
      return;
    }
  }
  uint64_t now = esp_timer_get_time();
  // The board sent one frame three times: it missed two replies that went by
  // wire. Give it the UART's copy for a while (the board gives up on the
  // display after ten).
  bool fallback = this->wire_fallback_.load(std::memory_order_relaxed);
  if (fallback && this->wired_ && this->link_.repeat() >= Link::REPEAT_NOTE && now >= this->wire_holdoff_until_us_) {
    this->wire_holdoff_until_us_ = now + WIRE_HOLDOFF_US;
    this->wire_fallbacks_++;
  }
  if (!fallback)
    this->wire_holdoff_until_us_ = 0;
  bool want = this->wire_wanted_.load(std::memory_order_relaxed) &&
              (!fallback || (now >= this->wire_holdoff_until_us_ && this->link_.repeat() < Link::REPEAT_NOTE)) &&
              this->link_.standin() == Link::Standin::OFF &&
              this->link_.pending() == 0 && this->test_delay_us_.load(std::memory_order_relaxed) == 0 &&
              now >= this->mute_until_us_.load(std::memory_order_relaxed);
  if (want == this->wired_)
    return;
  // The pin changes hands only when no reply can be on the line. The display
  // speaks only when asked, and its reply is over within a few ms of the
  // request. So: the board's last request is old enough for its reply to be
  // through, no new request has started (one takes 0.8 ms to arrive, and the
  // switch below takes microseconds), and nothing of a display frame is
  // read, waiting or coming in. The hardware is looked at before the driver:
  // a byte the receive interrupt moves from the FIFO to the driver between
  // the two looks is then seen in one of them.
  auto *d_uart = static_cast<uart::IDFUARTComponent *>(this->display_line_->uart);
  auto *b_uart = static_cast<uart::IDFUARTComponent *>(this->board_line_->uart);
  uart_dev_t *d_hw = UART_LL_GET_HW((uart_port_t) d_uart->get_hw_serial_number());
  uart_dev_t *b_hw = UART_LL_GET_HW((uart_port_t) b_uart->get_hw_serial_number());
  if (this->link_.board_age_us(*this) < WIRE_QUIET_US || this->link_.display_mid_frame(*this))
    return;
  // To the wire only once the UART's last reply is fully out.
  if (want && !uart_ll_is_tx_idle(d_hw))
    return;
  static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
  auto hw_quiet = [b_hw, d_hw]() {
    return b_hw->fsm_status.st_urx_out == 0 && uart_ll_get_rxfifo_len(b_hw) == 0 &&
           d_hw->fsm_status.st_urx_out == 0 && uart_ll_get_rxfifo_len(d_hw) == 0;
  };
  portENTER_CRITICAL(&mux);
  uint64_t looked = esp_timer_get_time();
  bool quiet = hw_quiet();
  portEXIT_CRITICAL(&mux);
  if (!quiet || (fast.installed ? fast.head != fast.tail : b_uart->available() != 0) || d_uart->available() != 0)
    return;
  // Again with interrupts off, right before the switch. A byte that started
  // since the first look shows in the receiver or its FIFO, unless the
  // receive interrupt has already moved it to the driver: that takes a whole
  // byte plus the receiver's idle timeout (0.26 ms), so it can only have
  // happened if this task was held up in between. Then: not this pass.
  portENTER_CRITICAL(&mux);
  if (hw_quiet() && (uint64_t) esp_timer_get_time() - looked < WIRE_LOOK_US)
    this->wire_set_(want);
  portEXIT_CRITICAL(&mux);
#endif
}

// From the UART driver's interrupt, after it has moved received bytes to
// its buffer.
void IRAM_ATTR DwinTap::rx_notify_(uart_port_t num, uart_select_notif_t what, BaseType_t *woken) {
  if (what == UART_SELECT_READ_NOTIF && link_task_handle != nullptr) {
    if ((int) num == stage_board_port)
      stage_isr_us = esp_timer_get_time();
    vTaskNotifyGiveFromISR(link_task_handle, woken);
  }
}

uint64_t DwinTap::now_us() { return esp_timer_get_time(); }

bool DwinTap::reply_now(const uint8_t *request, size_t n) {
  if (!this->timing_.running() || n == 0)
    return true;
  // The board is already sending again: this request is an old one, and the
  // age below would be measured against the new one's edges.
  if (fast.installed && (fast.head != fast.tail || fast.rx_hw->fsm_status.st_urx_out != 0))
    return false;
  int64_t max_ns = (int64_t) this->standin_max_us_.load(std::memory_order_relaxed) * 1000;
  int64_t min_ns = (int64_t) this->standin_min_us_.load(std::memory_order_relaxed) * 1000;
  int64_t age = this->timing_.since_request_end_ns(request[n - 1]);
  {
    int64_t now = esp_timer_get_time();
    int32_t age_us = (int32_t) (age / 1000);
    stages.isr.add(age_us - (int32_t) (now - stage_isr_us));
    stages.wake.add(age_us - (int32_t) (now - stage_wake_us));
    stages.read.add(age_us - (int32_t) (now - stage_read_us));
    stages.reply.add(age_us);
    stages.n++;
    stage_reply_us = now;
  }
  if (age > max_ns)
    return false;
  // Test only (min is 0 otherwise): wait for the chosen moment. The link
  // task and its lock are held meanwhile, 20 ms at most.
  if (min_ns > 20000000)
    min_ns = 20000000;
  while (age < min_ns) {
    int64_t left_us = (min_ns - age) / 1000;
    esp_rom_delay_us(left_us > 50 ? 50 : (left_us > 0 ? left_us : 1));
    age = this->timing_.since_request_end_ns(request[n - 1]);
  }
  return true;
}

void DwinTap::set_force_standin(bool on) {
  if (this->link_lock_ == nullptr)
    return;
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  this->link_.set_force_standin(on);
  xSemaphoreGive(this->link_lock_);
  char msg[64];
  int n = snprintf(msg, sizeof(msg), "#test force_standin=%u millis=%u\n", (unsigned) on, (unsigned) millis());
  this->queue_(msg, n);
}

void DwinTap::set_display_reinit(bool on) {
  if (this->link_lock_ == nullptr)
    return;
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  this->link_.set_reinit(on);
  xSemaphoreGive(this->link_lock_);
  char msg[64];
  int n = snprintf(msg, sizeof(msg), "#test display_reinit=%u millis=%u\n", (unsigned) on, (unsigned) millis());
  this->queue_(msg, n);
}

void DwinTap::to_board(const uint8_t *data, size_t n) {
  // Wire mode: the UART doesn't have the pin. (The link leaves the relay out
  // while wired; this is a reply of its own, such as the stand-in's first,
  // that came before the pin could change hands. The board asks again.)
  if (this->wired_) {
    this->wire_lost_ += n;
    return;
  }
  uint32_t delay = this->test_delay_us_.load(std::memory_order_relaxed);
  if (delay >= 2000) {
    // The link calls this with link_lock_ held. Let go of it for the wait, so
    // loop() (which takes the lock for every entity update) never has to sit
    // out a test delay. What loop() does under the lock (arm, disarm, read the
    // state, take the stats) is safe while a frame is on its way out.
    xSemaphoreGive(this->link_lock_);
    vTaskDelay(pdMS_TO_TICKS(delay / 1000));
    xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  } else if (delay) {
    esp_rom_delay_us(delay);
  }
  // Test only: while muted, nothing reaches the board.
  if ((uint64_t) esp_timer_get_time() < this->mute_until_us_.load(std::memory_order_relaxed)) {
    this->muted_bytes_ += n;
    return;
  }
  int64_t before = esp_timer_get_time();
  this->display_line_->uart->write_array(data, n);
  if (stage_reply_us) {
    stages.send.add((int32_t) (esp_timer_get_time() - before));
    stage_reply_us = 0;
  }
  this->tx_bytes_ += n;  // link_lock_ is held here
}

void DwinTap::on_shutdown() {
  // Runs before the UART components' own on_shutdown (hooks run in reverse
  // set-up order), which deletes the drivers this task reads and writes. The
  // task makes every UART call with the lock held, so once we hold it the task
  // is parked and can go.
  if (this->task_ == nullptr)
    return;
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  if (fast.installed) {
    uart_ll_disable_intr_mask(fast.rx_hw, UART_LL_INTR_MASK);
    esp_intr_free(fast.intr);
    fast.installed = false;
  }
  for (Line *line : {this->board_line_, this->display_line_})
    if (line != nullptr && !(line == this->board_line_ && fast.rx_hw != nullptr))
      uart_set_select_notif_callback(
          (uart_port_t) static_cast<uart::IDFUARTComponent *>(line->uart)->get_hw_serial_number(), nullptr);
  link_task_handle = nullptr;
  vTaskDelete(this->task_);
  this->task_ = nullptr;
  xSemaphoreGive(this->link_lock_);
}

// The link reports bytes as they are read, which since the task wakes on
// every byte is a byte or two at a time. They are gathered here into one
// event per frame (as they came when the UART handed over whole frames), so
// the capture keeps one row per frame and the queue isn't flooded.
void DwinTap::event(LinkEvent::Kind kind, uint8_t note, const uint8_t *data, size_t n, uint32_t ms) {
  // Static: only the link task calls this, and the item is copied into the queue.
  static LinkEvent ev;
  bool bytes = kind == LinkEvent::BOARD_BYTES || kind == LinkEvent::DISPLAY_BYTES;
  if (this->pend_len_ &&
      (!bytes || kind != this->pend_.kind || note != this->pend_.note || this->pend_len_ + n > LINK_DATA_MAX))
    this->flush_pending_();
  if (bytes && n <= LINK_DATA_MAX) {
    if (this->pend_len_ == 0) {
      this->pend_.kind = kind;
      this->pend_.note = note;
      this->pend_since_us_ = esp_timer_get_time();
    }
    memcpy(this->pend_.data + this->pend_len_, data, n);
    this->pend_len_ += n;
    this->pend_.ms = ms;  // when its last byte was read, as before
    return;
  }
  ev.kind = kind;
  ev.note = note;
  ev.len = n > LINK_DATA_MAX ? LINK_DATA_MAX : n;
  ev.ms = ms;
  if (ev.len)
    memcpy(ev.data, data, ev.len);
  if (xQueueSend(this->events_, &ev, 0) != pdTRUE)
    this->events_dropped_.fetch_add(1, std::memory_order_relaxed);
}

void DwinTap::flush_pending_() {
  if (this->pend_len_ == 0)
    return;
  this->pend_.len = this->pend_len_;
  this->pend_len_ = 0;
  if (xQueueSend(this->events_, &this->pend_, 0) != pdTRUE)
    this->events_dropped_.fetch_add(1, std::memory_order_relaxed);
}

// Link task, once a pass: gathered bytes go out when their frame is whole,
// or when the rest has not come for a while (junk, or a frame cut short).
void DwinTap::flush_pending_if_whole_() {
  if (this->pend_len_ == 0)
    return;
  bool mid = this->pend_.kind == LinkEvent::BOARD_BYTES ? this->link_.board_mid_frame()
                                                         : this->link_.display_framer_mid_frame();
  if (!mid || (uint64_t) esp_timer_get_time() - this->pend_since_us_ > 20000)
    this->flush_pending_();
}

Link::Standin DwinTap::link_standin_() {
  if (this->link_lock_ == nullptr)
    return Link::Standin::OFF;
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  Link::Standin s = this->link_.standin();
  xSemaphoreGive(this->link_lock_);
  return s;
}

void DwinTap::set_test_delay_us(uint32_t us) {
  if (us > MAX_TEST_DELAY_US)
    us = MAX_TEST_DELAY_US;
  this->test_delay_us_.store(us, std::memory_order_relaxed);
  ESP_LOGW(TAG, "Test: every reply to the board is now held back %u us", (unsigned) us);
  char msg[48];
  int n = snprintf(msg, sizeof(msg), "#test delay_us=%u\n", (unsigned) us);
  this->queue_(msg, n);
  this->cancel_timeout("test_delay");
  if (us)
    this->set_timeout("test_delay", 60000, [this]() { this->set_test_delay_us(0); });
}

void DwinTap::set_test_mute_ms(uint32_t ms) {
  if (ms > MAX_TEST_MUTE_MS)
    ms = MAX_TEST_MUTE_MS;
  this->mute_until_us_.store(ms ? (uint64_t) esp_timer_get_time() + (uint64_t) ms * 1000 : 0, std::memory_order_relaxed);
  ESP_LOGW(TAG, "Test: replies to the board are dropped for %u ms", (unsigned) ms);
  char msg[64];
  int n = snprintf(msg, sizeof(msg), "#test mute on millis=%u for_ms=%u\n", (unsigned) millis(), (unsigned) ms);
  this->queue_(msg, n);
  this->cancel_timeout("test_mute");
  if (ms)
    this->set_timeout("test_mute", ms, [this]() {
      xSemaphoreTake(this->link_lock_, portMAX_DELAY);
      uint32_t dropped = this->muted_bytes_;
      this->muted_bytes_ = 0;
      xSemaphoreGive(this->link_lock_);
      char end[64];
      int len = snprintf(end, sizeof(end), "#test mute off millis=%u dropped_bytes=%u\n", (unsigned) millis(), (unsigned) dropped);
      this->queue_(end, len);
    });
}

bool DwinTap::revive(Revive step, uint32_t ms, bool force) {
  const char *name = step == Revive::REINIT ? "reinit" : "break";
  char msg[128];
  if (this->display_line_ == nullptr || this->link_lock_ == nullptr)
    return false;
  if (step == Revive::BREAK && (ms == 0 || ms > MAX_REVIVE_BREAK_MS))
    ms = ms == 0 ? 20 : MAX_REVIVE_BREAK_MS;
  // The link task makes every UART call with this lock held, so it is parked
  // for the whole step and nothing else is written meanwhile.
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  // The interrupt must not send into what happens to the pin below; the
  // link task turns it on again on its next pass.
  portENTER_CRITICAL(&fast_mux);
  fast.on = false;
  portEXIT_CRITICAL(&fast_mux);
  bool stuck = this->link_.board_stuck();
  if (!stuck && !force) {
    xSemaphoreGive(this->link_lock_);
    ESP_LOGW(TAG, "Revive %s refused: the board is not stuck", name);
    int n = snprintf(msg, sizeof(msg), "#revive %s refused (board not stuck) millis=%u\n", name, (unsigned) millis());
    this->queue_(msg, n);
    return false;
  }
  uint32_t start = millis();
  int err = 0;
  // Both steps work on the UART's own signal.
  if (this->wired_)
    this->wire_set_(false);
  auto *uart = static_cast<uart::IDFUARTComponent *>(this->display_line_->uart);
  uart_port_t num = (uart_port_t) uart->get_hw_serial_number();
  // Let the last reply out, but never wait on a transmitter that is itself
  // the fault (the component's own flush() waits without end).
  int drain = uart_wait_tx_done(num, pdMS_TO_TICKS(50));
  if (step == Revive::REINIT) {
    // load_settings() reports nothing: it marks the component failed.
    uart->load_settings(false);
    if (!uart_is_driver_installed(num) || uart->is_failed())
      err = ESP_FAIL;
    else
      uart_set_select_notif_callback(num, rx_notify_);
  } else {
    // Inverting TX turns the idle line low, which is a break to the receiver.
    // The main loop waits here too (200 ms at most): this is a manual step
    // on a machine that is already stuck.
    err = uart_set_line_inverse(num, UART_SIGNAL_TXD_INV);
    vTaskDelay(pdMS_TO_TICKS(ms));
    int back = uart_set_line_inverse(num, UART_SIGNAL_INV_DISABLE);
    if (err == 0)
      err = back;
    // One idle frame time before the next reply can go out.
    vTaskDelay(pdMS_TO_TICKS(2));
  }
  xSemaphoreGive(this->link_lock_);
  ESP_LOGW(TAG, "Revive %s done (stuck=%d force=%d err=%d)", name, stuck, force, err);
  int n = snprintf(msg, sizeof(msg), "#revive %s millis=%u took_ms=%u break_ms=%u stuck=%u force=%u drain=%d err=%d\n", name,
                   (unsigned) start, (unsigned) (millis() - start), (unsigned) (step == Revive::BREAK ? ms : 0),
                   (unsigned) stuck, (unsigned) force, drain, err);
  this->queue_(msg, n);
  return err == 0;
}

// ---- edge timing ----------------------------------------------------------
char DwinTap::timing_src_() {
  if (this->link_standin_() != Link::Standin::OFF)
    return 's';  // the stand-in answers
  return this->wired_now_.load(std::memory_order_relaxed) ? 'w' : 'u';  // the display by wire, or through the UART relay
}

void DwinTap::timing_row_(const Exchange &x, const char *tag) {
  static const char *const CLS[] = {"poll", "status", "other"};
  const char *cls = CLS[x.cls < Exchange::CLASSES ? x.cls : Exchange::OTHER];
  char msg[320];
  int n;
  if (!x.answered) {
    n = snprintf(msg, sizeof(msg), "%s ms=%u cls=%s no reply measured qbit_ns=%.1f qlen=%u qgap_ms=%u retry=%u\n", tag,
                 (unsigned) x.ms, cls, x.req_bit_ns, (unsigned) x.req_len, (unsigned) x.req_gap_ms, (unsigned) x.retry);
  } else {
    n = snprintf(msg, sizeof(msg),
                 "%s ms=%u cls=%s lat_us=%.1f span_us=%.1f gap_us=%.1f@%u rbit_ns=%.1f qbit_ns=%.1f qlen=%u rlen=%u "
                 "qgap_ms=%u retry=%u gaps_us=",
                 tag, (unsigned) x.ms, cls, x.lat_ns / 1000.0, x.span_ns / 1000.0, x.gap_ns / 1000.0,
                 (unsigned) x.gap_at, x.rep_bit_ns, x.req_bit_ns, (unsigned) x.req_len, (unsigned) x.rep_len,
                 (unsigned) x.req_gap_ms, (unsigned) x.retry);
    size_t gaps = x.rep_len < Exchange::GAPS ? x.rep_len : Exchange::GAPS;
    for (size_t i = 1; i < gaps && n < (int) sizeof(msg) - 10; i++)
      n += snprintf(msg + n, sizeof(msg) - n, "%s%.1f", i > 1 ? "," : "", x.gaps_100ns[i] / 10.0);
    if (n < (int) sizeof(msg) - 1)
      msg[n++] = '\n';
  }
  if (n >= (int) sizeof(msg))
    n = sizeof(msg) - 1;
  this->queue_(msg, n);
}

void DwinTap::set_timing_raw(uint32_t seconds) {
  if (seconds > 600)
    seconds = 600;
  this->timing_raw_ = seconds > 0;
  this->timing_raw_until_ = millis() + seconds * 1000;
}

void DwinTap::timing_loop_() {
  if (!this->timing_.running())
    return;
  uint32_t now = millis();
  if (this->timing_raw_ && (int32_t) (now - this->timing_raw_until_) >= 0)
    this->timing_raw_ = false;
  static Exchange x;
  while (this->timing_.poll(x)) {
    char src = this->timing_src_();
    int page = this->page();
    if (this->timing_window_src_ == 0) {
      this->timing_window_src_ = src;
      this->timing_window_page_ = page;
    } else if (src != this->timing_window_src_ || page != this->timing_window_page_) {
      this->timing_window_mixed_ = true;
    }
    if (x.answered && x.cls < Exchange::CLASSES) {
      TimingStats &st = this->timing_stats_[x.cls];
      if (st.n < TimingStats::KEEP)
        st.lat[st.n] = x.lat_ns;
      st.n++;
      if (x.lat_ns < st.lat_min)
        st.lat_min = x.lat_ns;
      if (x.lat_ns > st.lat_max)
        st.lat_max = x.lat_ns;
      if (x.span_ns < st.span_min)
        st.span_min = x.span_ns;
      if (x.span_ns > st.span_max)
        st.span_max = x.span_ns;
      if (x.gap_ns > st.gap_max) {
        st.gap_max = x.gap_ns;
        st.gap_at = x.gap_at;
      }
      st.rep_bit += x.rep_bit_ns;
      st.req_bit += x.req_bit_ns;
    }
    if (x.retry) {
      // The board asked again: write what led up to it, and what follows.
      char msg[64];
      int n = snprintf(msg, sizeof(msg), "#miss ms=%u src=%c page=%d\n", (unsigned) x.ms, src, page);
      this->queue_(msg, n);
      for (uint8_t i = 0; i < this->timing_ring_n_; i++)
        this->timing_row_(this->timing_ring_[(this->timing_ring_at_ + TIMING_RING - this->timing_ring_n_ + i) % TIMING_RING],
                          "#x before");
      this->timing_ring_n_ = 0;
      this->timing_after_miss_ = 12;
    }
    if (this->timing_after_miss_) {
      this->timing_after_miss_--;
      this->timing_row_(x, "#x after");
    } else if (this->timing_raw_) {
      this->timing_row_(x, "#x");
    } else {
      this->timing_ring_[this->timing_ring_at_] = x;
      this->timing_ring_at_ = (this->timing_ring_at_ + 1) % TIMING_RING;
      if (this->timing_ring_n_ < TIMING_RING)
        this->timing_ring_n_++;
    }
  }
}

void DwinTap::timing_report_() {
  if (!this->timing_.running())
    return;
  static const char *const CLS[] = {"poll", "status", "other"};
  uint32_t bad = 0, stale = 0, overrun = 0, unmatched = 0, rearm = 0;
  this->timing_.take_counts(bad, stale, overrun, unmatched, rearm);
  for (int c = 0; c < Exchange::CLASSES; c++) {
    TimingStats &st = this->timing_stats_[c];
    if (st.n == 0)
      continue;
    // The median is of the first KEEP of the window; lowest and highest are
    // of all of it.
    size_t kept = st.n < TimingStats::KEEP ? st.n : TimingStats::KEEP;
    std::sort(st.lat, st.lat + kept);
    char msg[256];
    int n = snprintf(msg, sizeof(msg),
                     "#timing cls=%s src=%c page=%d mixed=%u n=%u lat_us=%.1f/%.1f/%.1f span_us=%.1f/%.1f gap_us=%.1f@%u "
                     "rbit_ns=%.1f qbit_ns=%.1f\n",
                     CLS[c], this->timing_window_src_ ? this->timing_window_src_ : '?', this->timing_window_page_,
                     (unsigned) this->timing_window_mixed_, (unsigned) st.n, st.lat_min / 1000.0, st.lat[kept / 2] / 1000.0,
                     st.lat_max / 1000.0, st.span_min / 1000.0, st.span_max / 1000.0, st.gap_max / 1000.0,
                     (unsigned) st.gap_at, st.rep_bit / st.n, st.req_bit / st.n);
    if (n >= (int) sizeof(msg))
      n = sizeof(msg) - 1;
    this->queue_(msg, n);
    st.clear();
  }
  if (bad || stale || overrun || unmatched || rearm) {
    char msg[128];
    int n = snprintf(msg, sizeof(msg), "#timing bad=%u stale=%u overrun=%u unmatched=%u rearm=%u\n", (unsigned) bad,
                     (unsigned) stale, (unsigned) overrun, (unsigned) unmatched, (unsigned) rearm);
    this->queue_(msg, n);
  }
  this->timing_window_src_ = 0;
  this->timing_window_page_ = -2;
  this->timing_window_mixed_ = false;
}

void DwinTap::report_stats_() {
  this->timing_report_();
  if (this->display_line_ == nullptr)
    return;
  uint32_t frames = 0, hold = 0, task_gap = 0, repeat = 0, unanswered = 0, tx = 0;
  uint32_t wired = 0, wire_bytes = 0, wire_switches = 0, wire_fallbacks = 0, wire_lost = 0;
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  this->link_.take_stats(frames, hold);
  this->link_.take_board_stats(repeat, unanswered);
  task_gap = this->max_task_gap_us_;
  this->max_task_gap_us_ = 0;
  tx = this->tx_bytes_ - this->tx_reported_;
  this->tx_reported_ = this->tx_bytes_;
  wired = this->wired_;
  wire_bytes = this->wire_bytes_;
  wire_switches = this->wire_switches_;
  wire_fallbacks = this->wire_fallbacks_;
  wire_lost = this->wire_lost_;
  uint32_t late = this->link_.take_late();
  uint32_t forced = this->link_.force_standin();
  this->wire_bytes_ = 0;
  this->wire_switches_ = 0;
  this->wire_fallbacks_ = 0;
  this->wire_lost_ = 0;
  xSemaphoreGive(this->link_lock_);
  // tx_bytes: sent to the board. board_repeat: the longest run of one board
  // frame (2 is normal). unanswered: board frames that came with nothing sent
  // to the board since the one before (0 with a display connected; status
  // writes while the stand-in answers only key polls would count).
  // wired: the display's line is going to the board by wire right now.
  // wire_bytes: display bytes that went that way (not counted in tx_bytes).
  // wire_sw: times the pin changed hands. wire_fallback: times a board that
  // missed two replies took the wire away. wire_lost: bytes of the bridge's
  // own that had nowhere to go because the wire had the pin.
  char msg[288];
  int n = snprintf(msg, sizeof(msg),
                   "#stat %s frames=%u max_hold_us=%u max_loop_gap_us=%u max_task_gap_us=%u lost_events=%u tx_bytes=%u "
                   "board_repeat=%u unanswered=%u wired=%u wire_bytes=%u wire_sw=%u wire_fallback=%u wire_lost=%u standin_late=%u forced=%u\n",
                   this->display_line_->label.c_str(), (unsigned) frames, (unsigned) hold,
                   (unsigned) this->max_loop_gap_us_, (unsigned) task_gap,
                   (unsigned) this->events_dropped_.load(std::memory_order_relaxed), (unsigned) tx, (unsigned) repeat,
                   (unsigned) unanswered, (unsigned) wired, (unsigned) wire_bytes, (unsigned) wire_switches,
                   (unsigned) wire_fallbacks, (unsigned) wire_lost, (unsigned) late, (unsigned) forced);
  if (n >= (int) sizeof(msg))
    n = sizeof(msg) - 1;
  this->queue_(msg, n);
  this->max_loop_gap_us_ = 0;
  if (fast.installed) {
    portENTER_CRITICAL(&fast_mux);
    uint32_t answered = fast.answered, flate = fast.late, ovf = fast.overflow, dropped = fast.dropped;
    uint32_t ftx = fast.tx_bytes;
    fast.tx_bytes = 0;
    int32_t lo = fast.age_lo, hi = fast.age_hi;
    int64_t sum = fast.age_sum;
    fast.answered = fast.late = fast.overflow = fast.dropped = 0;
    fast.age_lo = INT32_MAX;
    fast.age_hi = INT32_MIN;
    fast.age_sum = 0;
    portEXIT_CRITICAL(&fast_mux);
    if (answered)
      n = snprintf(msg, sizeof(msg), "#fast answered=%u tx_bytes=%u age_us=%.1f/%.1f/%.1f late=%u errors=%u dropped=%u\n",
                   (unsigned) answered, (unsigned) ftx, lo / 80.0f, (float) sum / answered / 80.0f, hi / 80.0f, (unsigned) flate,
                   (unsigned) ovf, (unsigned) dropped);
    else
      n = snprintf(msg, sizeof(msg), "#fast answered=0 late=%u errors=%u dropped=%u\n", (unsigned) flate,
                   (unsigned) ovf, (unsigned) dropped);
    this->queue_(msg, n);
  }
  if (stages.n) {
    xSemaphoreTake(this->link_lock_, portMAX_DELAY);
    auto st = stages;
    stages = {};
    xSemaphoreGive(this->link_lock_);
    auto avg = [&st](const Stage &g) { return (int) (g.sum / (int64_t) st.n); };
    n = snprintf(msg, sizeof(msg),
                 "#stage n=%u isr_us=%d/%d/%d wake_us=%d/%d/%d read_us=%d/%d/%d reply_us=%d/%d/%d send_us=%d/%d/%d\n",
                 (unsigned) st.n, (int) st.isr.lo, avg(st.isr), (int) st.isr.hi, (int) st.wake.lo, avg(st.wake),
                 (int) st.wake.hi, (int) st.read.lo, avg(st.read), (int) st.read.hi, (int) st.reply.lo, avg(st.reply),
                 (int) st.reply.hi, (int) st.send.lo, avg(st.send), (int) st.send.hi);
    if (n >= (int) sizeof(msg))
      n = sizeof(msg) - 1;
    this->queue_(msg, n);
  }
}

static bool shows_steam_setpoint(int p) {
  return p == PAGE_STANDBY || p == PAGE_HOME || p == PAGE_SHOT || p == PAGE_SETTINGS || p == PAGE_SETTINGS_OFF ||
         p == PAGE_STEAM;
}

void DwinTap::on_frame_(Line &line, const uint8_t *f, size_t n, uint32_t ms) {
  this->vps_.on_frame(f, n, ms);
  // Always-on block written while the board is on a screen that reuses 1014.
  if (n >= 6 && f[3] == 0x82 && ((f[4] << 8) | f[5]) == 0x1010 && this->vps_.known(VP_PAGE_SET) &&
      !shows_steam_setpoint(this->vps_.value(VP_PAGE_SET)))
    this->set_steam_taint_(true);
  // Trusted again once the board shows it agrees with the settings block.
  else if (this->steam_1014_tainted_ && this->vps_.known(VP_STEAM_SET) && this->vps_.known(VP_STEAM_SET_EDIT) &&
           this->vps_.value(VP_STEAM_SET) == this->vps_.value(VP_STEAM_SET_EDIT))
    this->set_steam_taint_(false);
  // Calendar copy confirmed: the board reads 1110 onwards back from the
  // display, which carries the source day's times and switches plus one
  // flag per destination day (111D Monday .. 1123 Sunday). The board applies
  // the copy without writing the destinations' blocks, so update them here.
  if (n >= 7 && f[3] == 0x83 && ((f[4] << 8) | f[5]) == 0x1110 && f[6] >= 20 && f[2] == 4 + 2 * f[6] + 2) {
    auto word = [f](int i) { return (f[7 + 2 * i] << 8) | f[8 + 2 * i]; };
    int src = word(1);
    bool changed = false;
    for (int d = 1; d <= 7; d++) {
      if (d == src || !word(12 + d))
        continue;
      CalDay &c = this->cal_[d];
      for (int i = 0; i < 8; i++)
        c.t[i] = word(3 + i) - 100;
      c.en[0] = word(11) != 0;
      c.en[1] = word(12) != 0;
      c.known = true;
      changed = true;
    }
    if (changed) {
      ESP_LOGI(TAG, "Calendar copy from day %d applied to the cache", src);
      this->cal_pref_.save(&this->cal_);
    }
  }
  // A board write of the calendar block (1110 onwards): remember that day.
  if (n >= 6 && f[3] == 0x82 && ((f[4] << 8) | f[5]) == 0x1110 && f[2] >= 3 + 2 * 13 + 2) {
    int day = this->vps_.value(VP_CAL_DAY);
    if (day >= 1 && day <= 7) {
      CalDay &c = this->cal_[day];
      CalDay before = c;
      for (int i = 0; i < 8; i++)
        c.t[i] = this->vps_.value(VP_CAL_T0 + i) - 100;
      c.en[0] = this->vps_.value(VP_CAL_EN1) != 0;
      c.en[1] = this->vps_.value(VP_CAL_EN1 + 1) != 0;
      c.known = true;
      if (!before.known || memcmp(before.t, c.t, sizeof(c.t)) != 0 || before.en[0] != c.en[0] ||
          before.en[1] != c.en[1])
        this->cal_pref_.save(&this->cal_);
    }
  }
}

bool DwinTap::cal_time(int day, int field, int &hour, int &minute) const {
  if (day < 1 || day > 7 || field < 0 || field > 3 || !this->cal_[day].known)
    return false;
  hour = this->cal_[day].t[field * 2];
  minute = this->cal_[day].t[field * 2 + 1];
  return true;
}

int DwinTap::cal_enabled(int day, int window) const {
  if (day < 1 || day > 7 || window < 0 || window > 1 || !this->cal_[day].known)
    return -1;
  return this->cal_[day].en[window];
}

bool DwinTap::start_cal_set_(int day, const int times[8], const int enabled[2]) {
  if (millis() < 20000) {
    ESP_LOGW(TAG, "Calendar change ignored: still starting up");
    return false;
  }
  if (this->machine_.start_cal_set(day, times, enabled, millis())) {
    ESP_LOGI(TAG, "Job started: calendar day %d", day);
    char msg[48];
    int n = snprintf(msg, sizeof(msg), "#job start calendar day %d\n", day);
    this->queue_(msg, n);
    return true;
  }
  ESP_LOGW(TAG, "Calendar change not started: %s", this->machine_.result().c_str());
  return false;
}

void DwinTap::set_cal_time(int day, int field, int hour, int minute) {
  int t[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, en[2] = {-1, -1};
  if (field < 0 || field > 3)
    return;
  t[field * 2] = hour;
  t[field * 2 + 1] = minute;
  this->start_cal_set_(day, t, en);
}

bool DwinTap::show_cal_day(int day) {
  if (this->page() != PAGE_HOME)
    return false;
  int t[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, en[2] = {-1, -1};
  return this->start_cal_set_(day, t, en);
}

void DwinTap::set_cal_enabled(int day, int window, bool on) {
  int t[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, en[2] = {-1, -1};
  if (window < 0 || window > 1)
    return;
  en[window] = on;
  this->start_cal_set_(day, t, en);
}

uint32_t DwinTap::vp_age(uint16_t vp) const {
  if (!this->vps_.known(vp))
    return UINT32_MAX;
  return millis() - this->vps_.ms(vp);
}

int DwinTap::page() const {
  if (this->vps_.page() < 0 || millis() - this->vps_.page_ms() > 3000)
    return -1;
  return this->vps_.page();
}

bool DwinTap::pump_running() const { return this->page() == PAGE_SHOT && dwin_tap::pump_running(this->vps_, millis()); }

float DwinTap::reading_c(uint16_t vp) const {
  if (!this->vps_.known(vp))
    return NAN;
  float v = this->vps_.value(vp);
  return this->fahrenheit() ? (v - 32.0f) * 5.0f / 9.0f : v - 1000.0f;
}

float DwinTap::setpoint_c(uint16_t vp) const {
  if (!this->vps_.known(vp))
    return NAN;
  float v = this->vps_.value(vp);
  return this->fahrenheit() ? (v - 32.0f) * 5.0f / 9.0f : v;
}


float DwinTap::steam_setpoint_c() {
  // 1104 (settings block) is always the setpoint. 1014 is too until a menu
  // screen (clock, calendar) reuses it for its own numbers; the board doesn't
  // put it back on leaving, so once that happens it's never trusted again.
  if (this->vps_.known(VP_STEAM_SET_EDIT))
    return this->setpoint_c(VP_STEAM_SET_EDIT);
  if (!this->steam_1014_tainted_)
    return this->setpoint_c(VP_STEAM_SET);
  return NAN;
}

void DwinTap::set_clock(int year, int month, int day, int hour, int minute) {
  if (millis() < 20000) {
    ESP_LOGW(TAG, "Clock set ignored: still starting up");
    return;
  }
  if (this->machine_.start_clock(year, month, day, hour, minute, millis())) {
    ESP_LOGI(TAG, "Job started: clock -> %02d:%02d %02d/%02d/%02d", hour, minute, day, month, year);
    char msg[64];
    int n = snprintf(msg, sizeof(msg), "#job start clock %02d:%02d %02d/%02d/%02d\n", hour, minute, day, month, year);
    this->queue_(msg, n);
  } else {
    ESP_LOGW(TAG, "Clock set not started: %s", this->machine_.result().c_str());
  }
}

int DwinTap::steam_boiler_on() {
  int p = this->page();
  if (p == PAGE_SETTINGS || p == PAGE_SETTINGS_OFF) {
    this->boiler_page_state_ = p == PAGE_SETTINGS;
    this->boiler_page_ms_ = millis();
  }
  bool vp = this->vps_.known(VP_BOILER);
  if (this->boiler_page_state_ >= 0 && (!vp || this->vps_.ms(VP_BOILER) < this->boiler_page_ms_))
    return this->boiler_page_state_;
  return vp ? this->vps_.value(VP_BOILER) != 0 : -1;
}

bool DwinTap::machine_clock(int &year, int &month, int &day, int &hour, int &minute) const {
  if (!this->vps_.known(VP_CLOCK_MINUTE) || !this->vps_.known(VP_CLOCK_YEAR) || this->vp_age(VP_CLOCK_MINUTE) > 5000)
    return false;
  minute = this->vps_.value(VP_CLOCK_MINUTE) - 100;
  hour = this->vps_.value(VP_CLOCK_HOUR) - 100;
  day = this->vps_.value(VP_CLOCK_DAY) - 100;
  month = this->vps_.value(VP_CLOCK_MONTH) - 100;
  year = this->vps_.value(VP_CLOCK_YEAR);
  return month >= 1 && month <= 12 && day >= 1 && day <= 31 && hour >= 0 && hour <= 23 && minute >= 0 &&
         minute <= 59;
}

int32_t DwinTap::clock_offset_min(int year, int month, int day, int hour, int minute) const {
  int my, mm, md, mh, mi;
  if (!this->machine_clock(my, mm, md, mh, mi))
    return INT32_MIN;
  int32_t a = days_since_2000(my, mm, md) * 1440 + mh * 60 + mi;
  int32_t b = days_since_2000(year, month, day) * 1440 + hour * 60 + minute;
  return a - b;
}

int DwinTap::native_(float degc) const {
  int c = (int) lroundf(degc);
  if (!this->fahrenheit())
    return c;
  // The board keeps whole degrees C and shows F rounded down (95 C = 203,
  // 96 = 204, 97 = 206, 98 = 208), so those are the only F setpoints there
  // are. Aim for the one it will show: a target in between can't be reached,
  // and the job would press + and - in turns until it gave up.
  return c * 9 / 5 + 32;
}

void DwinTap::set_brew(float degc, float hint_c) {
  if (std::isnan(degc))
    return;
  this->start_job_(Machine::BREW, this->native_(degc), std::isnan(hint_c) ? -1 : this->native_(hint_c));
}

void DwinTap::set_steam(float degc) {
  if (std::isnan(degc))
    return;
  this->start_job_(Machine::STEAM, this->native_(degc));
}

void DwinTap::start_job_(Machine::Goal goal, int target, int hint) {
  bool inline_line = false;
  for (auto &line : this->lines_)
    inline_line |= line.relay;
  if (!inline_line) {
    ESP_LOGW(TAG, "Can't press buttons: no inline line configured");
    return;
  }
  static const char *const NAMES[] = {"none", "brew", "steam", "steam boiler", "eco", "power", "clock",
                                      "calendar", "read calendar", "calendar day"};
  // Belt and braces against anything firing at boot (a switch's restore
  // mode, a stale automation): never press buttons in the first 20 s.
  if (millis() < 20000) {
    ESP_LOGW(TAG, "Job %s -> %d ignored: still starting up", NAMES[goal], target);
    return;
  }
  if (this->machine_.start(goal, target, millis(), hint, this->fahrenheit())) {
    ESP_LOGI(TAG, "Job started: %s -> %d", NAMES[goal], target);
    char msg[64];
    int n = snprintf(msg, sizeof(msg), "#job start %s %d\n", NAMES[goal], target);
    this->queue_(msg, n);
  } else {
    ESP_LOGW(TAG, "Job %s -> %d not started: %s", NAMES[goal], target, this->machine_.result().c_str());
  }
}

void DwinTap::press_key(uint16_t key, uint16_t page, uint8_t count, uint16_t claim) {
  if (this->display_line_ == nullptr || this->link_lock_ == nullptr) {
    ESP_LOGW(TAG, "press_key: no inline line configured");
    return;
  }
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  this->link_.arm(key, page, count, claim, millis());
  xSemaphoreGive(this->link_lock_);
  ESP_LOGI(TAG, "Key %04X armed for page %u on %s (x%u, claim %u)", key, page, this->display_line_->label.c_str(),
           count, claim);
  char msg[96];
  int n = snprintf(msg, sizeof(msg), "#inject armed key=%04X page=%u count=%u claim=%u\n", key, page, count, claim);
  this->queue_(msg, n);
}

void DwinTap::cancel_press() {
  if (this->display_line_ == nullptr || this->link_lock_ == nullptr)
    return;
  xSemaphoreTake(this->link_lock_, portMAX_DELAY);
  bool was_armed = this->link_.pending() != 0;
  this->link_.disarm();
  xSemaphoreGive(this->link_lock_);
  if (was_armed) {
    ESP_LOGW(TAG, "Armed key press on %s cancelled", this->display_line_->label.c_str());
    static const char MSG[] = "#inject disarmed\n";
    this->queue_(MSG, sizeof(MSG) - 1);
  }
}

void DwinTap::publish_counters_() {
  for (auto &line : this->lines_) {
    if (line.bytes_sensor != nullptr)
      line.bytes_sensor->publish_state(line.bytes);
    if (line.good_sensor != nullptr)
      line.good_sensor->publish_state(line.good);
    if (line.bad_sensor != nullptr)
      line.bad_sensor->publish_state(line.bad);
  }
  if (this->dropped_sensor_ != nullptr)
    this->dropped_sensor_->publish_state(this->dropped_);
}

void DwinTap::dump_config() {
  ESP_LOGCONFIG(TAG, "DWIN tap:\n  TCP port: %u\n  Header: %02X %02X", this->port_, this->h0_, this->h1_);
  for (auto &line : this->lines_)
    ESP_LOGCONFIG(TAG, "  Line: %s%s", line.label.c_str(), line.relay ? " (inline)" : "");
}

}  // namespace esphome::dwin_tap
