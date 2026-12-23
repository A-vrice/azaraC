// デコーダ共通部（CRC、ビット抽出、時刻解決）

#include "Decoder.h"
#if defined(__AVR__)
#include <avr/pgmspace.h>   // PROGMEM ニブル表（crc24q の AVR 版）
#endif

namespace azaraC {
namespace internal {

// CRC-24Q  (generator 0x1864CFB, GPS/QZSS standard)
static constexpr uint32_t CRC24Q_POLY = 0x1864CFBu;

// ニブル表の 1 項目: 4 bit の {i, 0000} を MSB-first, init=0 で取り込んだ結果。
// 1 bit ずつの `crc <<= 1; if (crc & 0x1000000) crc ^= POLY;` を 4 回ぶん。表はここから生成する（手書き定数を置かない）。
static constexpr uint32_t crc24qT4(uint32_t i) {
    uint32_t c = i << 20;
    for (uint8_t k = 0; k < 4; ++k) {
        c <<= 1;
        if (c & 0x1000000u) c ^= CRC24Q_POLY;
    }
    return c & 0xFFFFFFu;
}

#if defined(__AVR__)
// AVR: 32 bit の `>> 20` / `<< 4` は -Os でも LSR/ROR の回転ループに展開される。
// そこで 24 bit レジスタを 3 バイトへ分割して 8 bit 演算だけで回し、ニブル表も Flash へ 3 分割で置く。
#define AZARAC_CRC24Q_T4B(BYTE) \
    (uint8_t)(crc24qT4(0)  >> (BYTE)), (uint8_t)(crc24qT4(1)  >> (BYTE)), \
    (uint8_t)(crc24qT4(2)  >> (BYTE)), (uint8_t)(crc24qT4(3)  >> (BYTE)), \
    (uint8_t)(crc24qT4(4)  >> (BYTE)), (uint8_t)(crc24qT4(5)  >> (BYTE)), \
    (uint8_t)(crc24qT4(6)  >> (BYTE)), (uint8_t)(crc24qT4(7)  >> (BYTE)), \
    (uint8_t)(crc24qT4(8)  >> (BYTE)), (uint8_t)(crc24qT4(9)  >> (BYTE)), \
    (uint8_t)(crc24qT4(10) >> (BYTE)), (uint8_t)(crc24qT4(11) >> (BYTE)), \
    (uint8_t)(crc24qT4(12) >> (BYTE)), (uint8_t)(crc24qT4(13) >> (BYTE)), \
    (uint8_t)(crc24qT4(14) >> (BYTE)), (uint8_t)(crc24qT4(15) >> (BYTE))

static const uint8_t PROGMEM CRC24Q_T4B2[16] = { AZARAC_CRC24Q_T4B(16) };
static const uint8_t PROGMEM CRC24Q_T4B1[16] = { AZARAC_CRC24Q_T4B(8) };
static const uint8_t PROGMEM CRC24Q_T4B0[16] = { AZARAC_CRC24Q_T4B(0) };
#undef AZARAC_CRC24Q_T4B

uint32_t Decoder::crc24q(const uint8_t* data, uint16_t bit_len) {
    uint8_t c0 = 0, c1 = 0, c2 = 0;   // 24 bit レジスタ（c2 が上位バイト）
    const uint16_t nibbles = bit_len >> 2;
    for (uint16_t n = 0; n < nibbles; ++n) {
        const uint8_t nib = (n & 1u) ? (data[n >> 1] & 0x0Fu) : (uint8_t)(data[n >> 1] >> 4);
        const uint8_t idx = (uint8_t)((c2 >> 4) ^ nib);
        const uint8_t n0 = c0, n1 = c1, n2 = c2;
        c0 = (uint8_t)((n0 << 4) ^ pgm_read_byte(&CRC24Q_T4B0[idx]));
        c1 = (uint8_t)((((n1 & 0x0Fu) << 4) | (n0 >> 4)) ^ pgm_read_byte(&CRC24Q_T4B1[idx]));
        c2 = (uint8_t)((((n2 & 0x0Fu) << 4) | (n1 >> 4)) ^ pgm_read_byte(&CRC24Q_T4B2[idx]));
    }
    // 端数（bit_len & 3 bit）は表の対象外なのでビット直列のまま処理する。
    const uint8_t rem = bit_len & 3u;
    if (rem) {
        uint8_t byte = data[nibbles >> 1];
        if (nibbles & 1u) byte = (uint8_t)(byte << 4);   // 端数は下位ニブルの上位 rem bit
        byte &= (uint8_t)(0xFFu << (8u - rem));
        c2 ^= byte;
        for (uint8_t j = 0; j < rem; ++j) {
            const uint8_t carry = (uint8_t)(c2 >> 7);
            c2 = (uint8_t)((c2 << 1) | (c1 >> 7));
            c1 = (uint8_t)((c1 << 1) | (c0 >> 7));
            c0 = (uint8_t)(c0 << 1);
            if (carry) { c0 ^= 0xFBu; c1 ^= 0x4Cu; c2 ^= 0x86u; }   // POLY 0x1864CFB の下位 24 bit
        }
    }
    return ((uint32_t)c2 << 16) | ((uint32_t)c1 << 8) | c0;
}

#else

// host: 32 bit シフトが 1 命令で済むので 32 bit 表をそのまま使う。
static constexpr uint32_t CRC24Q_T4[16] = {
    crc24qT4(0),  crc24qT4(1),  crc24qT4(2),  crc24qT4(3),
    crc24qT4(4),  crc24qT4(5),  crc24qT4(6),  crc24qT4(7),
    crc24qT4(8),  crc24qT4(9),  crc24qT4(10), crc24qT4(11),
    crc24qT4(12), crc24qT4(13), crc24qT4(14), crc24qT4(15),
};

uint32_t Decoder::crc24q(const uint8_t* data, uint16_t bit_len) {
    uint32_t crc = 0;
    const uint16_t nibbles = bit_len >> 2;
    for (uint16_t n = 0; n < nibbles; ++n) {
        const uint8_t nib = (n & 1u) ? (data[n >> 1] & 0x0Fu) : (uint8_t)(data[n >> 1] >> 4);
        crc = ((crc << 4) & 0xFFFFFFu) ^ CRC24Q_T4[((crc >> 20) ^ nib) & 0x0Fu];
    }
    // 端数（bit_len & 3 bit）は表の対象外なのでビット直列のまま処理する。
    const uint8_t rem = bit_len & 3u;
    if (rem) {
        uint8_t byte = data[nibbles >> 1];
        if (nibbles & 1u) byte = (uint8_t)(byte << 4);   // 端数は下位ニブルの上位 rem bit
        byte &= (uint8_t)(0xFFu << (8u - rem));
        crc ^= (uint32_t)byte << 16;
        for (uint8_t j = 0; j < rem; ++j) {
            crc <<= 1;
            if (crc & 0x1000000u) crc ^= CRC24Q_POLY;
        }
    }
    return crc & 0xFFFFFFu;
}
#endif

uint32_t Decoder::messageIdentity(uint8_t* bits) {
    const uint8_t mt = (uint8_t)((bits[1] >> 2) & 0x3Fu);   // MT = frame bit 8..13（byte 1 の上位 6 bit）
    if (mt != 44) return crc24q(bits + 1, 212);
    // SD（byte 1 の下位 2 bit + byte 2 = frame bit 14..23）だけゼロにして digest を取る。
    // 32 B のフレームをコピーしないよう、対象 2 バイトを外して取ったあと戻す（呼び出し側から見てフレームは不変）。
    const uint8_t sd_hi = bits[1];
    const uint8_t sd_lo = bits[2];
    bits[1] &= 0xFCu;
    bits[2]  = 0x00u;
    const uint32_t identity = crc24q(bits + 1, 212);
    bits[1] = sd_hi;
    bits[2] = sd_lo;
    return identity;
}

uint32_t Decoder::getBits(const uint8_t* buf, uint16_t start, uint8_t len) {
    // OOB は 0 を返して oob_ を立て、decode() 側で弾く（組込みなので assert は使わない）。
    // 上限は 250 ではなく 256: Frame::bits は 256 bit 幅で、bit 250-255 は詰め物。
    // len > 32 は戻り値型に収まらない（AVR の 16bit start+len ラップも (uint32_t) ワイド化で防ぐ）。
    if (len > 32 || (uint32_t)start + len > 256u) { oob_ = true; return 0; }
    // 1 bit ずつ詰める代わりに「先頭の中途バイト → フルバイト列 → 末尾の中途バイト」で組み立てる。
    // AVR の可変シフトは回転ループに展開され 50-60 cycles/bit かかるため、固定シフト数回へ置き換えて呼び出しごとのコストをビット長にほぼ比例させる。
    uint32_t val = 0;
    uint8_t  rem = len;
    uint16_t pos = start;
    const uint8_t head_shift = start & 7u;
    if (head_shift != 0) {
        const uint8_t take = 8u - head_shift;                 // 先頭バイトから取れる残りビット数
        const uint8_t avail = rem < take ? rem : take;
        val = (uint32_t)(buf[pos >> 3] & (0xFFu >> head_shift)) >> (take - avail);
        rem -= avail;
        pos += avail;                                          // バイト境界へ
    }
    while (rem >= 8) {
        val = (val << 8) | buf[pos >> 3];
        rem -= 8;
        pos += 8;
    }
    if (rem != 0) {
        val = (val << rem) | (uint8_t)(buf[pos >> 3] >> (8u - rem));
    }
    return val;
}

// 64 bit 抽出（MSB-first, 0 始まり）— 32 bit を超えるフィールド用
uint64_t Decoder::getBits64(const uint8_t* buf, uint16_t start, uint8_t len) {
    // getBits() と同じく、範囲外は 0 を返して oob_ を立てる
    if (len > 64 || (uint32_t)start + len > 256u) { oob_ = true; return 0; }
    uint64_t val = 0;
    uint8_t  rem = len;
    uint16_t pos = start;
    const uint8_t head_shift = start & 7u;
    if (head_shift != 0) {
        const uint8_t take = 8u - head_shift;
        const uint8_t avail = rem < take ? rem : take;
        val = (uint64_t)(buf[pos >> 3] & (0xFFu >> head_shift)) >> (take - avail);
        rem -= avail;
        pos += avail;
    }
    while (rem >= 8) {
        val = (val << 8) | buf[pos >> 3];
        rem -= 8;
        pos += 8;
    }
    if (rem != 0) {
        val = (val << rem) | (uint8_t)(buf[pos >> 3] >> (8u - rem));
    }
    return val;
}

namespace {
// mp は 0..11 (March=0 .. February=11)。AVR の unsigned int は 16-bit なので、`-9u` を式に直接置くと 65527 になり、Jan/Feb が 65537/65538 になる。
constexpr uint32_t civilMonth(uint32_t mp) {
    return mp < 10u ? mp + 3u : mp - 9u;
}
static_assert(civilMonth(0u)  == 3u,  "civilMonth March");
static_assert(civilMonth(9u)  == 12u, "civilMonth December");
static_assert(civilMonth(10u) == 1u,  "civilMonth January must not wrap on 16-bit int");
static_assert(civilMonth(11u) == 2u,  "civilMonth February must not wrap on 16-bit int");

// 月別日数（閏年込み）。表を持たず AVR の SRAM を使わない。m は 1..12。
constexpr uint8_t daysInMonth(uint32_t y, uint32_t m) {
    if (m == 2u) {
        return ((y % 4u == 0u && y % 100u != 0u) || y % 400u == 0u) ? 29u : 28u;
    }
    return (m == 4u || m == 6u || m == 9u || m == 11u) ? 30u : 31u;
}
static_assert(daysInMonth(2024u, 2u) == 29u, "leap February");
static_assert(daysInMonth(2023u, 2u) == 28u, "common February");
static_assert(daysInMonth(2000u, 2u) == 29u, "400-year leap");
static_assert(daysInMonth(1900u, 2u) == 28u, "100-year common");
static_assert(daysInMonth(2024u, 4u) == 30u, "April");
static_assert(daysInMonth(2024u, 12u) == 31u, "December");
} // namespace

// 非AVR: Hinnant era 法 (u32)。定数除算はコンパイラが乗算展開するためこの形が最速。
// AVR: era（400 年ブロック）の u32 除算だけを引き算ループ（≤24 回）に置き換える。
// avr-gcc は u32/定数 を __udivmodsi4 呼び出しで実装するので、era 1 回の除算を消すだけで呼び出し 2 回分（era と doe 再計算）が消える。
// 出力は全入力で非AVR版と同一（test/core/test_time_equivalence.cpp が全日スイープで検証）。
void Decoder::civil_from_days(uint32_t days_since_1970, uint32_t& y, uint32_t& m, uint32_t& d) {
    uint32_t z = days_since_1970 + 719468u;
#if defined(__AVR__)
    uint32_t era = 0;
    while (z >= 146097u) { z -= 146097u; ++era; }
    uint32_t doe = z;
#else
    uint32_t era = z / 146097u;
    uint32_t doe = z - era * 146097u;
#endif
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    y = yoe + era * 400u;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    d = doy - (153u * mp + 2u) / 5u + 1u;
    m = civilMonth(mp);
    y += (m <= 2u);
}

uint32_t Decoder::days_from_civil(uint32_t y, uint32_t m, uint32_t d) {
    y -= (m <= 2u);
#if defined(__AVR__)
    // y ≤ 65535（実用域）は u16 演算で解く: u16/定数 は乗算展開され __udivmodsi4 を呼ばない。
    // 除算の被除数はすべて u16 に収まる（y16 ≤ 65535、yoe ≤ 399、153*(m±3)+2 ≤ 1838）。
    if (y <= 65535u) {
        const uint16_t y16 = (uint16_t)y;
        const uint16_t era = (uint16_t)(y16 / 400u);
        const uint16_t yoe = (uint16_t)(y16 - (uint16_t)(era * 400u));
        const uint16_t mm = (uint16_t)(m > 2u ? m - 3u : m + 9u);
        const uint16_t doy = (uint16_t)((153u * mm + 2u) / 5u + d - 1u);
        return (uint32_t)era * 146097u
             + ((uint32_t)yoe * 365u + yoe / 4u - yoe / 100u + doy) - 719468u;
    }
#endif
    uint32_t era = y / 400u;
    uint32_t yoe = y - era * 400u;
    // (uint32_t)-3u は AVR の 16 bit int では 65533 になるので、civilMonth と同じく分岐の中で引く。
    uint32_t doy = (153u * (m > 2u ? m - 3u : m + 9u) + 2u) / 5u + d - 1u;
    uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097u + doe - 719468u;
}

LatLon Decoder::extractLatLon(const uint8_t* buf, uint16_t start) {
    LatLon ll{};
    ll.lat_ns  = getBits(buf, start,      1);
    ll.lat_deg = getBits(buf, start +  1, 7);
    ll.lat_min = getBits(buf, start +  8, 6);
    ll.lat_sec = getBits(buf, start + 14, 6);
    ll.lon_ew  = getBits(buf, start + 20, 1);
    ll.lon_deg = getBits(buf, start + 21, 8);
    ll.lon_min = getBits(buf, start + 29, 6);
    ll.lon_sec = getBits(buf, start + 35, 6);
    return ll;
}

TimeFields Decoder::extractDHM(const uint8_t* buf, uint16_t start, uint32_t report_unix,
                               uint32_t future_margin_sec) {
    uint8_t d = getBits(buf, start,      5);
    uint8_t h = getBits(buf, start +  5, 5);
    uint8_t m = getBits(buf, start + 10, 6);
    return resolveTime(0, d, h, m, report_unix, future_margin_sec);
}

TimeFields Decoder::resolveTime(uint8_t month, uint8_t day, uint8_t hour, uint8_t minute, uint32_t report_unix,
                                uint32_t future_margin_sec) {
    TimeFields t{month, day, hour, minute, 0};
    // 範囲外（day 1-31 / hour 0-23 / minute 0-59 / month 0-12）はフィールドを 0 化して拒否。
    if (day < 1 || day > 31 || hour > 23 || minute > 59 || (month > 12 && month != 0)) {
        t.day = t.hour = t.minute = 0;
        return t;
    }

    // 基準時刻が無効（< 2000-01-01）なら年解決を飛ばす。unix_time は 0 のまま（生フィールドは保持）。
    if (report_unix < 946684800u) {
        return t;
    }

    const uint32_t base_unix = report_unix;
    const uint32_t base_days = base_unix / 86400u;
    uint32_t y, m, d;
    civil_from_days(base_days, y, m, d);

    // 暦に存在しない日付（2/30・4/31・平年 2/29 等）は未解決（unix_time=0、生フィールド保持）に倒す。
    // 黙って別月日へ正規化すると誤った日付が「確定値」として出力されるため（仕様 Table 4.1.2-5 等の範囲は月別日数）。
    // 検証済みの (ry,rm,day) は正規化不要なので days_from_civil を直接使う。
    auto finish = [&](uint32_t ry, uint32_t rm) -> TimeFields {
        t.month = rm;
        t.day = day;
        // u32 epoch 飽和（F5）: 2106 年超は unix_time だけ 0 にし、暦フィールドは保持する。
        const uint64_t ts64 = (uint64_t)days_from_civil(ry, rm, day) * 86400u
                            + (uint32_t)hour * 3600u + (uint32_t)minute * 60u;
        t.unix_time = ts64 > 0xFFFFFFFFull ? 0u : (uint32_t)ts64;
        return t;
    };

    if (month != 0) {
        // 月あり（MDHM）: 基準時刻から年を決め、月跨ぎを補正する。
        int32_t diff = (int32_t)month - (int32_t)m;
        if      (diff >  6) y--;
        else if (diff < -6) y++;
        if (day > daysInMonth(y, month)) return t;   // 暦外 → 未解決
        return finish(y, month);
    }

    // 月なし（DHM のみ）: report_unix に最も近い有効な (day,hour,minute) を選ぶ。
    // future_margin_sec の余裕は時計のずれと月境界を吸収する（01/31 23:00 の通報 + 02/01 02:00 の事象 → 2 月）。
    // 余裕を超えたら古い通報とみなし、直近の過去の出現へ落とす。
    uint32_t best_y = y, best_m = m;
    uint64_t best_diff = ~0ull;
    bool have_best = false;
    for (int8_t dm = -1; dm <= 1; ++dm) {
        int32_t cm = (int32_t)m + dm;
        uint32_t cy = y, cand_m;
        if      (cm <= 0) { cand_m = 12; cy = y - 1; }
        else if (cm >= 13) { cand_m = 1;  cy = y + 1; }
        else              { cand_m = (uint32_t)cm; }
        if (day > daysInMonth(cy, cand_m)) continue;   // 暦外の候補は失格（閏年は候補年で判定）
        const uint64_t ts64 = (uint64_t)days_from_civil(cy, cand_m, day) * 86400u
                            + (uint32_t)hour * 3600u + (uint32_t)minute * 60u;
        // 64 bit で比較し、u32 を超える候補も選べるようにする（unix_time の飽和は finish() で行う）。
        const uint64_t diff = ts64 > base_unix ? ts64 - base_unix : base_unix - ts64;
        if (diff < best_diff) { best_diff = diff; best_y = cy; best_m = cand_m; have_best = true; }
    }
    if (!have_best) return t;   // 防御: 3 候補すべて暦外（通常は到達しない）
    if (best_diff <= future_margin_sec) {
        return finish(best_y, best_m);
    }

    // 古い通報: report_unix 以前の直近の有効な出現へ落とす（未来には置かない）。
    // 暦外日を正規化で飛ばさないよう有効月だけを遡る（13 か月＝1 年で必ず day≤31 の有効月がある）。
    uint32_t sy = y, sm = m;
    for (uint8_t k = 0; k < 13; ++k) {
        if (day <= daysInMonth(sy, sm)) {
            const uint64_t ts64 = (uint64_t)days_from_civil(sy, sm, day) * 86400u
                                + (uint32_t)hour * 3600u + (uint32_t)minute * 60u;
            if (ts64 <= base_unix) return finish(sy, sm);
        }
        if (sm == 1u) { sm = 12u; sy--; } else { sm--; }
    }
    return t;   // 防御: 有効な過去が見つからない → 未解決
}

TimeFields Decoder::resolveArrivalTime(uint16_t raw, uint32_t base_unix) {
    TimeFields t{};
    if (raw == 0) return t;

    uint8_t next = (raw >> 11) & 1;
    uint8_t hour = (raw >>  6) & 0x1F;
    uint8_t min  = raw & 0x3F;

    if (hour > 23 || min > 59) return t;

    // 基準時刻が無効（< 2000-01-01）なら年・月の解決を飛ばす。unix_time, month, day は 0 のまま。
    if (base_unix < 946684800u) {
        t.hour = hour;
        t.minute = min;
        return t;
    }

    uint32_t base_days = base_unix / 86400u;
    uint32_t arrival_days = base_days + next;
    uint32_t y, m, d;
    civil_from_days(arrival_days, y, m, d);

    t.day = d;
    t.month = m;
    t.hour = hour;
    t.minute = min;
    const uint64_t ts64 = (uint64_t)arrival_days * 86400u + (uint32_t)hour * 3600u + (uint32_t)min * 60u;
    t.unix_time = ts64 > 0xFFFFFFFFull ? 0u : (uint32_t)ts64;   // 超過時は hour/minute/month/day を保持
    return t;
}

uint8_t Decoder::readNotifications(const uint8_t* b, uint16_t start, uint16_t* notification) {
    uint8_t count = 0;
    for (uint8_t i = 0; i < 3; ++i) {
        uint16_t co = getBits(b, start + i * 9, 9);
        if (co == 0) break;
        notification[count++] = co;
    }
    return count;
}

bool Decoder::decode(const Frame& frame, Message& out, uint32_t report_unix) {
    oob_ = false;
    out.clear();
    out.svid    = frame.svid;
    const uint8_t* bits = frame.bits;

    // L1S サブフレーム: CRC-24Q は bit [0..225] を覆い、CRC は [226..249] に格納
    uint32_t calc = crc24q(bits, 226);
    uint32_t recv = getBits(bits, 226, 24);
    if (calc != recv) {
        // 壊れたフレームのヘッダ由来の値を残さない。svid の書き込みを CRC 後へ移すと
        // frame が CRC 呼び出し越しに生き、スタックが 80B → 96B に増える（host -Os）。
        out.svid = 0;
        return false;
    }

    out.crc24   = recv;

    uint8_t preamble = getBits(bits, 0, 8);
    if (preamble != 0x53 && preamble != 0x9A && preamble != 0xC6) return false;  // IS-QZSS-L1S-009 §4.1.1.2

    uint8_t mt = getBits(bits, 8, 6);
    out.msg_type = mt;

    if (mt == 44) {
#if (AZARAC_ENABLE_DCX_CAMF)
        bool ok = decodeDcx(bits, out, report_unix);
        return ok && !oob_;
#else
        out.unsupported_reason = UnsupportedReason::DisabledAtCompileTime;
        return false;
#endif
    }
    if (mt == 43) { bool ok = decodeQzqsm(bits, out, report_unix); return ok && !oob_; }
    out.unsupported_reason = UnsupportedReason::UnknownCategory;
    return false;
}

} // namespace internal
} // namespace azaraC
