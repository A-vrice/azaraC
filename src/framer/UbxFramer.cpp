#include "UbxFramer.h"
#include "definition/_index.h"
#if defined(__AVR__)
#include "../internal/avr_std/cstring"
#else
#include <cstring>
#endif

namespace azaraC {
namespace internal {

void UbxFramer::reset() {
    _st  = St::SYNC1;
    _pos = 0;
    _ck_a = _ck_b = 0;
}

// 外側のチェックサムが壊れたときだけ、読み捨てた末尾から L1S の先頭候補を復元する。
// 最短の L1S は 48 B なので、保持した 44 B だけで 1 電文が完成することはない。
void UbxFramer::recoverSkipped(uint8_t b) {
    const bool extending = _st == St::RECOVER_PREFIX;
    uint8_t end = extending ? _pos : sizeof(_buf) - 2;
    if (_st == St::CK_B) _buf[end++] = _ck_a;
    _buf[end++] = b;
    UbxFramer::reset();
    for (uint8_t i = 0; i < end; ++i) {
        const uint8_t* p = _buf + i;
        const uint8_t n = end - i;
        if (p[0] != 0xB5 || (n > 1 && p[1] != 0x62)) continue;
        // 破損パケット内は L1S のみを探す。新たに受信した UBX は対象外でも
        // 通常どおり長さを尊重し、ペイロード内の偽同期を拾わない。
        const bool live = extending && i == 0;
        const bool sfrbx = (n <= 2 || p[2] == 0x02) && (n <= 3 || p[3] == 0x13) &&
                           (n <= 4 || p[4] == 40 || p[4] == 44);
        if (n > 5 && p[5] != 0) continue;
        if (!sfrbx && !(live && n == 6 && p[4] > 0 && p[4] <= kMaxSkipPayloadLen)) continue;
        const bool nonTarget = (n > 6 && p[6] != 5) || (n > 8 && p[8] > 1);
        if (!live && nonTarget) continue;

        // numWords まで揃う前に確定すると、偽の候補に続く本物の同期を読み飛ばす。
        if (sfrbx && n < 11) {
            for (uint8_t j = 0; j < n; ++j) _buf[j] = p[j];
            _pos = n;
            _st = St::RECOVER_PREFIX;
            return;
        }

        // 偽候補に次の同期が重なる場合は再走査を優先。他の対象外電文は通常と同じ短い方まで読み捨てる。
        const uint16_t implied = n > 10 ? 8u + 4u * p[10] : p[4];
        if (implied != p[4] && (!nonTarget || memchr(p + 6, 0xB5, n - 6))) continue;

        // コピー先は常に読み取り位置より前なので、同じバッファを使える。
        _class = p[2];
        _id = p[3];
        _len = p[4];
        _limit = static_cast<uint8_t>(_len < implied ? _len : implied);
        _suspect = _len != implied;
        for (uint8_t j = 2; j < n; ++j) {
            _ck_a += p[j];
            _ck_b += _ck_a;
            if (j >= 6) _buf[_pos++] = p[j];
        }
        _st = _len > sizeof(_buf) ? St::SKIP_PAYLOAD : St::PAYLOAD;
        return;
    }
}

bool UbxFramer::feed(uint8_t b, Frame& out) {
    switch (_st) {
    case St::RECOVER_PREFIX:
        if (_pos >= 2 && _pos < 5 && b != 0xB5) {
            _buf[_pos++] = b;
            break;
        }
        recoverSkipped(b);
        break;
    case St::SYNC1:
        if (b == 0xB5) _st = St::SYNC2;
        break;
    case St::SYNC2:
        if (b == 0x62) _st = St::CLASS;
        else if (b != 0xB5) _st = St::SYNC1;
        // この 0xB5 は新フレームの先頭候補なので SYNC2 を維持して取り直す
        break;
    case St::CLASS:
        // SFRBX のヘッダは 02 13 28 00 固定なので、ここに来た 0xB5 は新たな同期候補。フレームを捨てずに取り直す。
        if (b == 0xB5) { _st = St::SYNC2; break; }
        _class = b; _ck_a = _ck_b = 0;
        _ck_a += b; _ck_b += _ck_a;
        _st = St::ID;
        break;
    case St::ID:
        if (b == 0xB5) { _st = St::SYNC2; break; }
        _id = b; _ck_a += b; _ck_b += _ck_a;
        _st = St::LEN_L;
        break;
    case St::LEN_L:
        if (b == 0xB5) { _st = St::SYNC2; break; }
        _len = b; _ck_a += b; _ck_b += _ck_a;
        _st = St::LEN_H;
        break;
    case St::LEN_H:
        _len |= (uint16_t)b << 8;
        _ck_a += b; _ck_b += _ck_a;
        _pos = 0;
        if (_len > 0 && _len <= sizeof(_buf)) {
            _limit = (uint8_t)_len;
            _suspect = false;
            _st = St::PAYLOAD;
        } else if (_len > sizeof(_buf) && _len <= kMaxSkipPayloadLen) {
            _limit = (uint8_t)_len;
            _suspect = false;
            // 45..64 B の対象外 UBX はペイロード内の 0xB5 0x62 に誤同期しないように読み捨てる。
            _st = St::SKIP_PAYLOAD;
        } else {
            _st = (b == 0xB5) ? St::SYNC2 : St::SYNC1;
        }
        break;
    case St::PAYLOAD:
        if (_class == 0x02 && _id == 0x13 && _pos == 4 &&
            _len != 8u + static_cast<uint16_t>(b) * 4u) {
            // どちらが嘘か決め打ちしない: 短い方の示す長さまで読み捨て、
            // チェックサムで落とす。読み捨て中は同期走査しないので
            // ペイロード内の偽同期に引っかからない。
            uint16_t implied = 8u + static_cast<uint16_t>(b) * 4u;
            _limit = (uint8_t)(_len < implied ? _len : implied);
            _suspect = true;
        }
        _buf[_pos++] = b;
        _ck_a += b; _ck_b += _ck_a;
        if (_pos >= _limit) _st = St::CK_A;
        break;
    case St::SKIP_PAYLOAD: {
        // 未使用の復号バッファに末尾 42 B を残し、最後の 2 B はチェックサム用に空ける。
        const uint8_t remaining = _len - _pos;
        if (remaining <= sizeof(_buf) - 2) _buf[sizeof(_buf) - 2 - remaining] = b;
        if (_class == 0x02 && _id == 0x13 && _pos == 4 &&
            _len != 8u + static_cast<uint16_t>(b) * 4u) {
            uint16_t implied = 8u + static_cast<uint16_t>(b) * 4u;
            _limit = (uint8_t)(_len < implied ? _len : implied);
            _suspect = true;
        }
        ++_pos;
        _ck_a += b; _ck_b += _ck_a;
        if (_pos >= _limit) _st = St::CK_A;
        break;
    }
    case St::CK_A:
        if (b != _ck_a) {
            if (_len > sizeof(_buf) && !_suspect) {
                recoverSkipped(b);
            } else {
                reset();
                if (b == 0xB5 && !_suspect) _st = St::SYNC2;
            }
            return false;
        }
        _st = St::CK_B;
        break;
    case St::CK_B:
        if (b != _ck_b && _len > sizeof(_buf) && !_suspect) {
            recoverSkipped(b);
            return false;
        }
        _st = St::SYNC1;
        // 正常な境界候補では b を次フレームの同期候補に残す。
        // 長さ不整合を検出済みのフレームでは b 自体がペイロード内のバイトなので同期候補にしない。
        const bool can_resync = (b == 0xB5) && !_suspect;
        if (b != _ck_b) { if (can_resync) _st = St::SYNC2; return false; }
        if (_len > sizeof(_buf)) { if (can_resync) _st = St::SYNC2; return false; }
        // class=0x02 id=0x13 = RXM-SFRBX
        if (_class != 0x02 || _id != 0x13) { if (can_resync) _st = St::SYNC2; return false; }
        if (!parse(out)) { if (can_resync) _st = St::SYNC2; return false; }
        return true;
    }
    return false;
}

bool UbxFramer::parse(Frame& out) {
    // SFRBX ヘッダ: gnssId(1) svId(1) sigId(1) freqId(1) numWords(1) chn(1) version(1) reserved(1)
    if (_len < 8) return false;
    uint8_t gnssId   = _buf[0];
    uint8_t svId     = _buf[1];
    uint8_t sigId    = _buf[2];
    uint8_t numWords = _buf[4];

    // QZSS は gnssId=5、L1S は sigId=0 か 1
    if (gnssId != 5)  return false;
    if (sigId != 0 && sigId != 1) return false;
    // L1S サブフレーム = 8 ワード × 32 bit = 256 bit（データは 250 bit）。u-blox は詰め物のワードを
    // 1 個足すことがある（numWords=9。実機の azarashi フィクスチャは 8/9 の両方）。それ以外は拒否し、長すぎるフレームが 250 bit の詰めループを越えて余分なワードを持ち込めないようにする。
    if (numWords != 8 && numWords != 9) return false;
    if (_len != 8u + static_cast<uint16_t>(numWords) * 4u) return false;

    // 航法ビットを MSB-first で out.bits[32] へ詰める: 8 ワード × 32 bit = 256、先頭 250 がデータで残りはゼロ詰め。
    // ワードはリトルエンディアンで word の bit31 がサブフレームの先頭ビットなので、各ワードのバイトスワップがそのまま out.bits の該当 4 バイトになる（1 bit ずつの可変シフトループの代わりに直接ストア）。
    // 先頭 7 ワード = 28 バイトは全域データ。word7 は bit 224..249 がデータで byte28-30 が全域、byte31 は上位 2 bit のみ（残り 6 bit はゼロ詰めのまま）。numWords=9 の余剰ワードは無視する。
    memset(out.bits, 0, sizeof(out.bits));
    for (uint8_t w = 0; w < numWords && w < 8; ++w) {
        const uint8_t b0 = _buf[8 + w * 4u + 0], b1 = _buf[8 + w * 4u + 1];
        const uint8_t b2 = _buf[8 + w * 4u + 2], b3 = _buf[8 + w * 4u + 3];
        if (w < 7) {
            out.bits[w * 4u + 0] = b3;
            out.bits[w * 4u + 1] = b2;
            out.bits[w * 4u + 2] = b1;
            out.bits[w * 4u + 3] = b0;
        } else {
            out.bits[28] = b3;
            out.bits[29] = b2;
            out.bits[30] = b1;
            out.bits[31] = (uint8_t)(b0 & 0xC0u);
        }
    }
    // SVID→PRN 変換は数値参照で直接取る（ラベル経由だと AVR で共有バッファコピー+再パースが発生する）。
    const auto prn = def::ublox_qzss_svid_prn_map_lookup_num(svId);
    out.svid = prn.value_or(svId);
    return true;
}

} // namespace internal
} // namespace azaraC
