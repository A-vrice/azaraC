"""l1s_archive.py — QZSS公開アーカイブ（.l1s）の読み取り（標準ライブラリのみ）

形式（https://sys.qzss.go.jp/dod/en/archives/slas.html）:
    先頭 1 B = PRN（ファイル全体で 1 回だけ）。
    以降 36 B の繰り返し = 週番号 12 bit + 週内秒 20 bit + L1S メッセージ 250 bit + 予備 6 bit。
"""

from collections.abc import Iterator
from typing import NamedTuple

HEADER_BYTES = 1
RECORD_BYTES = 36
TIME_BYTES = 4


class L1sRecord(NamedTuple):
    prn: int
    week: int
    tow: int
    message: bytes  # 32 B（250 bit + 予備 6 bit）

    @property
    def message_type(self) -> int:
        return self.message[1] >> 2


def iter_l1s_records(data: bytes) -> Iterator[L1sRecord]:
    """全レコードを順に返す。長さが形式に合わない入力は、黙って読み進めず ValueError にする。"""
    body = len(data) - HEADER_BYTES
    if body < 0 or body % RECORD_BYTES:
        raise ValueError(
            f"invalid .l1s size: {len(data)} bytes (expected {HEADER_BYTES} + {RECORD_BYTES} * n)"
        )
    prn = data[0]
    for offset in range(HEADER_BYTES, len(data), RECORD_BYTES):
        head = int.from_bytes(data[offset:offset + TIME_BYTES], "big")
        yield L1sRecord(prn, head >> 20, head & 0xFFFFF,
                        data[offset + TIME_BYTES:offset + RECORD_BYTES])
