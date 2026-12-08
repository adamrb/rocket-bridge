#pragma once

// The part of the stand-in that runs in the board line's receive interrupt:
// reads the board's bytes one at a time and says, on a frame's last byte,
// whether it is one of the two requests the board sends all day (the key
// poll, and a write such as the status block). Those are answered from the
// interrupt, with a reply prepared beforehand, a few microseconds after the
// request ends, which is when the display answers. Everything else, and all
// the bookkeeping, stays with the link task.
//
// Kept tiny and inline on purpose (interrupt code). No ESP dependencies:
// tests/test_link.cpp runs it on the host.

#include <cstdint>

namespace esphome::dwin_tap {

struct FastParser {
  enum Kind : uint8_t {
    NONE,   // not the last byte of a good frame
    POLL,   // a read of the key VP, the usual number of words
    WRITE,  // a write (the display answers "OK")
    OTHER,  // some other good frame
  };
  uint8_t h0{0x5A}, h1{0xA5};
  uint16_t key_vp{0x1000};
  uint8_t poll_words{3};

  inline __attribute__((always_inline)) void reset() { this->pos_ = 0; }
  // The VP of the frame feed() just reported.
  inline __attribute__((always_inline)) uint16_t vp() const { return (this->head_[1] << 8) | this->head_[2]; }

  // Unlike Framer this does not rescan after a bad frame: the caller resets
  // it when the line has been idle, and a frame it misses is still answered
  // by the link task.
  inline __attribute__((always_inline)) Kind feed(uint8_t b) {
    if (this->pos_ == 0) {
      if (b == this->h0)
        this->pos_ = 1;
      return NONE;
    }
    if (this->pos_ == 1) {
      this->pos_ = b == this->h1 ? 2 : (b == this->h0 ? 1 : 0);
      return NONE;
    }
    if (this->pos_ == 2) {
      if (b < 3) {
        this->pos_ = 0;
        return NONE;
      }
      this->len_ = b;
      this->crc_ = 0xFFFF;
      this->pos_ = 3;
      return NONE;
    }
    uint16_t i = this->pos_ - 3;  // index into the LEN bytes
    this->pos_++;
    uint16_t pl = this->len_ - 2;  // payload without the CRC
    if (i < pl) {
      if (i < 4)
        this->head_[i] = b;
      uint16_t crc = this->crc_ ^ b;
      for (int k = 0; k < 8; k++)
        crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
      this->crc_ = crc;
      return NONE;
    }
    if (i == pl) {
      this->crc_lo_ = b;
      return NONE;
    }
    this->pos_ = 0;
    if (this->crc_lo_ != (this->crc_ & 0xFF) || b != (this->crc_ >> 8))
      return NONE;
    if (this->head_[0] == 0x82 && pl >= 5)
      return WRITE;
    if (this->head_[0] == 0x83 && pl == 4 && ((this->head_[1] << 8) | this->head_[2]) == this->key_vp &&
        this->head_[3] == this->poll_words)
      return POLL;
    return OTHER;
  }

 protected:
  uint16_t pos_{0};
  uint16_t crc_{0xFFFF};
  uint8_t len_{0};
  uint8_t crc_lo_{0};
  uint8_t head_[4]{};
};

}  // namespace esphome::dwin_tap
