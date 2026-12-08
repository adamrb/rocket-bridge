"""DWIN DGUS II framing and decoding.

Frame on the wire: H0 H1 LEN BODY, where BODY is LEN bytes. With CRC mode on
(the Cinquantotto has it on), the last two BODY bytes are CRC-16/Modbus over
the rest of BODY, low byte first.

Commands seen between a control board and a DGUS display:
  0x82 write VP:  addr(2) data(2n)          board -> display (show a value)
  0x83 read VP:   addr(2) words(1)          request
                  addr(2) words(1) data(2n) reply, and the display's own
                                            "auto upload" when a touch key fires
"""

from __future__ import annotations

from dataclasses import dataclass, field

DEFAULT_HEADER = bytes([0x5A, 0xA5])

# T5L system variables worth naming when they show up.
SYSTEM_VPS = {
    0x0000: "DEV_ID",
    0x0004: "SYS_RESET",
    0x0008: "NOR_FLASH_RW",
    0x000F: "VERSION",
    0x0010: "RTC",
    0x0014: "PIC_NOW",
    0x0016: "TP_STATUS",
    0x0031: "LED_NOW",
    0x0080: "SYS_CFG",
    0x0082: "LED_CONFIG",
    0x0084: "PIC_SET",
    0x009C: "RTC_SET",
    0x00D4: "TOUCH_SIM",
}


def crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


@dataclass
class Frame:
    raw: bytes
    crc_ok: bool
    cmd: int | None = None
    vp: int | None = None
    words: list[int] = field(default_factory=list)
    read_len: int | None = None  # word count on 0x83 frames
    ack: bool = False  # "82 4F 4B": the display's OK after a write
    when: object = None  # arrival time of the first byte, if the caller gave one
    recovered: bool = False  # came out of drain(), so printed later than it happened

    @property
    def kind(self) -> str:
        if self.ack:
            return "ack"
        if self.cmd == 0x82:
            return "write"
        if self.cmd == 0x83:
            return "read-req" if not self.words else "read-data"
        return f"cmd{self.cmd:02X}" if self.cmd is not None else "?"

    def describe(self) -> str:
        name = SYSTEM_VPS.get(self.vp) if self.vp is not None else None
        vp = f"{self.vp:04X}" if self.vp is not None else "----"
        if name:
            vp += f"({name})"
        vals = " ".join(f"{w:04X}" for w in self.words)
        flag = "" if self.crc_ok else " BAD-CRC"
        if self.recovered:
            flag += " (recovered late)"
        return f"{self.kind:<9} {vp} {vals}{flag}"


def parse_body(body: bytes, crc: bool = True) -> Frame:
    """Decode one frame body (everything after the LEN byte)."""
    raw = body
    ok = True
    if crc:
        if len(body) < 3:
            return Frame(raw=raw, crc_ok=False)
        payload, tail = body[:-2], body[-2:]
        ok = crc16_modbus(payload) == (tail[0] | tail[1] << 8)
        body = payload
    if not body:
        return Frame(raw=raw, crc_ok=ok)
    f = Frame(raw=raw, crc_ok=ok, cmd=body[0])
    if body == b"\x82OK":
        f.ack = True
    elif f.cmd == 0x82 and len(body) >= 3:
        f.vp = body[1] << 8 | body[2]
        f.words = _words(body[3:])
    elif f.cmd == 0x83 and len(body) >= 4:
        f.vp = body[1] << 8 | body[2]
        f.read_len = body[3]
        f.words = _words(body[4:])
    return f


def _words(data: bytes) -> list[int]:
    return [data[i] << 8 | data[i + 1] for i in range(0, len(data) - 1, 2)]


def parse_header(hello: str) -> bytes | None:
    """Pull the header out of the device greeting ("... header=5AA5 ...")."""
    for token in hello.split():
        if token.startswith("header="):
            try:
                h = bytes.fromhex(token[7:])
            except ValueError:
                return None
            return h if len(h) == 2 else None
    return None


class Framer:
    """Byte-stream reassembler. Feed bytes, get Frames back.

    Each buffered byte remembers the timestamp it arrived with, and a frame
    takes the timestamp of its first byte, so frames recovered late (drain)
    still carry the time they were actually on the wire."""

    def __init__(self, header: bytes = DEFAULT_HEADER, crc: bool = True):
        self.header = header
        self.crc = crc
        self.buf = bytearray()
        self.stamps: list = []  # one per byte in buf
        self.skipped = 0  # bytes discarded while hunting for a header

    def _drop(self, n: int) -> None:
        del self.buf[:n]
        del self.stamps[:n]

    def feed(self, data: bytes, when=None) -> list[Frame]:
        self.buf.extend(data)
        self.stamps.extend([when] * len(data))
        out: list[Frame] = []
        while True:
            i = self.buf.find(self.header)
            if i < 0:
                keep = 1 if self.buf[-1:] == self.header[:1] else 0
                self.skipped += len(self.buf) - keep
                self._drop(len(self.buf) - keep)
                return out
            if i:
                self.skipped += i
                self._drop(i)
            if len(self.buf) < 3:
                return out
            n = self.buf[2]
            if len(self.buf) < 3 + n:
                return out
            frame = parse_body(bytes(self.buf[3 : 3 + n]), self.crc)
            frame.when = self.stamps[0]
            if frame.crc_ok:
                self._drop(3 + n)
            else:
                # A corrupt LEN would swallow good frames behind it; step one
                # byte and hunt for the next header instead.
                self._drop(1)
            out.append(frame)

    def drain(self) -> list[Frame]:
        """End of stream: a corrupt LEN may still be waiting for bytes that
        will never come, with whole frames queued behind it. Step past the
        stuck candidate and rescan until the buffer is used up."""
        out: list[Frame] = []
        while self.buf:
            self.skipped += 1
            self._drop(1)
            out += self.feed(b"")
        for frame in out:
            frame.recovered = True
        return out
