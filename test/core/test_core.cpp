// コア機能テスト CRC-24Q, 時間変換, 緯度経度, 重複除去

#include "../test_helpers.h"
#include "doctest.h"

using namespace azaraC;

// CRC-24Q テスト

TEST_CASE("Public crc24q: known vector and bit-length equivalence") {
    const uint8_t known[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(azaraC::crc24q(known, 72) == 0xCDE703u);
    CHECK(azaraC::crc24q(nullptr, 0) == 0);
    uint8_t bits[32];
    for (size_t i = 0; i < sizeof(bits); ++i) bits[i] = static_cast<uint8_t>(i * 7 + 1);
    for (uint16_t len = 0; len <= 256; ++len) {
        CAPTURE(len);
        CHECK(azaraC::crc24q(bits, len) == TestDecoder::calcCRC(bits, len));
        CHECK(azaraC::crc24q(bits, len) == crc24qRef(bits, len));
    }
}

#if AZARAC_ENABLE_SEISMIC
TEST_CASE("Public crc24q: receive path accepts generated CRC and rejects corruption") {
    class CrcFrameFramer : public IFramer {
    public:
        Frame frame{};
        bool feed(uint8_t, Frame& out) override { out = frame; return true; }
        void reset() override {}
    } framer;
    framer.frame.svid = 186;
    uint8_t* bits = framer.frame.bits;
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 2);
    setBits(bits, 17, 4, 3);
    setBits(bits, 214, 6, 1);
    const uint32_t crc = azaraC::crc24q(bits, 226);
    setBits(bits, 226, 24, crc);
    Parser parser(framer);
    Message msg;
    REQUIRE(parser.feed(static_cast<uint8_t>(0), msg));
    CHECK(msg.valid);
    CHECK(msg.crc24 == crc);
    bits[10] ^= 1;
    CHECK_FALSE(parser.feed(static_cast<uint8_t>(0), msg));
    CHECK_FALSE(msg.valid);
    CHECK(msg.svid == 0);
}
#endif

TEST_CASE("CRC-24Q vs reference") {
    uint8_t buf[29] = {};
    uint32_t a = TestDecoder::calcCRC(buf, 226);
    uint32_t b = crc24qRef(buf, 226);
    CHECK(a == b);

    for (auto& v : buf) v = 0xA5;
    a = TestDecoder::calcCRC(buf, 226);
    b = crc24qRef(buf, 226);
    CHECK(a == b);
}

TEST_CASE("CRC-24Q: diverse random patterns") {
    uint8_t buf[29];
    for (int pat = 0; pat < 50; ++pat) {
        INFO("Pattern ", pat);
        uint8_t seed = (uint8_t)(pat * 37 + 13);
        for (int i = 0; i < 29; ++i) {
            buf[i] = (uint8_t)(seed * (i + 1) ^ 0xA5);
            seed = (uint8_t)(seed * 7 + 3);
        }
        uint32_t a = TestDecoder::calcCRC(buf, 226);
        uint32_t b = crc24qRef(buf, 226);
        CHECK(a == b);
    }
}

TEST_CASE("CRC-24Q: alternating bits") {
    uint8_t buf[29] = {};
    for (int i = 0; i < 29; ++i) buf[i] = 0x55;
    CHECK(TestDecoder::calcCRC(buf, 226) == crc24qRef(buf, 226));

    for (int i = 0; i < 29; ++i) buf[i] = 0xAA;
    CHECK(TestDecoder::calcCRC(buf, 226) == crc24qRef(buf, 226));
}

TEST_CASE("CRC-24Q: single bit set sweep") {
    uint8_t buf[29] = {};
    for (int b = 0; b < 10; ++b) {
        INFO("Bit position ", b);
        memset(buf, 0, 29);
        buf[b / 8] = (uint8_t)(0x80u >> (b % 8));
        CHECK(TestDecoder::calcCRC(buf, 226) == crc24qRef(buf, 226));
    }
    for (int b = 216; b < 226; ++b) {
        INFO("Bit position ", b);
        memset(buf, 0, 29);
        buf[b / 8] = (uint8_t)(0x80u >> (b % 8));
        CHECK(TestDecoder::calcCRC(buf, 226) == crc24qRef(buf, 226));
    }
}

TEST_CASE("CRC-24Q: bit_len=0") {
    uint8_t buf[1] = {0xFF};
    CHECK(TestDecoder::calcCRC(buf, 0) == 0);
}

TEST_CASE("CRC-24Q: bit_len=1") {
    uint8_t buf[1] = {0x00};
    CHECK(TestDecoder::calcCRC(buf, 1) == crc24qRef(buf, 1));
    buf[0] = 0x80;
    CHECK(TestDecoder::calcCRC(buf, 1) == crc24qRef(buf, 1));
}

TEST_CASE("CRC-24Q: known-answer check value (72-bit)") {
    // ASCII "123456789" に対する CRC-24Q の標準チェック値 RevEng CRC カタログ: poly=0x1864CFB init=0 refin=0 refout=0 xorout=0
    uint8_t buf[9] = {'1','2','3','4','5','6','7','8','9'};
    CHECK(TestDecoder::calcCRC(buf, 72) == 0xCDE703);
}

TEST_CASE("CRC-24Q: known-answer 226-bit messages") {
    // 期待値は独立実装のビット単位 LFSR CRC-24Q によるもので、azarashi と crc24qRef で照合済み。
    {
        INFO("all-zero 226-bit");
        uint8_t buf[29] = {};
        CHECK(TestDecoder::calcCRC(buf, 226) == 0x000000);
    }
    {
        INFO("0x55 226-bit");
        uint8_t buf[29];
        memset(buf, 0x55, 29);
        CHECK(TestDecoder::calcCRC(buf, 226) == 0x9AB74F);
    }
    {
        INFO("0xAA 226-bit");
        uint8_t buf[29];
        memset(buf, 0xAA, 29);
        CHECK(TestDecoder::calcCRC(buf, 226) == 0xB32265);
    }
    {
        INFO("0xA5 226-bit");
        uint8_t buf[29];
        memset(buf, 0xA5, 29);
        CHECK(TestDecoder::calcCRC(buf, 226) == 0xE54EC3);
    }
}

// 公開 API の CRC-24Q（azaraC::crc24q）。自前の電文生成・外部フレーム検証用に公開している。
TEST_CASE("Public crc24q agrees with the reference and the internal decoder") {
    uint8_t buf[32] = {};
    CHECK(crc24q(buf, 226) == TestDecoder::calcCRC(buf, 226));
    CHECK(crc24q(buf, 226) == crc24qRef(buf, 226));

    // 0 bit は 0（初期値も XOR も無い CRC なので全 0）。
    CHECK(crc24q(buf, 0) == 0);

    // バイト境界（8 bit）
    uint8_t one[1] = {0x00};
    CHECK(crc24q(one, 8) == crc24qRef(one, 8));
    one[0] = 0x80;
    CHECK(crc24q(one, 8) == crc24qRef(one, 8));

    // L1S フレームのビット長（250 bit）と、端数を含む 226 bit
    for (int i = 0; i < 32; ++i) buf[i] = static_cast<uint8_t>(i * 7 + 1);
    CHECK(crc24q(buf, 250) == crc24qRef(buf, 250));
    CHECK(crc24q(buf, 226) == crc24qRef(buf, 226));
}

TEST_CASE("getBits extraction") {
    uint8_t buf[2] = {0xAB, 0xCD};

    CHECK(TestDecoder::extractBits(buf, 0,  8) == 0xAB);
    CHECK(TestDecoder::extractBits(buf, 8,  8) == 0xCD);
    CHECK(TestDecoder::extractBits(buf, 0,  4) == 0xA);
    CHECK(TestDecoder::extractBits(buf, 4,  4) == 0xB);
    CHECK(TestDecoder::extractBits(buf, 0,  1) == 1);
    CHECK(TestDecoder::extractBits(buf, 7,  1) == 1);
    CHECK(TestDecoder::extractBits(buf, 8,  1) == 1);
    CHECK(TestDecoder::extractBits(buf, 0, 16) == 0xABCD);
}

// Out-of-Bounds 検出テスト

TEST_CASE("getBits: OOB detected at boundary") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    uint32_t val = TestDecoder::extractBits(buf, 256, 1);
    CHECK(TestDecoder::checkOob() == true);
    CHECK(val == 0);
}

TEST_CASE("getBits: OOB detected well past boundary") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    uint32_t val = TestDecoder::extractBits(buf, 300, 8);
    CHECK(TestDecoder::checkOob() == true);
    CHECK(val == 0);
}

TEST_CASE("getBits: No OOB at last valid position") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    TestDecoder::extractBits(buf, 248, 8);
    CHECK(TestDecoder::checkOob() == false);
    // 248+8=256 は境界ちょうどで OOB なし
}

TEST_CASE("getBits: No OOB at mid-frame") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    TestDecoder::extractBits(buf, 100, 16);
    CHECK(TestDecoder::checkOob() == false);
}

TEST_CASE("getBits64: OOB detected") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    uint64_t val = TestDecoder::extractBits64(buf, 250, 16);
    CHECK(TestDecoder::checkOob() == true);
    CHECK(val == 0);
}

TEST_CASE("getBits64: 64-bit exact extraction") {
    uint8_t buf[8] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    CHECK(TestDecoder::extractBits64(buf, 0, 64) == 0x0102030405060708ULL);
    TestDecoder::clearOob();
    CHECK(TestDecoder::checkOob() == false);
}

// 幅ガード（F4）: len が戻り値型を超える場合と AVR 16bit start+len ラップ

TEST_CASE("getBits: len > 32 rejected as OOB") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    CHECK(TestDecoder::extractBits(buf, 0, 33) == 0);
    CHECK(TestDecoder::checkOob() == true);
}

TEST_CASE("getBits64: len > 64 rejected as OOB") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    CHECK(TestDecoder::extractBits64(buf, 0, 65) == 0);
    CHECK(TestDecoder::checkOob() == true);
}

TEST_CASE("getBits: start near UINT16_MAX does not wrap into range") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    // AVR の 16bit 加算だと 65535+1==0 になり範囲内と誤判定する
    CHECK(TestDecoder::extractBits(buf, 65535, 1) == 0);
    CHECK(TestDecoder::checkOob() == true);
}

TEST_CASE("getBits: 32-bit field at last valid position") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    TestDecoder::extractBits(buf, 224, 32);
    CHECK(TestDecoder::checkOob() == false);
}

TEST_CASE("getBits: zero length is not OOB") {
    uint8_t buf[32] = {};
    TestDecoder::clearOob();
    CHECK(TestDecoder::extractBits(buf, 0, 0) == 0);
    CHECK(TestDecoder::checkOob() == false);
}

// setBits セルフテスト

TEST_CASE("setBits: roundtrip with getBits") {
    uint8_t buf[8] = {};
    setBits(buf, 10, 8, 0xAB);
    CHECK(TestDecoder::extractBits(buf, 10, 8) == 0xAB);
}

TEST_CASE("setBits: zero-length write no-op") {
    uint8_t buf[4] = {};
    setBits(buf, 10, 0, 0xFF);
    CHECK(TestDecoder::extractBits(buf, 0, 32) == 0);
}

TEST_CASE("setBits: overwrite then read") {
    uint8_t buf[8] = {};
    setBits(buf, 0, 4, 0xA);
    setBits(buf, 0, 4, 0x5);
    CHECK(TestDecoder::extractBits(buf, 0, 4) == 0x5);
}

TEST_CASE("setBits: multi-byte span") {
    uint8_t buf[16] = {};
    setBits(buf, 60, 16, 0xABCD);
    CHECK(TestDecoder::extractBits(buf, 60, 16) == 0xABCD);
}

TEST_CASE("setBits: boundary at byte edge") {
    uint8_t buf[8] = {};
    setBits(buf, 0, 32, 0xDEADBEEF);
    CHECK(TestDecoder::extractBits(buf, 0, 32) == 0xDEADBEEF);
}

// readNotifications テスト

TEST_CASE("readNotifications: 3 codes") {
    uint8_t buf[8] = {};
    setBits(buf, 0, 9, 100);
    setBits(buf, 9, 9, 200);
    setBits(buf, 18, 9, 300);
    uint16_t out[3] = {};
    uint8_t cnt = TestDecoder::testReadNotifications(buf, 0, out);
    CHECK(cnt == 3);
    CHECK(out[0] == 100);
    CHECK(out[1] == 200);
    CHECK(out[2] == 300);
}

TEST_CASE("readNotifications: 0 terminates") {
    uint8_t buf[8] = {};
    setBits(buf, 0, 9, 100);
    setBits(buf, 9, 9, 0);   // zero terminates
    setBits(buf, 18, 9, 300);
    uint16_t out[3] = {};
    uint8_t cnt = TestDecoder::testReadNotifications(buf, 0, out);
    CHECK(cnt == 1);
    CHECK(out[0] == 100);
}

TEST_CASE("readNotifications: all zeros") {
    uint8_t buf[8] = {};
    uint16_t out[3] = {};
    uint8_t cnt = TestDecoder::testReadNotifications(buf, 0, out);
    CHECK(cnt == 0);
}

TEST_CASE("readNotifications: single code") {
    uint8_t buf[8] = {};
    setBits(buf, 0, 9, 50);
    uint16_t out[3] = {};
    uint8_t cnt = TestDecoder::testReadNotifications(buf, 0, out);
    CHECK(cnt == 1);
    CHECK(out[0] == 50);
}

TEST_CASE("invalid preamble rejected") {
    uint8_t buf[32] = {};
    Frame f; f.svid = 193; memcpy(f.bits, buf, 32);
    Decoder dec;
    Message msg{};
    bool ok = dec.decode(f, msg);
    CHECK(ok == false);
}

#if (AZARAC_ENABLE_DCX_CAMF)

TEST_CASE("MT=44 field extraction on synthetic frame") {
    uint8_t buf[32] = {};

    setBits(buf, 0,  8, 0x53);
    setBits(buf, 8,  6, 44);
    setBits(buf, 24, 2, 1);
    setBits(buf, 26, 9, 111);
    setBits(buf, 35, 5, 2);

    uint32_t crc = crc24qRef(buf, 226);
    setBits(buf, 226, 24, crc);

    Frame f; f.svid = 193; memcpy(f.bits, buf, 32);
    Decoder dec;
    Message msg{};
    bool ok = dec.decode(f, msg);
    REQUIRE(ok);
    CHECK(msg.msg_type == 44);
    CHECK(msg.payload_type == MsgPayloadType::Mt44);
    
    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::JAlert);
    CHECK(mt44->camf.a1 == 1);
    CHECK(mt44->camf.a2 == 111);
    CHECK(mt44->camf.a3 == 2);
}
#endif

// 時間変換テスト

TEST_CASE("daysFromCivil と civilFromDays の相互変換") {
    struct TestCase {
        uint32_t year, month, day;
    };
    TestCase cases[] = {
        {2024, 1, 1},
        {2024, 12, 31},
        {2023, 2, 28},
        {2024, 2, 29},
        {2000, 1, 1},
        {1970, 1, 1},
    };

    for (auto& tc : cases) {
        uint32_t days = daysFromCivil(tc.year, tc.month, tc.day);
        uint32_t y, m, d;
        civilFromDays(days, y, m, d);

        CAPTURE(tc.year);
        CAPTURE(tc.month);
        CAPTURE(tc.day);
        CHECK(y == tc.year);
        CHECK(m == tc.month);
        CHECK(d == tc.day);
    }
}

TEST_CASE("resolveTime: 基本的な日付変換") {
    uint32_t now = 1704067200u;
    TimeFields t = TestDecoder::testResolveTime(1, 1, 0, 0, now);
    CHECK(t.day == 1);
    CHECK(t.hour == 0);
    CHECK(t.minute == 0);
    CHECK(t.unix_time == 1704067200u);
}

TEST_CASE("resolveTime: 異なる日付の変換") {
    uint32_t days = daysFromCivil(2024, 6, 15);
    uint32_t expected_unix = days * 86400u + 12u * 3600u + 30u * 60u;
    uint32_t now = days * 86400u;

    TimeFields t = TestDecoder::testResolveTime(6, 15, 12, 30, now);
    CHECK(t.day == 15);
    CHECK(t.hour == 12);
    CHECK(t.minute == 30);
    CHECK(t.unix_time == expected_unix);
}

TEST_CASE("resolveTime: 月のラップアラウンド") {
    uint32_t now = daysFromCivil(2024, 1, 15) * 86400u;
    TimeFields t = TestDecoder::testResolveTime(12, 31, 0, 0, now);
    uint32_t expected = daysFromCivil(2023, 12, 31) * 86400u;
    CHECK(t.unix_time == expected);
}

TEST_CASE("resolveTime: 日のラップアラウンド（DHMのみ）") {
    uint32_t now = daysFromCivil(2024, 1, 15) * 86400u;
    TimeFields t = TestDecoder::testResolveTime(0, 20, 0, 0, now);
    CHECK(t.day == 20);
}

TEST_CASE("resolveTime: DHM形式のテスト") {
    uint8_t day = 15, hour = 10, minute = 30;
    uint32_t now = daysFromCivil(2024, 1, 15) * 86400u;
    TimeFields t = TestDecoder::testResolveTime(0, day, hour, minute, now);

    CHECK(t.day == day);
    CHECK(t.hour == hour);
    CHECK(t.minute == minute);
}

TEST_CASE("resolveTime: 日付のラップアラウンド（月末→月初）") {
    uint32_t now = daysFromCivil(2024, 1, 1) * 86400u;
    TimeFields t = TestDecoder::testResolveTime(0, 31, 0, 0, now);
    uint32_t expected = daysFromCivil(2023, 12, 31) * 86400u;
    CHECK(t.unix_time == expected);
}

TEST_CASE("resolveTime: 日付のラップアラウンド（月初→月末）") {
    uint32_t now = daysFromCivil(2024, 1, 31) * 86400u;
    // day=1 は base から1日後（Feb 1）が最も近い（closest-within-margin）→ Feb。
    TimeFields t = TestDecoder::testResolveTime(0, 1, 0, 0, now);
    uint32_t expected = daysFromCivil(2024, 2, 1) * 86400u;
    CHECK(t.unix_time == expected);
}

TEST_CASE("resolveTime: MDHM形式（月指定あり）") {
    uint32_t now = daysFromCivil(2024, 6, 15) * 86400u;
    TimeFields t = TestDecoder::testResolveTime(6, 15, 12, 0, now);
    CHECK(t.day == 15);
    CHECK(t.hour == 12);
    CHECK(t.minute == 0);
    uint32_t expected = daysFromCivil(2024, 6, 15) * 86400u + 12 * 3600u;
    CHECK(t.unix_time == expected);
}

TEST_CASE("resolveTime: 月のラップアラウンド（MDHM）") {
    uint32_t now = daysFromCivil(2024, 1, 15) * 86400u;
    TimeFields t = TestDecoder::testResolveTime(12, 15, 0, 0, now);
    uint32_t expected = daysFromCivil(2023, 12, 15) * 86400u;
    CHECK(t.unix_time == expected);
}

// DHM extraction テスト

TEST_CASE("extractDHM: basic extraction") {
    uint8_t buf[4] = {};
    // day=15 (0b01111), hour=10 (0b01010), min=30 (0b011110)
    uint32_t now = daysFromCivil(2024, 1, 15) * 86400u;
    setBits(buf, 0, 5, 15);
    setBits(buf, 5, 5, 10);
    setBits(buf, 10, 6, 30);
    TimeFields t = TestDecoder::testExtractDHM(buf, 0, now);
    CHECK(t.day == 15);
    CHECK(t.hour == 10);
    CHECK(t.minute == 30);
    CHECK(t.unix_time != 0);
}

TEST_CASE("extractDHM: max values") {
    uint8_t buf[4] = {};
    // day=31 (5bit max), hour=23 (5bit), min=59 (6bit)
    uint32_t now = daysFromCivil(2024, 1, 31) * 86400u;
    setBits(buf, 0, 5, 31);
    setBits(buf, 5, 5, 23);
    setBits(buf, 10, 6, 59);
    TimeFields t = TestDecoder::testExtractDHM(buf, 0, now);
    CHECK(t.day == 31);
    CHECK(t.hour == 23);
    CHECK(t.minute == 59);
}

TEST_CASE("extractDHM: zero values") {
    uint8_t buf[4] = {};
    // day=0 → resolveTime は day<1 を弾く → すべてクリア
    uint32_t now = daysFromCivil(2024, 1, 15) * 86400u;
    TimeFields t = TestDecoder::testExtractDHM(buf, 0, now);
    CHECK(t.day == 0);
    CHECK(t.hour == 0);
    CHECK(t.minute == 0);
    CHECK(t.unix_time == 0);
}

TEST_CASE("extractDHM: report_unix=0") {
    uint8_t buf[4] = {};
    setBits(buf, 0, 5, 15);
    setBits(buf, 5, 5, 10);
    setBits(buf, 10, 6, 30);
    TimeFields t = TestDecoder::testExtractDHM(buf, 0, 0u);
    // DHM は解決されるが unix_time は 0 のまま
    CHECK(t.day == 15);
    CHECK(t.hour == 10);
    CHECK(t.minute == 30);
    CHECK(t.unix_time == 0);
}

// resolveArrivalTime テスト

TEST_CASE("resolveArrivalTime: raw=0 returns zeros") {
    TimeFields t = TestDecoder::testResolveArrivalTime(0, 1704067200u);
    CHECK(t.day == 0);
    CHECK(t.hour == 0);
    CHECK(t.minute == 0);
    CHECK(t.unix_time == 0);
}

TEST_CASE("resolveArrivalTime: hour>23 rejected") {
    // (31<<6)|0 = hour=31
    TimeFields t = TestDecoder::testResolveArrivalTime((31u << 6) | 0u, 1704067200u);
    CHECK(t.day == 0);
    CHECK(t.hour == 0);
    CHECK(t.minute == 0);
    CHECK(t.unix_time == 0);
}

TEST_CASE("resolveArrivalTime: min>59 rejected") {
    // (0<<6)|63 = min=63
    TimeFields t = TestDecoder::testResolveArrivalTime((0u << 6) | 63u, 1704067200u);
    CHECK(t.day == 0);
    CHECK(t.hour == 0);
    CHECK(t.minute == 0);
    CHECK(t.unix_time == 0);
}

TEST_CASE("resolveArrivalTime: normal day_offset=0") {
    uint32_t base = daysFromCivil(2024, 1, 1) * 86400u;
    // (0<<11)|(7<<6)|40 = day_offset=0, hour=7, min=40
    uint16_t raw = (0u << 11) | (7u << 6) | 40u;
    TimeFields t = TestDecoder::testResolveArrivalTime(raw, base);
    CHECK(t.day == 1);
    CHECK(t.hour == 7);
    CHECK(t.minute == 40);
    uint32_t expected = daysFromCivil(2024, 1, 1) * 86400u + 7u * 3600u + 40u * 60u;
    CHECK(t.unix_time == expected);
}

TEST_CASE("resolveArrivalTime: day_offset=1 (next day)") {
    uint32_t base = daysFromCivil(2024, 1, 1) * 86400u;
    // (1<<11)|(0<<6)|0 = day_offset=1, hour=0, min=0
    uint16_t raw = (1u << 11) | (0u << 6) | 0u;
    TimeFields t = TestDecoder::testResolveArrivalTime(raw, base);
    CHECK(t.day == 2);
    CHECK(t.hour == 0);
    CHECK(t.minute == 0);
    uint32_t expected = daysFromCivil(2024, 1, 2) * 86400u;
    CHECK(t.unix_time == expected);
}

TEST_CASE("resolveArrivalTime: base_unix < 2000 returns unresolved") {
    // 946684799 = 1999-12-31 23:59:59
    uint16_t raw = (0u << 11) | (12u << 6) | 30u;
    TimeFields t = TestDecoder::testResolveArrivalTime(raw, 946684799u);
    CHECK(t.hour == 12);
    CHECK(t.minute == 30);
    CHECK(t.unix_time == 0);
    CHECK(t.day == 0);
}

TEST_CASE("Unix時間の計算検証") {
    TimeFields t = TestDecoder::testResolveTime(1, 1, 0, 0, 1704067200u);
    CHECK(t.unix_time == 1704067200u);
}

TEST_CASE("resolveTime: now_unix=0 (未同期シナリオ)") {
    TimeFields t = TestDecoder::testResolveTime(0, 15, 10, 30, 0u);
    CHECK(t.day == 15);
    CHECK(t.hour == 10);
    CHECK(t.minute == 30);
    CHECK(t.unix_time == 0);
}

TEST_CASE("resolveTime: now_unix < 2000年 (閾値テスト)") {
    TimeFields t = TestDecoder::testResolveTime(0, 20, 12, 0, 946684799u);
    CHECK(t.day == 20);
    CHECK(t.hour == 12);
    CHECK(t.minute == 0);
    CHECK(t.unix_time == 0);

    TimeFields t2 = TestDecoder::testResolveTime(1, 1, 0, 0, 946684800u);
    CHECK(t2.unix_time == 946684800u);
}

// 緯度経度テスト

TEST_CASE("extractLatLon: 基本的な緯度経度抽出") {
    uint8_t buf[32] = {};

    setBits(buf, 0, 1, 0);
    setBits(buf, 1, 7, 35);
    setBits(buf, 8, 6, 30);
    setBits(buf, 14, 6, 45);

    setBits(buf, 20, 1, 0);
    setBits(buf, 21, 8, 139);
    setBits(buf, 29, 6, 45);
    setBits(buf, 35, 6, 30);

    LatLon ll = TestDecoder::testExtractLatLon(buf, 0);

    CHECK(ll.lat_ns == 0);
    CHECK(ll.lat_deg == 35);
    CHECK(ll.lat_min == 30);
    CHECK(ll.lat_sec == 45);
    CHECK(ll.lon_ew == 0);
    CHECK(ll.lon_deg == 139);
    CHECK(ll.lon_min == 45);
    CHECK(ll.lon_sec == 30);
}

TEST_CASE("extractLatLon: 南緯と西経") {
    uint8_t buf[32] = {};

    setBits(buf, 0, 1, 1);
    setBits(buf, 1, 7, 33);
    setBits(buf, 8, 6, 0);
    setBits(buf, 14, 6, 0);

    setBits(buf, 20, 1, 1);
    setBits(buf, 21, 8, 151);
    setBits(buf, 29, 6, 0);
    setBits(buf, 35, 6, 0);

    LatLon ll = TestDecoder::testExtractLatLon(buf, 0);

    CHECK(ll.lat_ns == 1);
    CHECK(ll.lat_deg == 33);
    CHECK(ll.lon_ew == 1);
    CHECK(ll.lon_deg == 151);
}

TEST_CASE("extractLatLon: 境界値テスト") {
    uint8_t buf[32] = {};

    setBits(buf, 0, 1, 0);
    setBits(buf, 1, 7, 90);
    setBits(buf, 8, 6, 59);
    setBits(buf, 14, 6, 59);

    setBits(buf, 20, 1, 0);
    setBits(buf, 21, 8, 180);
    setBits(buf, 29, 6, 59);
    setBits(buf, 35, 6, 59);

    LatLon ll = TestDecoder::testExtractLatLon(buf, 0);

    CHECK(ll.lat_deg == 90);
    CHECK(ll.lat_min == 59);
    CHECK(ll.lat_sec == 59);
    CHECK(ll.lon_deg == 180);
    CHECK(ll.lon_min == 59);
    CHECK(ll.lon_sec == 59);
}

// 重複除去テストアプリケーションノートv2 (原PDF p.23–25) のモデル: 同一の情報 = 内容（MT～VN）の一致で、受信衛星は同一性に含まれない。
// 履歴は手順④' により「一定時間受信しなかった情報」を削除する。isDuplicate の引数は (key, now_ms, window_ms)。

namespace {
constexpr uint32_t DEDUP_TEST_WINDOW = 300000;   // 5分
constexpr uint32_t DEDUP_TEST_BASE   = 1000000;  // 適当な受信開始時刻
} // namespace

#if AZARAC_ENABLE_DEDUP
TEST_CASE("DedupFilter: 新規メッセージは重複しない") {
    DedupFilter filter;
    DedupKey key{43, 0xABCDEF};
    CHECK_FALSE(filter.isDuplicate(key, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
}

TEST_CASE("DedupFilter: 同じ情報の再受信は重複と判定される") {
    DedupFilter filter;
    DedupKey key{43, 0xABCDEF};
    CHECK_FALSE(filter.isDuplicate(key, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(key, DEDUP_TEST_BASE + 4000, DEDUP_TEST_WINDOW));
}

TEST_CASE("DedupFilter: 複数衛星からの同一情報は重複と判定される") {
    // 250ビットのデータに衛星IDは含まれないため、受信衛星が違っても同一情報（鍵は内容のみ）。
    DedupFilter filter;
    DedupKey key{43, 0xABCDEF};
    CHECK_FALSE(filter.isDuplicate(key, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    for (uint32_t i = 1; i <= 3; ++i) {
        CHECK(filter.isDuplicate(key, DEDUP_TEST_BASE + i * 4000, DEDUP_TEST_WINDOW));
    }
}

TEST_CASE("DedupFilter: 異なるmsg_typeは別情報") {
    DedupFilter filter;
    CHECK_FALSE(filter.isDuplicate(DedupKey{43, 0xABCDEF}, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK_FALSE(filter.isDuplicate(DedupKey{44, 0xABCDEF}, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
}

TEST_CASE("DedupFilter: 事象トークンの鍵は電文の鍵と衝突しない") {
    // 南海トラフの集約結果はイベント自身のトークンで識別する。同じ数値を持つ電文鍵とは別の情報として扱われなければならない（タグで名前空間を分ける）。
    DedupFilter filter;
    const uint32_t token = 0x123456;

    CHECK_FALSE(filter.isDuplicate(dedupEventKey(token), DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK_FALSE(filter.isDuplicate(DedupKey{0, token}, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(dedupEventKey(token), DEDUP_TEST_BASE + 1, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(DedupKey{0, token}, DEDUP_TEST_BASE + 1, DEDUP_TEST_WINDOW));
}

#endif // AZARAC_ENABLE_DEDUP

TEST_CASE("DedupFilter: 事象トークンは事象ごとに決まる") {
    CHECK(dedupEventToken(5, 0, 6, 15, 12, 30, 2) == dedupEventToken(5, 0, 6, 15, 12, 30, 2));
    CHECK(dedupEventToken(5, 0, 6, 15, 12, 30, 2) != dedupEventToken(5, 0, 6, 15, 12, 31, 2));
    CHECK(dedupEventToken(5, 0, 6, 15, 12, 30, 2) != dedupEventToken(4, 0, 6, 15, 12, 30, 2));
    // 情報種別が違えば別の事象: 同一 info_code + 同一報告時刻の発表(0)と取消(2)を潰さない。
    CHECK(dedupEventToken(5, 0, 6, 15, 12, 30, 2) != dedupEventToken(5, 2, 6, 15, 12, 30, 2));
    // 訓練/試験(7)と実警報(2)も別の事象。Rc を含めないと訓練が実警報を抑止する。
    CHECK(dedupEventToken(5, 0, 6, 15, 12, 30, 2) != dedupEventToken(5, 0, 6, 15, 12, 30, 7));
}

TEST_CASE("DedupKey: 29 bit の事象トークンは電文の鍵と衝突しない") {
    // 合成鍵の payload は bits 0..29（29 bit のトークンは丸ごと入る）。bit 30 の判別子が効いているかを最大値で固定する。
    const uint32_t token = kSyntheticPayloadMask;
    CHECK((dedupEventKey(token).packed() & kSyntheticPayloadMask) == token);
    CHECK(dedupEventKey(token).packed() != DedupKey{0, token}.packed());
    // 最上位に載る情報種別（bit 24-25）と Rc（bit 26-28）だけが違っても、鍵は別。
    CHECK(dedupEventKey(dedupEventToken(5, 2, 6, 15, 12, 30, 2)).packed() !=
          dedupEventKey(dedupEventToken(5, 0, 6, 15, 12, 30, 2)).packed());
    CHECK(dedupEventKey(dedupEventToken(5, 0, 6, 15, 12, 30, 2)).packed() !=
          dedupEventKey(dedupEventToken(5, 0, 6, 15, 12, 30, 7)).packed());
}

#if AZARAC_ENABLE_DEDUP
TEST_CASE("DedupFilter: 異なるcrc24は別情報") {
    DedupFilter filter;
    CHECK_FALSE(filter.isDuplicate(DedupKey{43, 0xABCDEF}, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK_FALSE(filter.isDuplicate(DedupKey{43, 0x123456}, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
}

TEST_CASE("DedupFilter: 複数メッセージの管理") {
    DedupFilter filter;
    const DedupKey k1{43, 0xAAAAAA};
    const DedupKey k2{43, 0xBBBBBB};
    const DedupKey k3{43, 0xCCCCCC};

    CHECK_FALSE(filter.isDuplicate(k1, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK_FALSE(filter.isDuplicate(k2, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK_FALSE(filter.isDuplicate(k3, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));

    CHECK(filter.isDuplicate(k1, DEDUP_TEST_BASE + 4000, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(k2, DEDUP_TEST_BASE + 4000, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(k3, DEDUP_TEST_BASE + 4000, DEDUP_TEST_WINDOW));
}

TEST_CASE("DedupFilter: reset後は新規として扱われる") {
    DedupFilter filter;
    DedupKey key{43, 0xABCDEF};
    CHECK_FALSE(filter.isDuplicate(key, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(key, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));

    filter.reset();
    CHECK_FALSE(filter.isDuplicate(key, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
}

// 手順④': 情報有効時間

TEST_CASE("DedupFilter: ウィンドウ経過後の再受信は新規として通知される") {
    // 手順④' 一定時間受信しなかった情報は履歴から削除する（削除後も、受信継続中の他情報は重複のまま）。
    DedupFilter filter;
    const DedupKey stale{43, 0xABCDEF};
    const DedupKey live{43, 0x123456};

    CHECK_FALSE(filter.isDuplicate(stale, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK_FALSE(filter.isDuplicate(live,  DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    // live だけ受信を続ける（有効時間は再受信で更新される）
    CHECK(filter.isDuplicate(live, DEDUP_TEST_BASE + DEDUP_TEST_WINDOW - 1, DEDUP_TEST_WINDOW));

    const uint32_t later = DEDUP_TEST_BASE + DEDUP_TEST_WINDOW + 1;
    CHECK_FALSE(filter.isDuplicate(stale, later, DEDUP_TEST_WINDOW));  // 未受信 → 新規
    CHECK(filter.isDuplicate(live, later, DEDUP_TEST_WINDOW));        // 受信継続中 → 重複
}

TEST_CASE("DedupFilter: ウィンドウ境界では重複のまま") {
    // 条件は「発表時刻から一定時間経過」なので、経過ちょうどまでは有効。
    DedupFilter filter;
    DedupKey key{43, 0xABCDEF};
    CHECK_FALSE(filter.isDuplicate(key, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(key, DEDUP_TEST_BASE + DEDUP_TEST_WINDOW, DEDUP_TEST_WINDOW));
}

TEST_CASE("DedupFilter: 再受信のたびに情報有効時間が更新される") {
    // 「情報有効時間は、重複した場合にも更新され、最後に同情報を受信してから一定時間有効とする」— 最後に受信した時刻を基準に判定する必要がある。
    DedupFilter filter;
    DedupKey key{43, 0xABCDEF};

    CHECK_FALSE(filter.isDuplicate(key, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    const uint32_t refresh = DEDUP_TEST_BASE + DEDUP_TEST_WINDOW - 1;
    CHECK(filter.isDuplicate(key, refresh, DEDUP_TEST_WINDOW));
    // 最初の受信からはウィンドウを超えているが、最後の受信からは超えていない。
    CHECK(filter.isDuplicate(key, refresh + DEDUP_TEST_WINDOW, DEDUP_TEST_WINDOW));
}

// 容量と追い出し

TEST_CASE("DedupFilter: 直近に受信した情報は容量超過後も重複と判定される") {
    // 満杯時に捨てるのは最も古い情報（巡回リングで新着を捨てる実装は通知済みの情報を再通知してしまう）。
    DedupFilter filter;
    const int recent = AZARAC_DEDUP_WAYS;
    const int churn  = 4 * AZARAC_DEDUP_SLOTS;

    for (int i = 0; i < churn; ++i) {
        DedupKey k{43, (uint32_t)(0x100000 + i)};
        (void)filter.isDuplicate(k, DEDUP_TEST_BASE + (uint32_t)i, DEDUP_TEST_WINDOW);
    }
    for (int i = churn - recent; i < churn; ++i) {
        DedupKey k{43, (uint32_t)(0x100000 + i)};
        CHECK(filter.isDuplicate(k, DEDUP_TEST_BASE + (uint32_t)(churn + 1), DEDUP_TEST_WINDOW));
    }
}

TEST_CASE("DedupFilter: 追い出すのは最終受信が最も古いエントリ（way 順ではない）") {
    // 満杯時の victim は「最終受信が最も古い」もの。走査順の先頭／末尾を選ぶ実装は、
    // last_seen が way 順と一致していないときに生きている情報を落とす。
    DedupFilter filter;
    auto setOf = [](uint32_t content) {
        uint32_t h = content & 0xFFFFFFu;
        h ^= h >> 8;
        h ^= h >> 4;
        return static_cast<uint16_t>(h & (azaraC::internal::DEDUP_SETS - 1));
    };

    const uint16_t target = setOf(DedupKey{43, 1u}.packed());
    const int need = static_cast<int>(azaraC::internal::DEDUP_WAYS) + 1;
    DedupKey keys[azaraC::internal::DEDUP_WAYS + 1];
    int n = 0;
    for (uint32_t id = 1; n < need && id < 1000000u; ++id) {
        DedupKey k{43, id};
        if (setOf(k.packed()) == target) keys[n++] = k;
    }
    REQUIRE(n == need);   // 同一セットに落ちる鍵が WAYS+1 個見つかった

    // way i の最終受信時刻を散らす（way 順とは一致させない）。
    const uint32_t base = DEDUP_TEST_BASE;
    const uint32_t BIG_WINDOW = 1000000u;
    for (uint8_t i = 0; i < azaraC::internal::DEDUP_WAYS; ++i) {
        const uint32_t rank = static_cast<uint32_t>((i + 3) % azaraC::internal::DEDUP_WAYS);
        CHECK_FALSE(filter.isDuplicate(keys[i], base + rank * 100u, BIG_WINDOW));
    }
    const uint8_t oldest_way =
        static_cast<uint8_t>((azaraC::internal::DEDUP_WAYS - 3) % azaraC::internal::DEDUP_WAYS);

    // 満杯のセットへ新しい鍵を入れる: 追い出されるのは最新（末尾 way）でも way0 でもなく oldest_way。
    (void)filter.isDuplicate(keys[azaraC::internal::DEDUP_WAYS], base + 10000u, BIG_WINDOW);

    CHECK_FALSE(filter.isDuplicate(keys[oldest_way], base + 10001u, BIG_WINDOW));
    CHECK(filter.isDuplicate(keys[0], base + 10002u, BIG_WINDOW));
    CHECK(filter.isDuplicate(keys[azaraC::internal::DEDUP_WAYS - 1], base + 10003u, BIG_WINDOW));
}

TEST_CASE("DedupFilter: 32bit 時刻のラップをまたぐ victim 選択") {
    // last_seen_ms は uint32 ミリ秒（49.7 日周期）。
    // 同一セット内の差が 2^31 ms（約 24.8 日）を超えると、生の時刻を int32 で引く実装は新しい方を「古い」と誤認し、生きている情報を追い出して再通知させる。
    // unsigned 差なら順序が保たれる。
    // 再現: 同一セットに「34.7 日前のエントリ」と「直近のエントリ」を置き、新規鍵を入れる。
    // 誤実装は直近エントリを追い出す。
    static_assert(DEDUP_SETS > 1, "need multiple sets to isolate a collision");

    // Dedup.cpp の setIndexOf と同じ折り畳み（同ファイルでは static なので再現）。
    auto setOf = [](uint32_t content) {
        uint32_t h = content & 0xFFFFFFu;
        h ^= h >> 8; h ^= h >> 4;
        return (uint32_t)(h & (DEDUP_SETS - 1));
    };
    auto contentOf = [](const DedupKey& k) { return k.packed() | 0x80000000u; };

    // 任意の鍵を基準に、その鍵と同じセットに入る衝突鍵を WAYS+1 個集める。
    const uint32_t want_set = setOf(contentOf(DedupKey{43, 0}));
    DedupKey keys[DEDUP_WAYS + 1];
    int found = 0;
    for (uint32_t i = 0; i < 1000000 && found < DEDUP_WAYS + 1; ++i) {
        DedupKey k{43, (i * 2654435761u) & 0xFFFFFFu};
        if (setOf(contentOf(k)) == want_set) keys[found++] = k;
    }
    REQUIRE(found == DEDUP_WAYS + 1);

    const uint32_t recent_ms = 4000000000u;
    const uint32_t old_ms    = recent_ms - 3000000000u;   // 34.7 日前（差 > 2^31）

    DedupFilter filter;
    // 古い鍵でセットを埋める（WAYS-1 個）。全て old_ms。
    for (int i = 1; i < DEDUP_WAYS; ++i) {
        CHECK_FALSE(filter.isDuplicate(keys[i], old_ms, DEDUP_TEST_WINDOW));
    }
    // 直近のエントリを追加（空き way に入る）。
    CHECK_FALSE(filter.isDuplicate(keys[0], recent_ms, DEDUP_TEST_WINDOW));

    // 新規鍵を入れる。セットが満杯なので最も古い1件だけが追い出されるべきで、直近の keys[0] は残らねばならない。
    CHECK_FALSE(filter.isDuplicate(keys[DEDUP_WAYS], recent_ms + 1000, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(keys[0], recent_ms + 2000, DEDUP_TEST_WINDOW));
}

TEST_CASE("DedupFilter: msg_type が違っても内容が同じなら区別される") {
    // 鍵は {msg_type, crc24} の両方。上位ビットに msg_type を埋める実装で取り違えがないことを確認する。
    DedupFilter filter;
    const DedupKey legacy{28, 0x000003};   // 0x1C000003 相当
    const DedupKey wide{43, 0x000000};     // 0x2B000000 相当

    CHECK_FALSE(filter.isDuplicate(legacy, DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK_FALSE(filter.isDuplicate(wide,   DEDUP_TEST_BASE, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(legacy, DEDUP_TEST_BASE + 1, DEDUP_TEST_WINDOW));
    CHECK(filter.isDuplicate(wide,   DEDUP_TEST_BASE + 1, DEDUP_TEST_WINDOW));
}

TEST_CASE("DedupFilter: 大量のメッセージを処理できる") {
    // 容量を超える流入でも、直近の情報は取りこぼさない（満杯時は最古を置換）。
    DedupFilter filter;
    for (int i = 0; i < 512; ++i) {
        DedupKey key{43, (uint32_t)(0x100000 + i)};
        (void)filter.isDuplicate(key, DEDUP_TEST_BASE + (uint32_t)i, DEDUP_TEST_WINDOW);
    }
    for (int i = 512; i < 512 + AZARAC_DEDUP_WAYS; ++i) {
        DedupKey key{43, (uint32_t)(0x100000 + i)};
        (void)filter.isDuplicate(key, DEDUP_TEST_BASE + (uint32_t)i, DEDUP_TEST_WINDOW);
    }
    for (int i = 512 - AZARAC_DEDUP_WAYS; i < 512 + AZARAC_DEDUP_WAYS; ++i) {
        DedupKey key{43, (uint32_t)(0x100000 + i)};
        CHECK(filter.isDuplicate(key, DEDUP_TEST_BASE + 1000, DEDUP_TEST_WINDOW));
    }
}

// sizeof 回帰ガード: RAM制限のある組込みターゲットで構造体が肥大化した場合に検出する。

#endif // AZARAC_ENABLE_DEDUP

TEST_CASE("Memory: sizeof guards for embedded targets") {
#if defined(__GNUC__) && ARDUINO == 0
    // Message の payload_storage_ = max(sizeof(Mt43Data), sizeof(Mt44Data))
    CHECK(sizeof(Message) <= 420);
    CHECK(sizeof(Mt43Data) <= 240);
    CHECK(sizeof(Mt44Data) <= 420);
    // Parser = NankaiPageBufferManager（AZARAC_NANKAI_BUFFERS × sizeof(NankaiPageBuffer)）+ フレーマ・デコーダ・dedup
    // ホスト既定 BUFFERS=2（63 ページ 1,160 B × 2）で実測 6,624 B。
    CHECK(sizeof(Parser) <= 6700);
#else
    // アーキで sizeof が変わり得るので非 GCC / 組込みではスキップ
    INFO("sizeof guard skipped (non-GCC or ARDUINO target)");
#endif
}

// CHECK 無しのスモークは置かない（クラッシュを検出できない。CI は sanitizer 無しでビルドする）。
// 実ファズは test/fuzz/fuzz_decoder.cpp（make fuzz）。

TEST_CASE("Decoder: getBits64 unaligned, multi-byte, tail, and 64-bit/256-bit boundaries") {
    uint8_t buf[32] = {};
    for (uint8_t i = 0; i < 32; ++i) buf[i] = static_cast<uint8_t>(0xA0u ^ (i * 17u + 3u));

    auto refBits64 = [&](uint16_t start, uint8_t len) -> uint64_t {
        uint64_t v = 0;
        for (uint8_t i = 0; i < len; ++i) {
            uint16_t pos = static_cast<uint16_t>(start + i);
            uint8_t bit = static_cast<uint8_t>((buf[pos >> 3] >> (7u - (pos & 7u))) & 1u);
            v = (v << 1) | bit;
        }
        return v;
    };

    // len == 64 (最大長) と start + len == 256 (末尾ちょうど) は OOB にならない
    TestDecoder::clearOob();
    CHECK(TestDecoder::extractBits64(buf, 0, 64) == refBits64(0, 64));
    CHECK_FALSE(TestDecoder::checkOob());

    TestDecoder::clearOob();
    CHECK(TestDecoder::extractBits64(buf, 192, 64) == refBits64(192, 64));
    CHECK_FALSE(TestDecoder::checkOob());

    // 非バイト境界: head のみ (rem < take, rem == take)、head + 複数バイト (rem >= 8) + tail (rem != 0)
    struct Case { uint16_t start; uint8_t len; };
    const Case cases[] = {
        {3, 4},   // head のみ、rem < take
        {3, 5},   // head のみ、rem == take
        {3, 13},  // head(5) + 1 byte(8)
        {3, 47},  // head(5) + 5 bytes(40) + tail(2)
        {5, 59},  // head(3) + 7 bytes(56)
        {7, 17},  // head(1) + 2 bytes(16)
        {1, 63},  // head(7) + 7 bytes(56)
        {8, 13},  // aligned + 1 byte + tail(5)
    };
    for (const auto& c : cases) {
        TestDecoder::clearOob();
        CHECK(TestDecoder::extractBits64(buf, c.start, c.len) == refBits64(c.start, c.len));
        CHECK_FALSE(TestDecoder::checkOob());
    }
}

#if (AZARAC_ENABLE_VOLCANO)
TEST_CASE("Decoder: Volcano decodes multiple local_govs and stops at zero") {
    uint8_t b[32] = {};
    setBits(b, 0, 8, 0x53);
    setBits(b, 8, 6, 43);
    setBits(b, 14, 3, 1);   // rc
    setBits(b, 17, 4, 8);   // dc = Volcano
    setBits(b, 21, 4, 6);   // month
    setBits(b, 25, 5, 15);  // day
    setBits(b, 30, 5, 12);  // hour
    setBits(b, 35, 6, 30);  // min
    setBits(b, 50, 3, 2);   // ambiguity
    setBits(b, 69, 7, 11);  // warning_code
    setBits(b, 76, 12, 306); // volcano_name
    setBits(b, 88 + 0 * 23, 23, 13101);
    setBits(b, 88 + 1 * 23, 23, 14100);
    setBits(b, 88 + 2 * 23, 23, 22100);
    // slot 3 = 0 (終端)
    setBits(b, 214, 6, 1); // Vn = 1
    setBits(b, 226, 24, crc24qRef(b, 226));

    Frame frame{};
    for (size_t i = 0; i < 32; ++i) frame.bits[i] = b[i];
    frame.svid = 193;
    Decoder dec;
    Message msg{};
    REQUIRE(dec.decode(frame, msg, 1718452800u));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const VolcanoData* vol = mt43->getVolcano();
    REQUIRE(vol != nullptr);
    REQUIRE(vol->lg_count == 3);
    CHECK(vol->local_govs[0] == 13101);
    CHECK(vol->local_govs[1] == 14100);
    CHECK(vol->local_govs[2] == 22100);
}
#endif

#if (AZARAC_ENABLE_NW_PAC_TSUNAMI)
TEST_CASE("Decoder: NwPacTsunami decodes height_code and multiple entries") {
    uint8_t b[32] = {};
    setBits(b, 0, 8, 0x53);
    setBits(b, 8, 6, 43);
    setBits(b, 14, 3, 1);
    setBits(b, 17, 4, 6);   // dc = NwPacTsunami
    setBits(b, 21, 4, 6);
    setBits(b, 25, 5, 15);
    setBits(b, 30, 5, 12);
    setBits(b, 35, 6, 0);
    setBits(b, 53, 3, 2);   // potential
    // Entry 0: Ta=0x123, Th=0x155, Pl=12
    setBits(b, 56 + 0 * 28, 12, 0x123);
    setBits(b, 56 + 0 * 28 + 12, 9, 0x155);
    setBits(b, 56 + 0 * 28 + 21, 7, 12);
    // Entry 1: Ta=0x234, Th=0x0AA, Pl=34
    setBits(b, 56 + 1 * 28, 12, 0x234);
    setBits(b, 56 + 1 * 28 + 12, 9, 0x0AA);
    setBits(b, 56 + 1 * 28 + 21, 7, 34);
    setBits(b, 214, 6, 1); // Vn = 1
    setBits(b, 226, 24, crc24qRef(b, 226));

    Frame frame{};
    for (size_t i = 0; i < 32; ++i) frame.bits[i] = b[i];
    frame.svid = 193;
    Decoder dec;
    Message msg{};
    REQUIRE(dec.decode(frame, msg, 1718452800u));
    const NwPacTsunamiData* nw = msg.getMt43()->getNwPac();
    REQUIRE(nw != nullptr);
    REQUIRE(nw->count == 2);
    CHECK(nw->entries[0].arrival_time_raw == 0x123);
    CHECK(nw->entries[0].height_code == 0x155);
    CHECK(nw->entries[0].region_code == 12);
    CHECK(nw->entries[1].arrival_time_raw == 0x234);
    CHECK(nw->entries[1].height_code == 0x0AA);
    CHECK(nw->entries[1].region_code == 34);
}
#endif

#if (AZARAC_ENABLE_SEISMIC)
TEST_CASE("Decoder: Seismic decodes multiple entries up to 16") {
    uint8_t b[32] = {};
    setBits(b, 0, 8, 0x53);
    setBits(b, 8, 6, 43);
    setBits(b, 14, 3, 1);
    setBits(b, 17, 4, 3);   // dc = Seismic
    setBits(b, 21, 4, 6);
    setBits(b, 25, 5, 15);
    setBits(b, 30, 5, 12);
    setBits(b, 35, 6, 0);
    for (uint8_t i = 0; i < 16; ++i) {
        setBits(b, 69 + i * 9, 3, static_cast<uint32_t>((i % 7) + 1));
        setBits(b, 69 + i * 9 + 3, 6, static_cast<uint32_t>(i + 1));
    }
    setBits(b, 214, 6, 1); // Vn = 1
    setBits(b, 226, 24, crc24qRef(b, 226));

    Frame frame{};
    for (size_t i = 0; i < 32; ++i) frame.bits[i] = b[i];
    frame.svid = 193;
    Decoder dec;
    Message msg{};
    REQUIRE(dec.decode(frame, msg, 1718452800u));
    const SeismicData* seis = msg.getMt43()->getSeismic();
    REQUIRE(seis != nullptr);
    REQUIRE(seis->count == 16);
    CHECK(seis->entries[0].prefecture_code == 1);
    CHECK(seis->entries[15].prefecture_code == 16);
}
#endif

#if (AZARAC_ENABLE_DEDUP)
TEST_CASE("Dedup: LRU evicts strictly oldest timestamp among full ways") {
    DedupFilter filter;
    // 同一セットに衝突する AZARAC_DEDUP_WAYS 件を異なる時刻で挿入 (bit 20..23 は fold しても下位 8bit へ届かない)
    const uint32_t base_t = 100000u;
    std::vector<DedupKey> keys;
    for (int i = 0; i < AZARAC_DEDUP_WAYS; ++i) {
        DedupKey k{43, static_cast<uint32_t>(i + 1u) << 20};
        keys.push_back(k);
        CHECK_FALSE(filter.isDuplicate(k, base_t + static_cast<uint32_t>(i) * 100u, 60000u));
    }
    // 最古 (index 0) を再アクセスして最新にし、index 1 が最古になるようにする
    CHECK(filter.isDuplicate(keys[0], base_t + 1000u, 60000u));

    // 新規キーを挿入すると最古の keys[1] が追い出される
    DedupKey extra{43, static_cast<uint32_t>(AZARAC_DEDUP_WAYS + 1u) << 20};
    CHECK_FALSE(filter.isDuplicate(extra, base_t + 1100u, 60000u));

    // keys[0] は残り、keys[1] は追い出されている
    CHECK(filter.isDuplicate(keys[0], base_t + 1200u, 60000u));
    if (AZARAC_DEDUP_WAYS >= 2) {
        CHECK_FALSE(filter.isDuplicate(keys[1], base_t + 1300u, 60000u));
    }
}
#endif
