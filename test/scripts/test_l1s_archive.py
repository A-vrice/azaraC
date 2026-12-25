#!/usr/bin/env python3
""".l1s アーカイブ読み取りの回帰テスト（標準ライブラリのみ、azarashi 不要）。"""

import json
import re
import unittest
from pathlib import Path

from l1s_archive import iter_l1s_records

ROOT = Path(__file__).resolve().parents[2]
PRN = 184
WEEK = 2295
FIRST_TOW = 604798  # 3 件目で週を跨ぐ


def real_messages() -> list[bytes]:
    """実電文（MT=43 と MT=44）を 32 B の L1S メッセージとして返す。"""
    messages = []
    for name in ("dcr_vectors.json", "dcx_vectors.json"):
        vectors = json.loads((ROOT / "test" / "data" / name).read_text(encoding="utf-8"))
        for vector in vectors[:20]:
            payload = re.fullmatch(r"\$QZQSM,\d+,([0-9A-Fa-f]{63})\*[0-9A-Fa-f]{2}", vector["nmea"]).group(1)
            messages.append(bytes.fromhex(payload + "0"))
    return messages


def build_archive(messages: list[bytes]) -> bytes:
    out = bytearray([PRN])
    for i, message in enumerate(messages):
        seconds = WEEK * 604800 + FIRST_TOW + i
        out += (((seconds // 604800) << 20) | (seconds % 604800)).to_bytes(4, "big")
        out += message
    return bytes(out)


class L1sArchiveTest(unittest.TestCase):
    def setUp(self):
        self.messages = real_messages()
        self.records = list(iter_l1s_records(build_archive(self.messages)))

    def test_every_message_is_read_back_unchanged(self):
        # 先頭の 1 件だけ合う刻みの誤りを通さないよう、全件を順序ごと照合する。
        self.assertEqual([r.message for r in self.records], self.messages)

    def test_message_types(self):
        self.assertEqual([r.message_type for r in self.records], [43] * 20 + [44] * 20)

    def test_prn_comes_from_the_file_header(self):
        self.assertEqual({r.prn for r in self.records}, {PRN})

    def test_week_and_time_of_week(self):
        self.assertEqual([(r.week, r.tow) for r in self.records[:3]],
                         [(WEEK, 604798), (WEEK, 604799), (WEEK + 1, 0)])

    def test_header_only_file_has_no_records(self):
        self.assertEqual(list(iter_l1s_records(bytes([PRN]))), [])

    def test_unexpected_sizes_are_rejected(self):
        archive = build_archive(self.messages)
        for data in (b"", archive[:-1], archive + b"\x00"):
            with self.subTest(size=len(data)), self.assertRaisesRegex(ValueError, "invalid .l1s size"):
                list(iter_l1s_records(data))


if __name__ == "__main__":
    unittest.main()
