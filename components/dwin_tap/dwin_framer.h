#pragma once

// DGUS framing with no ESPHome dependencies, so tests/test_framer.cpp can
// build it on the host.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace esphome::dwin_tap {

// CRC-16/Modbus, as DWIN appends it (low byte first) when CRC mode is on.
inline uint16_t crc16_modbus(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++)
      crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
  }
  return crc;
}

// Just enough DGUS framing to count good and bad frames on the device.
// Frame: H0 H1 LEN <LEN bytes, the last two being the CRC>.
class Framer {
 public:
  void set_header(uint8_t h0, uint8_t h1) {
    this->h0_ = h0;
    this->h1_ = h1;
  }

  // Adds one byte and counts every frame it completes. After a bad frame the
  // buffer is rescanned from the next byte, so a corrupt LEN can't swallow
  // the good frames behind it (same recovery as tools/dwin.py).
  void feed(uint8_t b, uint32_t &good, uint32_t &bad) {
    this->feed(b, good, bad, [](const uint8_t *, size_t) {});
  }

  // Same, and calls on_frame(const uint8_t *frame, size_t len) for every
  // frame with a good CRC (header, LEN, payload and CRC included).
  template<typename OnFrame> void feed(uint8_t b, uint32_t &good, uint32_t &bad, OnFrame &&on_frame) {
    // A complete frame is consumed as soon as it fits, so pos_ never passes
    // 3 + 255 and the buffer can't overflow.
    this->buf_[this->pos_++] = b;
    while (true) {
      // Drop bytes until the buffer starts with a header (or a lone H0 at the end).
      uint16_t i = 0;
      while (i < this->pos_ &&
             !(this->buf_[i] == this->h0_ && (i + 1 == this->pos_ || this->buf_[i + 1] == this->h1_)))
        i++;
      if (i)
        this->shift_(i);
      if (this->pos_ < 3)
        return;
      uint8_t len = this->buf_[2];
      if (len < 3) {
        // Need at least a command byte plus the two CRC bytes.
        bad++;
        this->shift_(1);
        continue;
      }
      if (this->pos_ < 3u + len)
        return;
      uint16_t want = this->buf_[3 + len - 2] | (this->buf_[3 + len - 1] << 8);
      if (crc16_modbus(&this->buf_[3], len - 2) == want) {
        good++;
        on_frame(this->buf_, 3 + len);
        this->shift_(3 + len);
      } else {
        bad++;
        this->shift_(1);
      }
    }
  }

  // Bytes of a frame still being received (0 = between frames).
  uint16_t held() const { return this->pos_; }
  void clear() { this->pos_ = 0; }

 protected:
  void shift_(uint16_t n) {
    if (n >= this->pos_) {
      this->pos_ = 0;
      return;
    }
    memmove(this->buf_, this->buf_ + n, this->pos_ - n);
    this->pos_ -= n;
  }

  uint8_t h0_{0x5A};
  uint8_t h1_{0xA5};
  uint8_t buf_[3 + 255];
  uint16_t pos_{0};
};

// Sits inline on the display -> board line. Every byte goes out in the order
// it came in; bytes are only held while they could still be part of a frame,
// so that one read reply for the key VP can have its key word swapped (the
// board polls the display's key VP and acts on the code it finds there).
// Frames with a bad CRC go out untouched, so the board sees exactly the
// errors it would have seen without us.
class Relay {
 public:
  void set_header(uint8_t h0, uint8_t h1) {
    this->h0_ = h0;
    this->h1_ = h1;
  }
  void set_key_vp(uint16_t vp) { this->key_vp_ = vp; }

  // Arms a press: the next `count` replies to a read of the key VP whose
  // second word (the page the display is on) equals `page` carry `key` as
  // their first word. A reply from any other page cancels the press, since
  // key codes mean different things on different pages.
  //
  // claim: if not 0xFFFF, the reply also reports that page instead of the
  // real one. Some buttons live on menu pages the display switches to by
  // itself (eco and standby on 4 and 23), so the board only acts on them if
  // the display says it is there.
  void arm(uint16_t key, uint16_t page, uint8_t count, uint16_t claim = 0xFFFF) {
    this->key_ = key;
    this->page_ = page;
    this->pending_ = count;
    this->claim_ = claim;
  }
  void disarm() { this->pending_ = 0; }
  // Drops any partly received frame.
  void clear() { this->pos_ = 0; }
  // For the display stand-in: the armed press for a reply from `page`, if
  // any. A different page cancels it, as in feed().
  bool take(uint16_t page, uint16_t &key, uint16_t &claim) {
    if (!this->pending_)
      return false;
    if (page != this->page_) {
      this->pending_ = 0;
      this->cancelled++;
      return false;
    }
    key = this->key_;
    claim = this->claim_;
    this->pending_--;
    this->injected++;
    return true;
  }
  // The same press without spending it (take() must follow if it is sent).
  bool peek(uint16_t page, uint16_t &key, uint16_t &claim) const {
    if (!this->pending_ || page != this->page_)
      return false;
    key = this->key_;
    claim = this->claim_;
    return true;
  }
  uint8_t pending() const { return this->pending_; }
  uint16_t held() const { return this->pos_; }

  // Adds one byte; calls emit(const uint8_t *, size_t) for whatever can go
  // out now.
  template<typename Emit> void feed(uint8_t b, Emit &&emit) {
    this->buf_[this->pos_++] = b;
    while (true) {
      uint16_t i = 0;
      while (i < this->pos_ &&
             !(this->buf_[i] == this->h0_ && (i + 1 == this->pos_ || this->buf_[i + 1] == this->h1_)))
        i++;
      if (i) {
        emit(this->buf_, i);
        this->shift_(i);
      }
      if (this->pos_ < 3)
        return;
      uint8_t len = this->buf_[2];
      if (len < 3) {
        emit(this->buf_, 1);
        this->shift_(1);
        continue;
      }
      if (this->pos_ < 3u + len)
        return;
      uint16_t want = this->buf_[3 + len - 2] | (this->buf_[3 + len - 1] << 8);
      if (crc16_modbus(&this->buf_[3], len - 2) != want) {
        emit(this->buf_, 1);
        this->shift_(1);
        continue;
      }
      this->maybe_inject_(len);
      emit(this->buf_, 3 + len);
      this->shift_(3 + len);
    }
  }

  // Sends whatever is held (a stalled partial frame).
  template<typename Emit> void flush(Emit &&emit) {
    if (this->pos_)
      emit(this->buf_, this->pos_);
    this->pos_ = 0;
  }

  uint32_t injected{0};
  uint32_t cancelled{0};
  uint32_t touched{0};  // presses dropped because a real touch was in the reply

 protected:
  // 83 VPhi VPlo N w0hi w0lo w1hi w1lo ... CRC: a read reply with 2+ words.
  bool is_key_reply_(uint8_t len) const {
    const uint8_t *p = &this->buf_[3];
    return len >= 10 && p[0] == 0x83 &&
           ((p[1] << 8) | p[2]) == this->key_vp_ && p[3] >= 2 && 4 + 2 * p[3] + 2 <= len;
  }

  void maybe_inject_(uint8_t len) {
    if (!this->pending_ || !this->is_key_reply_(len))
      return;
    const uint8_t *p = &this->buf_[3];
    uint16_t page = (p[6] << 8) | p[7];
    if (page != this->page_) {
      this->pending_ = 0;
      this->cancelled++;
      return;
    }
    if (p[4] || p[5]) {
      // Someone touched the screen: their key goes through untouched, and
      // the automated press is dropped.
      this->pending_ = 0;
      this->touched++;
      return;
    }
    this->buf_[7] = this->key_ >> 8;
    this->buf_[8] = this->key_ & 0xFF;
    if (this->claim_ != 0xFFFF) {
      this->buf_[9] = this->claim_ >> 8;
      this->buf_[10] = this->claim_ & 0xFF;
    }
    uint16_t crc = crc16_modbus(&this->buf_[3], len - 2);
    this->buf_[3 + len - 2] = crc & 0xFF;
    this->buf_[3 + len - 1] = crc >> 8;
    this->pending_--;
    this->injected++;
  }

  void shift_(uint16_t n) {
    if (n >= this->pos_) {
      this->pos_ = 0;
      return;
    }
    memmove(this->buf_, this->buf_ + n, this->pos_ - n);
    this->pos_ -= n;
  }

  uint8_t h0_{0x5A};
  uint8_t h1_{0xA5};
  uint16_t key_vp_{0x1000};
  uint16_t key_{0};
  uint16_t page_{0};
  uint16_t claim_{0xFFFF};
  uint8_t pending_{0};
  uint8_t buf_[3 + 255];
  uint16_t pos_{0};
};

}  // namespace esphome::dwin_tap
