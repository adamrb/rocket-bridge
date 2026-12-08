"""Run: python3 -I tests/test_dwin.py"""

import pathlib
import socket
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "tools"))
import decode  # noqa: E402
import dwin  # noqa: E402
import record  # noqa: E402


def frame(body: bytes) -> bytes:
    crc = dwin.crc16_modbus(body)
    return bytes([0x5A, 0xA5, len(body) + 2]) + body + bytes([crc & 0xFF, crc >> 8])


class CrcAndParse(unittest.TestCase):
    def test_real_cinquantotto_frame(self):
        # Most common frame in mitchell-johnson/rocket-cinquantotto's capture.
        raw = bytes.fromhex("5AA509821041000100051654")
        frames = dwin.Framer().feed(raw)
        self.assertEqual(len(frames), 1)
        f = frames[0]
        self.assertTrue(f.crc_ok)
        self.assertEqual((f.kind, f.vp, f.words), ("write", 0x1041, [0x0001, 0x0005]))

    def test_bit_flipped_frame_is_rejected(self):
        # Same frame with the 0x0001 -> 0x8001 flip that capture is full of.
        frames = dwin.Framer().feed(bytes.fromhex("5AA509821041800100051654"))
        self.assertEqual([f.crc_ok for f in frames], [False])

    def test_read_reply(self):
        f = dwin.parse_body(frame(bytes([0x83, 0x10, 0x50, 0x01, 0x00, 0x07]))[3:])
        self.assertEqual((f.kind, f.vp, f.read_len, f.words), ("read-data", 0x1050, 1, [7]))


class Framing(unittest.TestCase):
    def test_split_across_chunks_with_junk(self):
        a = frame(bytes([0x82, 0x10, 0x41, 0x00, 0x5D]))
        b = frame(bytes([0x82, 0x10, 0x42, 0x00, 0x7B]))
        stream = b"\x00\x13" + a + b"\xff" + b
        fr = dwin.Framer()
        got = []
        for i in range(0, len(stream), 5):
            got += fr.feed(stream[i : i + 5])
        self.assertEqual([(f.vp, f.words, f.crc_ok) for f in got], [(0x1041, [0x5D], True), (0x1042, [0x7B], True)])
        self.assertEqual(fr.skipped, 3)

    def test_corrupt_length_does_not_swallow_next_frame(self):
        bad = bytearray(frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01])))
        bad[2] = 0x30  # LEN now claims 48 bytes
        good = frame(bytes([0x82, 0x10, 0x42, 0x00, 0x02]))
        got = dwin.Framer().feed(bytes(bad) + good + bytes(48))
        self.assertIn((0x1042, [2]), [(f.vp, f.words) for f in got if f.crc_ok])


def capture(lines, header="5AA5"):
    """Write a capture file from [(label, frame_bytes)] and return its path."""
    path = pathlib.Path(tempfile.mkdtemp()) / "cap.log"
    rows = [f"2026-10-27T08:00:00.000-07:00 # dwin_tap hello millis=1 header={header} lines=a,b"]
    for i, (label, data) in enumerate(lines):
        rows.append(f"2026-10-27T08:00:{i:02d}.000-07:00 {label} {i} {data.hex().upper()}")
    path.write_text("\n".join(rows) + "\n")
    return path


def run_mode(fn, path, **kw):
    import contextlib
    import io

    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        fn(decode.events([path], **kw))
    return buf.getvalue()


class ReviewFindings(unittest.TestCase):
    def test_overlapping_writes_tracked_per_address(self):
        path = capture(
            [
                ("a", frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01, 0x00, 0x05]))),
                ("a", frame(bytes([0x82, 0x10, 0x42, 0x00, 0x06]))),
                ("a", frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01, 0x00, 0x05]))),
            ]
        )
        out = run_mode(decode.changes, path)
        self.assertIn("0006 -> 0005", out)
        vps = run_mode(decode.vps, path)
        line_1042 = [l for l in vps.splitlines() if " 1042" in l][0]
        self.assertIn("0005 (5)", line_1042)

    def test_write_ack_is_not_a_vp(self):
        f = dwin.parse_body(frame(b"\x82OK")[3:])
        self.assertEqual((f.kind, f.vp), ("ack", None))
        path = capture([("b", frame(b"\x82OK"))] * 3 + [("a", frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01])))])
        out = run_mode(decode.summary, path)
        self.assertRegex(out, r"b: .*\n  -> looks like display -> board")
        self.assertNotIn("4F4B", run_mode(decode.vps, path))

    def test_read_requests_count_as_board_side(self):
        path = capture([("a", frame(bytes([0x83, 0x00, 0x10, 0x04])))] * 3)
        self.assertIn("board -> display", run_mode(decode.summary, path))

    def test_header_from_greeting(self):
        body = bytes([0x82, 0x10, 0x41, 0x00, 0x01])
        crc = dwin.crc16_modbus(body)
        c6 = bytes([0xC6, 0xA5, len(body) + 2]) + body + bytes([crc & 0xFF, crc >> 8])
        path = capture([("a", c6)], header="C6A5")
        evs = [e for e in decode.events([path]) if e[0] == "frame"]
        self.assertEqual([(e[3].vp, e[3].crc_ok) for e in evs], [(0x1041, True)])


class ReviewFindingsRound2(unittest.TestCase):
    def test_greeting_resets_framing_even_with_header_override(self):
        path = pathlib.Path(tempfile.mkdtemp()) / "cap.log"
        good = frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01]))
        path.write_text(
            "2026-10-27T08:00:00.000-07:00 a 1 5AA5FF82\n"
            "2026-10-27T08:00:01.000-07:00 # dwin_tap hello millis=1 header=5AA5 lines=a\n"
            f"2026-10-27T08:00:02.000-07:00 a 2 {good.hex().upper()}\n"
        )
        evs = [e for e in decode.events([path], header=bytes.fromhex("5AA5")) if e[0] == "frame"]
        self.assertEqual([(e[3].vp, e[3].crc_ok) for e in evs], [(0x1041, True)])

    def test_malformed_hex_row_is_skipped(self):
        path = pathlib.Path(tempfile.mkdtemp()) / "cap.log"
        good = frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01]))
        path.write_text(
            "2026-10-27T08:00:00.000-07:00 a 1 5AA\n"
            f"2026-10-27T08:00:02.000-07:00 a 2 {good.hex().upper()}\n"
        )
        evs = [e for e in decode.events([path]) if e[0] == "frame"]
        self.assertEqual(len(evs), 1)

    def test_recorder_drops_partial_row(self):
        tmp = pathlib.Path(tempfile.mkdtemp())
        record.CAPTURES = tmp
        srv = socket.socket()
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        port = srv.getsockname()[1]

        def serve():
            c, _ = srv.accept()
            c.sendall(b"# dwin_tap hello millis=1 header=5AA5 lines=a\na 5 5AA509\na 6 5AA")
            c.close()

        threading.Thread(target=serve, daemon=True).start()
        threading.Thread(target=record.run, args=("127.0.0.1", port, False), daemon=True).start()
        time.sleep(1)
        text = next(tmp.glob("*.log")).read_text()
        self.assertEqual(text.count("\n"), 2)
        self.assertNotIn("5AA\n", text.replace("5AA509", ""))


class ReviewFindingsRound3(unittest.TestCase):
    def test_frames_behind_stuck_length_recovered_at_eof(self):
        path = pathlib.Path(tempfile.mkdtemp()) / "cap.log"
        bad = bytearray(frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01])))
        bad[2] = 0xFF
        good = frame(bytes([0x82, 0x10, 0x42, 0x00, 0x02]))
        path.write_text(f"2026-10-27T08:00:00.000-07:00 a 1 {(bytes(bad) + good).hex().upper()}\n")
        evs = [e for e in decode.events([path]) if e[0] == "frame" and e[3].crc_ok]
        self.assertEqual([(e[3].vp, e[3].words) for e in evs], [(0x1042, [2])])

    def test_header_line_in_rotated_file(self):
        body = bytes([0x82, 0x10, 0x41, 0x00, 0x01])
        crc = dwin.crc16_modbus(body)
        c6 = bytes([0xC6, 0xA5, len(body) + 2]) + body + bytes([crc & 0xFF, crc >> 8])
        path = pathlib.Path(tempfile.mkdtemp()) / "cap.log"
        path.write_text(
            "2026-10-28T00:00:00.000-07:00 #header header=C6A5\n"
            f"2026-10-28T00:00:00.100-07:00 a 1 {c6.hex().upper()}\n"
        )
        evs = [e for e in decode.events([path]) if e[0] == "frame"]
        self.assertEqual([(e[3].vp, e[3].crc_ok) for e in evs], [(0x1041, True)])


class ReviewFindingsRound4(unittest.TestCase):
    def test_recovered_frame_keeps_its_own_time(self):
        path = pathlib.Path(tempfile.mkdtemp()) / "cap.log"
        bad = bytearray(frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01])))
        bad[2] = 0xFF
        good = frame(bytes([0x82, 0x10, 0x42, 0x00, 0x02]))
        path.write_text(
            f"2026-10-27T08:00:01.000-07:00 a 1 {bytes(bad).hex().upper()}\n"
            f"2026-10-27T08:00:05.000-07:00 a 2 {good.hex().upper()}\n"
            "2026-10-27T08:00:09.000-07:00 #mark pressed something\n"
        )
        evs = [e for e in decode.events([path]) if e[0] == "frame" and e[3].crc_ok]
        self.assertEqual(len(evs), 1)
        self.assertEqual(evs[0][1].second, 5)
        self.assertTrue(evs[0][3].recovered)
        self.assertIn("(recovered late)", run_mode(decode.changes, path))

    def test_frame_split_across_until_is_kept(self):
        path = pathlib.Path(tempfile.mkdtemp()) / "cap.log"
        raw = frame(bytes([0x82, 0x10, 0x41, 0x00, 0x01])).hex().upper()
        path.write_text(
            f"2026-10-27T08:00:00.000-07:00 a 1 {raw[:8]}\n"
            f"2026-10-27T08:00:00.010-07:00 a 2 {raw[8:]}\n"
        )
        until = decode.dt.time(8, 0, 0, 5000)
        evs = [e for e in decode.events([path], until=until) if e[0] == "frame" and e[3].crc_ok]
        self.assertEqual(len(evs), 1)

    def test_recorder_ignores_ticks(self):
        tmp = pathlib.Path(tempfile.mkdtemp())
        record.CAPTURES = tmp
        srv = socket.socket()
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        port = srv.getsockname()[1]

        def serve():
            c, _ = srv.accept()
            c.sendall(b"# dwin_tap hello millis=1 header=5AA5 lines=a\n#tick 30000\na 5 5AA509\n")
            time.sleep(0.3)
            c.close()

        threading.Thread(target=serve, daemon=True).start()
        threading.Thread(target=record.run, args=("127.0.0.1", port, True), daemon=True).start()
        time.sleep(1)
        text = next(tmp.glob("*.log")).read_text()
        self.assertNotIn("#tick", text)
        self.assertEqual(text.count("\n"), 2)


class EndToEnd(unittest.TestCase):
    """Fake dwin_tap server -> record.py -> decode.py --changes."""

    def test_record_and_decode(self):
        tmp = pathlib.Path(tempfile.mkdtemp())
        record.CAPTURES = tmp
        decode.CAPTURES = tmp
        srv = socket.socket()
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        port = srv.getsockname()[1]
        temp_92 = frame(bytes([0x82, 0x10, 0x41, 0x00, 0x5C]))
        temp_93 = frame(bytes([0x82, 0x10, 0x41, 0x00, 0x5D]))
        key = frame(bytes([0x83, 0x20, 0x00, 0x01, 0x00, 0x01]))

        def serve():
            c, _ = srv.accept()
            c.sendall(b"# dwin_tap hello millis=1 header=5AA5 lines=d_plus,d_minus\n")
            for i, (label, data) in enumerate(
                [("d_plus", temp_92), ("d_plus", temp_92), ("d_minus", key), ("d_plus", temp_93)]
            ):
                c.sendall(f"{label} {100 + i} {data.hex().upper()}\n".encode())
            time.sleep(0.5)
            c.close()

        threading.Thread(target=serve, daemon=True).start()
        threading.Thread(target=record.run, args=("127.0.0.1", port, False), daemon=True).start()
        deadline = time.time() + 5
        logs = []
        while time.time() < deadline:
            logs = list(tmp.glob("*.log"))
            if logs and logs[0].read_text().count("\n") >= 5:
                break
            time.sleep(0.1)
        self.assertTrue(logs, "recorder wrote nothing")
        evs = [e for e in decode.events(logs) if e[0] == "frame"]
        self.assertEqual(len(evs), 4)
        self.assertTrue(all(e[3].crc_ok for e in evs))
        self.assertEqual([e[3].words for e in evs if e[2] == "d_plus"], [[92], [92], [93]])
        self.assertEqual(evs[2][3].kind, "read-data")


if __name__ == "__main__":
    unittest.main()
