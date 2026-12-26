// 複数のテストファイルで共有するヘルパー関数・クラス

#ifndef TEST_HELPERS_H
#define TEST_HELPERS_H

#define ARDUINO 0
#include "../src/azaraC.h"
#include "../src/decoder/Decoder.h"
#include "../src/framer/NmeaFramer.h"
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cassert>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace azaraC;
using namespace azaraC::internal;

// ビット操作ヘルパー

inline void setBits(uint8_t* buf, uint16_t start, uint8_t len, uint32_t value) {
    if (len == 0) return;
    for (int i = static_cast<int>(len) - 1; i >= 0; --i) {
        uint16_t pos = start + (len - 1 - i);
        if ((value >> i) & 1) buf[pos >> 3] |=  (1 << (7 - (pos & 7)));
        else                  buf[pos >> 3] &= ~(1 << (7 - (pos & 7)));
    }
}

// UBX SFRBX パケット生成

inline std::vector<uint8_t> makeUbxSfrbx(uint8_t svId, const uint8_t* nav_bits) {
    std::vector<uint8_t> out;
    out.push_back(0xB5); out.push_back(0x62); // SYNC
    out.push_back(0x02); out.push_back(0x13); // CLASS/ID (RXM-SFRBX)

    uint16_t len = 8 + 8 * 4; // header(8) + 8 words(32)
    out.push_back(len & 0xFF);
    out.push_back(len >> 8);

    // ヘッダ
    out.push_back(5);    // gnssId (QZSS)
    out.push_back(svId); // svId
    out.push_back(0);    // sigId (L1S)
    out.push_back(0);    // freqId
    out.push_back(8);    // numWords
    out.push_back(0);    // chn
    out.push_back(1);    // version
    out.push_back(0);    // reserved

    // ペイロード（8 ワード）
    for (int w = 0; w < 8; ++w) {
        uint32_t val = 0;
        for (int b = 0; b < 32; ++b) {
            int bit_idx = w * 32 + b;
            if (bit_idx < 250) {
                if (nav_bits[bit_idx / 8] & (0x80u >> (bit_idx % 8))) {
                    val |= (1u << (31 - b));
                }
            }
        }
        out.push_back(val & 0xFF);
        out.push_back((val >> 8) & 0xFF);
        out.push_back((val >> 16) & 0xFF);
        out.push_back(val >> 24);
    }

    // チェックサム
    uint8_t cka = 0, ckb = 0;
    for (size_t i = 2; i < out.size(); ++i) {
        cka += out[i];
        ckb += cka;
    }
    out.push_back(cka);
    out.push_back(ckb);

    return out;
}

// NMEA QZQSM 文生成第1引数は PRN（QZS の 183-191）でも生の Satellite ID（下位 6bit、53-63）でもよい。
// 電文に載るのは下位 7bit の2桁10進だけなので `& 0x7F` に落として書く（FRAME 側は `| 0x80` で PRN に戻す）。
// 受信側は 6bit を超える値（64 以上）を拒否する。
inline std::string makeNmeaQzqsm(uint8_t svid, const uint8_t* nav_bits) {
    assert((svid & 0x7F) <= 63);
    char buf[256];
    snprintf(buf, sizeof(buf), "QZQSM,%02u,", static_cast<unsigned>(svid & 0x7F));
    std::string s = "$";
    s += buf;
    // 31 バイト分（hex 62 文字）を出力
    for (int i = 0; i < 31; ++i) {
        char hex[3];
        snprintf(hex, sizeof(hex), "%02X", nav_bits[i]);
        s += hex;
    }
    // 残り 2 bit を 1 ニブル（hex 1 文字）で出力
    char hex[2];
    snprintf(hex, sizeof(hex), "%01X", (nav_bits[31] >> 4) & 0xF);
    s += hex;

    uint8_t xsum = 0;
    for (size_t i = 1; i < s.size(); ++i) {
        xsum ^= (uint8_t)s[i];
    }

    char tail[6];
    snprintf(tail, sizeof(tail), "*%02X\r\n", xsum);
    s += tail;
    return s;
}

// CRC-24Q リファレンス実装

inline uint32_t crc24qRef(const uint8_t* d, int total_bits) {
    uint32_t crc = 0;
    int bytes = (total_bits + 7) / 8;
    for (int i = 0; i < bytes; i++) {
        uint8_t b = d[i];
        int bits_to_process = 8;
        if (i == bytes - 1 && (total_bits & 7)) {
            b &= 0xFFu << (8 - (total_bits & 7));
            bits_to_process = total_bits & 7;
        }
        crc ^= (uint32_t)b << 16;
        for (int j = 0; j < bits_to_process; j++) {
            crc <<= 1;
            if (crc & 0x1000000) crc ^= 0x1864CFB;
        }
    }
    return crc & 0xFFFFFF;
}

// 終端の無いバイト列を print() へ渡す誤用がコンパイルできないこと。
template <typename P, typename Arg, typename = void>
struct CanPrint : std::false_type {};
template <typename P, typename Arg>
struct CanPrint<P, Arg, std::void_t<decltype(std::declval<P&>().print(std::declval<Arg>()))>> : std::true_type {};
static_assert(CanPrint<Print, const char*>::value, "print(const char*) must stay available");
static_assert(!CanPrint<Print, const uint8_t*>::value, "Print must not read raw bytes as a C string");
static_assert(!CanPrint<StringPrint, const uint8_t*>::value, "StringPrint must not read raw bytes as a C string");

// NMEAデコードヘルパー

inline bool decodeNmea(const char* nmea, Message& msg, uint32_t report_unix = 0) {
    NmeaFramer framer;
    Frame frame;
    bool found = false;
    for (int i = 0; nmea[i]; i++) {
        if (framer.feed((uint8_t)nmea[i], frame)) {
            found = true;
            break;
        }
    }
    if (!found) return false;
    Decoder dec;
    return dec.decode(frame, msg, report_unix);
}

// NmeaFramer のパーサー動作のみをテストする（Decoder を経由せず、チェックサム検証を含む）

inline bool feedNmeaRaw(const char* nmea, Frame& out) {
    NmeaFramer framer;
    for (int i = 0; nmea[i]; i++) {
        if (framer.feed((uint8_t)nmea[i], out)) {
            return true;
        }
    }
    return false;
}

// 指定した16進文字数の $QZQSM 文を生成（チェックサム付き）
inline std::string makeNmeaQzqsmHex(int num_hex_chars) {
    std::string s = "$QZQSM,55,";
    for (int i = 0; i < num_hex_chars; i++) {
        char hex[2];
        snprintf(hex, sizeof(hex), "%X", i % 16);
        s += hex;
    }
    uint8_t xsum = 0;
    for (size_t i = 1; i < s.size(); i++) {
        xsum ^= (uint8_t)s[i];
    }
    char tail[6];
    snprintf(tail, sizeof(tail), "*%02X\r\n", xsum);
    s += tail;
    return s;
}

// テスト用デコーダー（protected関数を公開）

struct TestDecoder : Decoder {
    // 単一の共有インスタンス: OOB フラグと getBits/getBits64 の状態が呼び出しをまたいで残る必要がある
    static TestDecoder& inst() {
        static TestDecoder t;
        return t;
    }

    // CRC計算
    static uint32_t calcCRC(const uint8_t* data, uint16_t bit_len) {
        return crc24q(data, bit_len);
    }

    // ビット抽出（getBits は非static、インスタンス経由で呼ぶ）
    static uint32_t extractBits(const uint8_t* b, uint16_t s, uint8_t l) {
        return inst().getBits(b, s, l);
    }

    // getBits/getBits64 テスト用の OOB（範囲外）フラグ操作
    static void clearOob() {
        inst().oob_ = false;
    }
    static bool checkOob() {
        return inst().oob_;
    }

    // getBits64 は非 static: インスタンス経由で呼ぶ
    static uint64_t extractBits64(const uint8_t* b, uint16_t s, uint8_t l) {
        return inst().getBits64(b, s, l);
    }

    // extractDHM は非 static: インスタンス経由で呼ぶ
    static TimeFields testExtractDHM(const uint8_t* b, uint16_t start, uint32_t report_unix = 0) {
        static TestDecoder t;
        t.oob_ = false;
        return t.extractDHM(b, start, report_unix);
    }

    // readNotifications は非 static: インスタンス経由で呼ぶ
    static uint8_t testReadNotifications(const uint8_t* b, uint16_t start, uint16_t* out) {
        static TestDecoder t;
        return t.readNotifications(b, start, out);
    }

    // サブデコーダー用ラッパー。基底の条件コンパイルに合わせて #if ガードする
#if (AZARAC_ENABLE_EEW)
    static void testDecodeEEW(const uint8_t* bits, Message& out, uint32_t now_unix) {
        TestDecoder t;
        t.decodeEEW(bits, out, now_unix);
    }
#endif

#if (AZARAC_ENABLE_TYPHOON)
    static void testDecodeTyphoon(const uint8_t* bits, Message& out, uint32_t report_unix) {
        TestDecoder t;
        t.decodeTyphoon(bits, out, report_unix);
    }
#endif

    // 基底クラスで protected static: 直接呼べる
    static TimeFields testResolveArrivalTime(uint16_t raw, uint32_t base_unix) {
        return resolveArrivalTime(raw, base_unix);
    }

    // 時間解決
    static TimeFields testResolveTime(uint8_t month, uint8_t day, uint8_t hour, uint8_t minute, uint32_t now_unix) {
        return resolveTime(month, day, hour, minute, now_unix);
    }

    // 緯度経度抽出（extractLatLon は非static、インスタンス経由で呼ぶ）
    static LatLon testExtractLatLon(const uint8_t* buf, uint16_t start) {
        return TestDecoder().extractLatLon(buf, start);
    }

    // 日付変換
    static void testCivilFromDays(uint32_t days, uint32_t& y, uint32_t& m, uint32_t& d) {
        civil_from_days(days, y, m, d);
    }

    static uint32_t testDaysFromCivil(uint32_t y, uint32_t m, uint32_t d) {
        return days_from_civil(y, m, d);
    }
};


// ファジーテストヘルパー

inline void generate_random_nav_bits(uint8_t* bits, size_t size, std::mt19937& rng) {
    std::uniform_int_distribution<int> dist(0, 255);
    for (size_t i = 0; i < size; ++i) {
        bits[i] = static_cast<uint8_t>(dist(rng));
    }
}

// 日付計算ヘルパー

inline void civilFromDays(uint32_t days_since_1970, uint32_t& y, uint32_t& m, uint32_t& d) {
    TestDecoder::testCivilFromDays(days_since_1970, y, m, d);
}

inline uint32_t daysFromCivil(uint32_t y, uint32_t m, uint32_t d) {
    return TestDecoder::testDaysFromCivil(y, m, d);
}

// QZQSM (MT=43) フレームビルダー — テストを仕様の言葉で書くための最小限の道具。
// 実電文のゴールデンテスト（$QZQSM,... を直書きするもの）はここを使わない:
// ビルダーの誤りをテスト自身が写し取らないよう、独立したオラクルとして残す。
// inline にするのは、カテゴリ無効ビルドで未使用になっても警告を出さないため（Makefile の -Werror 解析ターゲット）。

// MT=43 の骨格: プリアンブル / MT / report_classification / 災害カテゴリ / report_time(MDHM) / バージョン。
// month=0 は「月なし（DHM のみ）」で、report_time の日が不正なら時刻は未解決になる。
inline void beginMt43Frame(uint8_t* bits, uint8_t category,
                           uint8_t month = 0, uint8_t day = 0,
                           uint8_t hour = 0, uint8_t minute = 0,
                           uint8_t report_classification = 1) {
    memset(bits, 0, 32);
    setBits(bits, 0, 8, 0x53);                     // プリアンブル
    setBits(bits, 8, 6, 43);                       // MT
    setBits(bits, 14, 3, report_classification);
    setBits(bits, 17, 4, category);
    setBits(bits, 21, 4, month);                   // report_time
    setBits(bits, 25, 5, day);
    setBits(bits, 30, 5, hour);
    setBits(bits, 35, 6, minute);
    setBits(bits, 214, 6, 1);                      // バージョン（仕様値）
}

// [226..249] に CRC-24Q を書いて 1 フレームを完成させる。
inline void finishFrame(uint8_t* bits) {
    setBits(bits, 226, 24, crc24qRef(bits, 226));
}

// 津波の到着時刻サブフィールド Ta（12 bit）= nextday(1) + hour(5) + minute(6)。
inline uint16_t arrivalRaw(uint8_t next_day, uint8_t hour, uint8_t minute) {
    return static_cast<uint16_t>(((next_day & 0x1u) << 11) |
                                 ((hour & 0x1Fu) << 6) |
                                  (minute & 0x3Fu));
}

// UTC の unix 秒。期待値を日付で読めるようにする。
inline uint32_t utcUnix(uint32_t y, uint32_t m, uint32_t d, uint32_t h, uint32_t min) {
    return daysFromCivil(y, m, d) * 86400u + h * 3600u + min * 60u;
}

// 津波（カテゴリ 5）のエントリ i: Ta(12) + Th(4) + Pl(10)。
inline void putTsunamiEntry(uint8_t* bits, uint8_t i, uint16_t raw, uint8_t height, uint16_t region) {
    const uint16_t off = static_cast<uint16_t>(84 + i * 26);
    setBits(bits, off, 12, raw);
    setBits(bits, off + 12, 4, height);
    setBits(bits, off + 16, 10, region);
}

// 北西太平洋津波（カテゴリ 6）のエントリ i: Ta(12) + Th(9) + Pl(7)。
inline void putNwPacEntry(uint8_t* bits, uint8_t i, uint16_t raw, uint16_t height, uint8_t region) {
    const uint16_t off = static_cast<uint16_t>(56 + i * 28);
    setBits(bits, off, 12, raw);
    setBits(bits, off + 12, 9, height);
    setBits(bits, off + 21, 7, region);
}

// EEW（カテゴリ 1）の予報区 region（1..80）を対象にする。予報区 i は bit 130 + (i-1)。
// 範囲外は隣のフィールド（region=0 なら intensity_upper）を壊すので、呼び出し側の誤りをここで止める。
inline void putEewRegion(uint8_t* bits, uint8_t region) {
    assert(region >= 1 && region <= 80);
    setBits(bits, static_cast<uint16_t>(130 + (region - 1)), 1, 1);
}

// 気象（カテゴリ 10）のエントリ i: Ww(5) + 予報区(19)。オフセット 56 + 24*i。
inline void putWeatherEntry(uint8_t* bits, uint8_t i, uint8_t sub_category, uint32_t region) {
    const uint16_t off = static_cast<uint16_t>(56 + i * 24);
    setBits(bits, off, 5, sub_category);
    setBits(bits, off + 5, 19, region);
}

// 洪水（カテゴリ 11）のエントリ i: Lv(4) + 予報区(40)。オフセット 53 + 44*i（44 bit なので 2 回に分けて置く）。
// region が 40 bit を超えると、黙って切り詰めずに誤りとして止める。
inline void putFloodEntry(uint8_t* bits, uint8_t i, uint8_t warning_level, uint64_t region) {
    assert(region <= 0xFFFFFFFFFFull);
    const uint16_t off = static_cast<uint16_t>(53 + i * 44);
    setBits(bits, off, 4, warning_level);
    setBits(bits, off + 4, 24, static_cast<uint32_t>((region >> 16) & 0xFFFFFFu));
    setBits(bits, off + 28, 16, static_cast<uint32_t>(region & 0xFFFFu));
}

// 海上（カテゴリ 14）のエントリ i: Dw(5) + 予報区(14)。オフセット 53 + 19*i。
inline void putMarineEntry(uint8_t* bits, uint8_t i, uint8_t warning_code, uint16_t region) {
    const uint16_t off = static_cast<uint16_t>(53 + i * 19);
    setBits(bits, off, 5, warning_code);
    setBits(bits, off + 5, 14, region);
}

// ビット列を 1 フレームとして復号する（NMEA を経由しない）。
inline bool decodeMt43Bits(const uint8_t* bits, Message& msg, uint32_t report_unix, uint8_t svid = 190) {
    Frame frame{};
    memcpy(frame.bits, bits, sizeof(frame.bits));
    frame.svid = svid;
    Decoder dec;
    return dec.decode(frame, msg, report_unix);
}

#endif // TEST_HELPERS_H
