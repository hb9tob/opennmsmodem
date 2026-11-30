"""The monitor shows received text only; binary data is replaced by a note."""

import codecs
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import modem_stats as ms  # noqa: E402


def new_decoder():
    return codecs.getincrementaldecoder("utf-8")("replace")


class MonitorTextTest(unittest.TestCase):
    def test_plain_text_is_shown(self):
        self.assertEqual(ms.monitor_text(new_decoder(), b"Hello CQ\r\n"), ("Hello CQ\r\n", False))

    def test_binary_block_is_not_shown(self):
        raw = bytes([0x3f, 0x63, 0x59, 0x30, 0x92, 0x37, 0x5f, 0x72, 0x74, 0x80, 0xff, 0x0e, 0x13])
        self.assertEqual(ms.monitor_text(new_decoder(), raw), ("", True))

    def test_control_characters_are_dropped_from_text(self):
        text = "QSO with TEST4\x07 is complete, 73 de TEST0"
        self.assertEqual(ms.monitor_text(new_decoder(), text.encode()), ("QSO with TEST4 is complete, 73 de TEST0", False))

    def test_utf8_split_across_chunks_is_kept(self):
        decoder = new_decoder()
        data = "señal".encode("utf-8")
        first, _ = ms.monitor_text(decoder, data[:-1])
        second, _ = ms.monitor_text(decoder, data[-1:])
        self.assertEqual(first + second, "señal")

    def test_empty_chunk_gives_nothing(self):
        self.assertEqual(ms.monitor_text(new_decoder(), b""), ("", False))


if __name__ == "__main__":
    unittest.main()
