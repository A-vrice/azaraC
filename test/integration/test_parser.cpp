// Parser 統合テスト。注: ほとんどのテストは EEW (dc=1) を使う。AZARAC_ENABLE_EEW でガード。

#include <string>
#include <vector>
#include "doctest.h"
#include "../src/Parser.h"
#include "../test_helpers.h"

using namespace azaraC;

// カテゴリ非依存のテスト（常時コンパイル）

#if (AZARAC_ENABLE_NANKAI)
TEST_CASE("Parser getNankaiProgress leaves the output unchanged for an unknown key") {
    Parser parser;

    NankaiProgress progress{1, 2, 3, true};
    CHECK_FALSE(parser.getNankaiProgress(NankaiEventKey{1}, progress));
    CHECK(progress.received_count == 1);
    CHECK(progress.total_pages == 2);
    CHECK(progress.original_total_pages == 3);
    CHECK(progress.truncated);
}
#endif

// 一括入力の等価性（カテゴリ非依存）。
// 逐次 feed(byte) と feed(data, len) が同じ結果を返し、同じ電文を残すことを固定する。
#if (AZARAC_ENABLE_SEISMIC)
namespace {
class ParserTestFramer : public IFramer {
public:
    bool feed(uint8_t byte, Frame& out) override {
        if (byte == 0) return false;
        out = Frame{};
        out.svid = 186;
        setBits(out.bits, 0, 8, byte == 6 ? 0 : 0x53);
        setBits(out.bits, 8, 6, byte == 3 ? 50 : 43);
        setBits(out.bits, 14, 3, 2);
        setBits(out.bits, 17, 4, 3);
        setBits(out.bits, 69, 3, byte == 2 ? 5 : 3);
        setBits(out.bits, 72, 6, 13);
        setBits(out.bits, 214, 6, byte == 4 ? 2 : 1);
        const uint32_t crc = crc24qRef(out.bits, 226);
        setBits(out.bits, 226, 24, byte == 5 ? crc ^ 1u : crc);
        return true;
    }

    void reset() override {}
};
} // namespace

TEST_CASE("Parser: bulk empty input clears validity and preserves rejection reason") {
    Parser parser;
    Message msg;
    msg.valid = true;
    msg.unsupported_reason = UnsupportedReason::UnsupportedVersion;
    const uint8_t input[] = {0};
    SUBCASE("null empty input") { CHECK_FALSE(parser.feed(nullptr, 0, msg)); }
    SUBCASE("null nonempty input") { CHECK_FALSE(parser.feed(nullptr, 10, msg)); }
    SUBCASE("nonnull empty input") { CHECK_FALSE(parser.feed(input, 0, msg)); }
    CHECK_FALSE(msg.valid);
    CHECK(msg.unsupported_reason == UnsupportedReason::UnsupportedVersion);
}

TEST_CASE("Parser: bulk input without an accepted message clears stale validity") {
    ParserTestFramer framer;
    Parser parser(framer);
    Message msg;
    msg.valid = true;
    uint8_t input[] = {0};
    SUBCASE("incomplete frame") {}
    SUBCASE("unknown MT") { input[0] = 3; }
    SUBCASE("unsupported version") { input[0] = 4; }
    SUBCASE("invalid CRC") { input[0] = 5; }
    SUBCASE("invalid preamble") { input[0] = 6; }
    CHECK_FALSE(parser.feed(input, sizeof(input), msg));
    CHECK_FALSE(msg.valid);
    const UnsupportedReason expected = input[0] == 3 ? UnsupportedReason::UnknownCategory
        : input[0] == 4 ? UnsupportedReason::UnsupportedVersion : UnsupportedReason::None;
    CHECK(msg.unsupported_reason == expected);
}

TEST_CASE("Parser: decoder rejection leaves byte output invalid") {
    ParserTestFramer framer;
    Parser parser(framer);
    Message msg;
    uint8_t input = 3;
    SUBCASE("unknown MT") {}
    SUBCASE("unsupported version") { input = 4; }
    SUBCASE("invalid CRC") { input = 5; }
    SUBCASE("invalid preamble") { input = 6; }
    msg.valid = true;
    CHECK_FALSE(parser.feed(input, msg));
    CHECK_FALSE(msg.valid);
}

TEST_CASE("Parser: bulk failure after success invalidates output without losing retention") {
    ParserTestFramer framer;
    Parser parser(framer);
    Message msg;
    const uint8_t input[] = {1, 2, 2, 3};
    REQUIRE(parser.feed(input, sizeof(input), msg));
    REQUIRE(msg.valid);
    REQUIRE(msg.getMt43() != nullptr);
    REQUIRE(msg.getMt43()->getSeismic() != nullptr);
    CHECK(msg.getMt43()->getSeismic()->entries[0].intensity_code == 5);
    const uint8_t incomplete[] = {0};
    CHECK_FALSE(parser.feed(incomplete, sizeof(incomplete), msg));
    CHECK_FALSE(msg.valid);
}

static std::string makeSeismicNmea(uint8_t intensity);
static std::string makeOtherMtNmea();

TEST_CASE("Parser: bulk feed is equivalent to byte-by-byte feed") {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 2);       // 報告分類
    setBits(bits, 17, 4, 3);       // 震度
    setBits(bits, 214, 6, 1);      // Vn
    setBits(bits, 226, 24, crc24qRef(bits, 226));
    const std::string nmea = makeNmeaQzqsm(58, bits);

    Parser byte_parser;
    Message byte_msg;
    bool byte_out = false;
    for (char c : nmea) {
        if (byte_parser.feed(static_cast<uint8_t>(c), byte_msg, 0)) byte_out = true;
    }
    REQUIRE(byte_out);

    Parser bulk_parser;
    Message bulk_msg;
    const bool bulk_out = bulk_parser.feed(
        reinterpret_cast<const uint8_t*>(nmea.data()), nmea.size(), bulk_msg, 0);

    CHECK(bulk_out == byte_out);
    CHECK(bulk_msg.valid == byte_msg.valid);
    CHECK(bulk_msg.msg_type == byte_msg.msg_type);
    CHECK(bulk_msg.svid == byte_msg.svid);
    CHECK(bulk_msg.crc24 == byte_msg.crc24);
    CHECK(bulk_msg.payload_type == byte_msg.payload_type);
    CHECK(bulk_msg.unsupported_reason == byte_msg.unsupported_reason);
    const Mt43Data* bulk_mt43 = bulk_msg.getMt43();
    const Mt43Data* byte_mt43 = byte_msg.getMt43();
    REQUIRE((bulk_mt43 != nullptr) == (byte_mt43 != nullptr));
    if (bulk_mt43 && byte_mt43 && bulk_mt43->getSeismic() && byte_mt43->getSeismic()) {
        CHECK(bulk_mt43->getSeismic()->entries[0].intensity_code ==
              byte_mt43->getSeismic()->entries[0].intensity_code);
    }
}

TEST_CASE("Parser: bulk feed is equivalent to byte-by-byte feed for concatenated and invalid input") {
    SUBCASE("concatenated valid frames") {
        const std::string input = makeSeismicNmea(3) + makeSeismicNmea(5);
        Parser byte_parser;
        Message byte_msg;
        bool byte_out = false;
        for (char c : input) {
            byte_out = byte_parser.feed(static_cast<uint8_t>(c), byte_msg, 0) || byte_out;
        }
        Parser bulk_parser;
        Message bulk_msg;
        const bool bulk_out = bulk_parser.feed(
            reinterpret_cast<const uint8_t*>(input.data()), input.size(), bulk_msg, 0);

        CHECK(bulk_out == byte_out);
        REQUIRE(bulk_msg.valid == byte_msg.valid);
        REQUIRE(bulk_msg.getMt43() != nullptr);
        REQUIRE(byte_msg.getMt43() != nullptr);
        CHECK(bulk_msg.getMt43()->getSeismic()->entries[0].intensity_code ==
              byte_msg.getMt43()->getSeismic()->entries[0].intensity_code);
    }

    SUBCASE("invalid frame") {
        const std::string input = makeOtherMtNmea();
        Parser byte_parser;
        Message byte_msg;
        bool byte_out = false;
        for (char c : input) {
            byte_out = byte_parser.feed(static_cast<uint8_t>(c), byte_msg, 0) || byte_out;
        }
        Parser bulk_parser;
        Message bulk_msg;
        const bool bulk_out = bulk_parser.feed(
            reinterpret_cast<const uint8_t*>(input.data()), input.size(), bulk_msg, 0);

        CHECK(bulk_out == byte_out);
        CHECK(bulk_msg.valid == byte_msg.valid);
        CHECK(bulk_msg.unsupported_reason == byte_msg.unsupported_reason);
    }
}

TEST_CASE("Parser: bulk feed reports no message for incomplete input") {
    Parser parser;
    Message msg;
    // 途中で切れた文（完成すれば 1 通だが、ここでは '$QZQSM,55,' まで）。
    static const char partial[] = "$QZQSM,55,00";
    CHECK_FALSE(parser.feed(reinterpret_cast<const uint8_t*>(partial), sizeof(partial) - 1, msg, 0));
    // nullptr / len=0 は何もせず false。
    CHECK_FALSE(parser.feed(nullptr, 0, msg, 0));
    CHECK_FALSE(parser.feed(nullptr, 10, msg, 0));
    CHECK_FALSE(parser.feed(reinterpret_cast<const uint8_t*>(""), 0, msg, 0));
}

static std::string makeSeismicNmea(uint8_t intensity) {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 2);
    setBits(bits, 17, 4, 3);
    setBits(bits, 69, 3, intensity);   // 先頭エントリの震度
    setBits(bits, 72, 6, 13);          // 先頭エントリの都道府県
    setBits(bits, 214, 6, 1);
    setBits(bits, 226, 24, crc24qRef(bits, 226));
    return makeNmeaQzqsm(58, bits) + "\r\n";
}

// 43/44 以外の MT（L1S では DCR 以外の MT も毎秒流れる）。
static std::string makeOtherMtNmea() {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x9A);
    setBits(bits, 8, 6, 50);
    setBits(bits, 226, 24, crc24qRef(bits, 226));
    return makeNmeaQzqsm(58, bits) + "\r\n";
}

// 成立後のフレームの復号が out を clear() しても、true のときは成立した電文が残ること。
TEST_CASE("Parser: bulk feed keeps the message when a rejected frame follows") {
    const std::string a = makeSeismicNmea(3);
    SUBCASE("duplicate follows") {
        Parser parser;
        Message msg;
        const std::string s = a + a;
        REQUIRE(parser.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size(), msg, 0));
        CHECK(msg.valid);
        CHECK(msg.msg_type == 43);
        CHECK(msg.payload_type == MsgPayloadType::Mt43);
    }
    SUBCASE("non-DCR MT follows") {
        Parser parser;
        Message msg;
        const std::string s = a + makeOtherMtNmea();
        REQUIRE(parser.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size(), msg, 0));
        CHECK(msg.valid);
        CHECK(msg.msg_type == 43);
        CHECK(msg.payload_type == MsgPayloadType::Mt43);
    }
}

TEST_CASE("Parser: bulk feed leaves the last message of several") {
    Parser parser;
    Message msg;
    const std::string s = makeSeismicNmea(3) + makeSeismicNmea(5) + makeOtherMtNmea();
    REQUIRE(parser.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size(), msg, 0));
    REQUIRE(msg.valid);
    const Mt43Data* d = msg.getMt43();
    REQUIRE(d != nullptr);
    REQUIRE(d->getSeismic() != nullptr);
    CHECK(d->getSeismic()->entries[0].intensity_code == 5);
}

TEST_CASE("Parser: feedUntilMessage returns every message in a buffer") {
    Parser parser;
    Message msg;
    const std::string a = makeSeismicNmea(3);
    const std::string b = makeSeismicNmea(5);
    const std::string s = a + makeOtherMtNmea() + b;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(s.data());
    size_t n = s.size();
    std::vector<uint8_t> intensities;
    size_t first_used = 0;
    while (n > 0) {
        const size_t used = parser.feedUntilMessage(p, n, msg, 0);
        REQUIRE(used > 0);
        REQUIRE(used <= n);
        if (first_used == 0) first_used = used;
        if (msg.valid) {
            const Mt43Data* d = msg.getMt43();
            REQUIRE(d != nullptr);
            REQUIRE(d->getSeismic() != nullptr);
            intensities.push_back(d->getSeismic()->entries[0].intensity_code);
        }
        p += used;
        n -= used;
    }
    // 他 MT は落ち、2 通が送信順に出る。最初の 1 通は先頭の文の中で止まる。
    REQUIRE(intensities.size() == 2);
    CHECK(intensities[0] == 3);
    CHECK(intensities[1] == 5);
    CHECK(first_used == a.size() - 4);
}

TEST_CASE("Parser: feedUntilMessage consumes everything when nothing completes") {
    Parser parser;
    Message msg;
    msg.valid = true;
    static const char partial[] = "$QZQSM,55,00";
    CHECK(parser.feedUntilMessage(reinterpret_cast<const uint8_t*>(partial), sizeof(partial) - 1, msg, 0)
          == sizeof(partial) - 1);
    CHECK_FALSE(msg.valid);

    const std::string other = makeOtherMtNmea();
    msg.valid = true;
    CHECK(parser.feedUntilMessage(reinterpret_cast<const uint8_t*>(other.data()), other.size(), msg, 0)
          == other.size());
    CHECK_FALSE(msg.valid);

    msg.valid = true;
    CHECK(parser.feedUntilMessage(nullptr, 10, msg, 0) == 0);
    CHECK_FALSE(msg.valid);
}
TEST_CASE("Parser: bulk feed reports the decoder's rejection reason") {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 2);
    setBits(bits, 17, 4, 3);
    setBits(bits, 214, 6, 2);      // 未対応の Vn
    setBits(bits, 226, 24, crc24qRef(bits, 226));
    const std::string s = makeNmeaQzqsm(58, bits) + "\r\n";
    Parser parser;
    Message msg;
    CHECK_FALSE(parser.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size(), msg, 0));
    CHECK(msg.unsupported_reason == UnsupportedReason::UnsupportedVersion);
}

#endif // (AZARAC_ENABLE_SEISMIC)
// 予報区ビットマップ（bit 130..209 = 予報区 1..80）の境界と全数

#if (AZARAC_ENABLE_EEW)
// 予報区 i は bit 130 + (i-1) の 1 bit だけ。1 区ずつ立てて、他の区と隣接フィールドを汚さないことを全数で確かめる。
TEST_CASE("EEW: each forecast region code occupies exactly one bit") {
    for (uint16_t region = 1; region <= 80; ++region) {
        CAPTURE(region);
        uint8_t bits[32];
        beginMt43Frame(bits, /*category=*/1);
        setBits(bits, 122, 4, 3);          // intensity_lower（直前のフィールド）
        setBits(bits, 126, 4, 7);          // intensity_upper（直後のフィールド）
        putEewRegion(bits, static_cast<uint8_t>(region));
        finishFrame(bits);

        Message msg;
        REQUIRE(decodeMt43Bits(bits, msg, 0));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const EewData* eew = mt43->getEew();
        REQUIRE(eew != nullptr);
        CHECK(eew->regionCount() == 1);
        CHECK(eew->regionAt(0) == static_cast<uint8_t>(region));
        CHECK(eew->regionAt(1) == 0);      // 範囲外は 0
        // 隣接フィールドとバージョンが壊れていない（境界の off-by-one 検出）
        CHECK(eew->intensity_lower == 3);
        CHECK(eew->intensity_upper == 7);
        CHECK(mt43->version == 1);
        CHECK(eew->notification_count == 0);
    }
}

TEST_CASE("EEW: regions are listed in ascending code order") {
    // 入力順に関係なく、1 から 80 の昇順で列挙される。
    const uint8_t regions[] = {80, 1, 40, 39, 41};
    uint8_t bits[32];
    beginMt43Frame(bits, /*category=*/1);
    for (uint8_t region : regions) putEewRegion(bits, region);
    finishFrame(bits);

    Message msg;
    REQUIRE(decodeMt43Bits(bits, msg, 0));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const EewData* eew = mt43->getEew();
    REQUIRE(eew != nullptr);
    REQUIRE(eew->regionCount() == 5);
    const uint8_t expected[] = {1, 39, 40, 41, 80};
    for (uint8_t i = 0; i < 5; ++i) {
        CAPTURE(i);
        CHECK(eew->regionAt(i) == expected[i]);
    }
    CHECK(eew->regionAt(5) == 0);
}

TEST_CASE("EEW: all eighty regions fit in the bitmap") {
    uint8_t bits[32];
    beginMt43Frame(bits, /*category=*/1);
    for (uint16_t region = 1; region <= 80; ++region) putEewRegion(bits, static_cast<uint8_t>(region));
    finishFrame(bits);

    Message msg;
    REQUIRE(decodeMt43Bits(bits, msg, 0));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const EewData* eew = mt43->getEew();
    REQUIRE(eew != nullptr);
    REQUIRE(eew->regionCount() == 80);
    for (uint8_t i = 0; i < 80; ++i) {
        CAPTURE(i);
        CHECK(eew->regionAt(i) == static_cast<uint8_t>(i + 1));
    }
    CHECK(eew->regionAt(80) == 0);
}

TEST_CASE("EEW: any region pattern enumerates exactly the set bits") {
    // 期待値はテスト側で独立に組み立てた予報区の並び（実装の再計算ではない）。
    uint32_t state = 0x12345678u;
    for (int pattern = 0; pattern < 64; ++pattern) {
        CAPTURE(pattern);
        uint8_t bits[32];
        beginMt43Frame(bits, /*category=*/1);
        uint8_t expected[80];
        uint8_t expected_count = 0;
        for (uint16_t region = 1; region <= 80; ++region) {
            state = state * 1664525u + 1013904223u;   // LCG
            if ((state >> 16) & 1u) {
                putEewRegion(bits, static_cast<uint8_t>(region));
                expected[expected_count++] = static_cast<uint8_t>(region);
            }
        }
        finishFrame(bits);

        Message msg;
        REQUIRE(decodeMt43Bits(bits, msg, 0));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const EewData* eew = mt43->getEew();
        REQUIRE(eew != nullptr);
        CHECK(eew->regionCount() == expected_count);
        for (uint8_t i = 0; i < expected_count; ++i) {
            CHECK(eew->regionAt(i) == expected[i]);
        }
        CHECK(eew->regionAt(expected_count) == 0);
    }
}
#endif // AZARAC_ENABLE_EEW

// 気象・洪水・海上の終端条件（エントリ全体が 0 で終端）と各フィールドの分解

#if (AZARAC_ENABLE_WEATHER)
TEST_CASE("Weather: entries end at the first all-zero entry") {
    uint8_t bits[32];
    beginMt43Frame(bits, /*category=*/10);
    setBits(bits, 53, 3, 1);                       // 発表状態
    putWeatherEntry(bits, 0, 2, 80000);
    putWeatherEntry(bits, 1, 23, 130000);
    putWeatherEntry(bits, 2, 1, 1);
    // 4 件目（index 3）は 0 のままなので、そこで終端する。5 件目の値は読まれない。
    putWeatherEntry(bits, 4, 6, 999999);
    finishFrame(bits);

    Message msg;
    REQUIRE(decodeMt43Bits(bits, msg, 0));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const WeatherData* wx = mt43->getWeather();
    REQUIRE(wx != nullptr);
    CHECK(wx->warning_state == 1);
    REQUIRE(wx->count == 3);
    CHECK(wx->entries[0].sub_category == 2);
    CHECK(wx->entries[0].region_code == 80000);
    CHECK(wx->entries[1].sub_category == 23);
    CHECK(wx->entries[1].region_code == 130000);
    CHECK(wx->entries[2].sub_category == 1);
    CHECK(wx->entries[2].region_code == 1);
}

TEST_CASE("Weather: an entry is read while either field is set") {
    struct Case { uint8_t sub; uint32_t region; const char* name; uint8_t expected_count; };
    const Case cases[] = {
        {0, 5, "region only", 2},
        {5, 0, "sub-category only", 2},
        {0, 0, "both zero ends the list", 0},
    };

    for (const Case& c : cases) {
        CAPTURE(c.name);
        uint8_t bits[32];
        beginMt43Frame(bits, /*category=*/10);
        putWeatherEntry(bits, 0, c.sub, c.region);
        putWeatherEntry(bits, 1, 2, 80000);        // 終端していなければ 2 件目も読まれる
        finishFrame(bits);

        Message msg;
        REQUIRE(decodeMt43Bits(bits, msg, 0));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const WeatherData* wx = mt43->getWeather();
        REQUIRE(wx != nullptr);
        CHECK(wx->count == c.expected_count);
        if (c.expected_count == 2) {
            CHECK(wx->entries[0].sub_category == c.sub);
            CHECK(wx->entries[0].region_code == c.region);
            // 1 件目が非ゼロなら終端しないので、後続のエントリも読まれる
            CHECK(wx->entries[1].sub_category == 2);
            CHECK(wx->entries[1].region_code == 80000);
        }
    }
}

TEST_CASE("Weather: all six entries are read") {
    uint8_t bits[32];
    beginMt43Frame(bits, /*category=*/10);
    for (uint8_t i = 0; i < 6; ++i) {
        putWeatherEntry(bits, i, static_cast<uint8_t>(i + 1), static_cast<uint32_t>(1000 + i));
    }
    finishFrame(bits);

    Message msg;
    REQUIRE(decodeMt43Bits(bits, msg, 0));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const WeatherData* wx = mt43->getWeather();
    REQUIRE(wx != nullptr);
    REQUIRE(wx->count == 6);                       // 容量の境界（6 件で満杯）
    for (uint8_t i = 0; i < 6; ++i) {
        CAPTURE(i);
        CHECK(wx->entries[i].sub_category == static_cast<uint8_t>(i + 1));
        CHECK(wx->entries[i].region_code == static_cast<uint32_t>(1000 + i));
    }
}

TEST_CASE("Weather: every bit of an entry decodes to its field") {
    // 24 bit を 1 bit ずつ立て、5 bit の Ww と 19 bit の予報区の境界を固定する。
    for (uint8_t bit = 0; bit < 24; ++bit) {
        CAPTURE(bit);
        const uint8_t sub = (bit >= 19) ? static_cast<uint8_t>(1u << (bit - 19)) : 0;
        const uint32_t region = (bit < 19) ? (1u << bit) : 0u;

        uint8_t bits[32];
        beginMt43Frame(bits, /*category=*/10);
        putWeatherEntry(bits, 0, sub, region);
        finishFrame(bits);

        Message msg;
        REQUIRE(decodeMt43Bits(bits, msg, 0));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const WeatherData* wx = mt43->getWeather();
        REQUIRE(wx != nullptr);
        REQUIRE(wx->count == 1);
        CHECK(wx->entries[0].sub_category == sub);
        CHECK(wx->entries[0].region_code == region);
    }
}
#endif // AZARAC_ENABLE_WEATHER

#if (AZARAC_ENABLE_FLOOD)
TEST_CASE("Flood: entries end at the first all-zero entry") {
    uint8_t bits[32];
    beginMt43Frame(bits, /*category=*/11);
    putFloodEntry(bits, 0, 2, 0x0000012345ABCDull);
    // 2 件目（index 1）は 0 のままなので、そこで終端する。3 件目の値は読まれない。
    putFloodEntry(bits, 2, 4, 1);
    finishFrame(bits);

    Message msg;
    REQUIRE(decodeMt43Bits(bits, msg, 0));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const FloodData* flood = mt43->getFlood();
    REQUIRE(flood != nullptr);
    REQUIRE(flood->count == 1);
    CHECK(flood->entries[0].warning_level == 2);
    CHECK(flood->entries[0].region_code == 0x0000012345ABCDull);
}

TEST_CASE("Flood: an entry is read while either field is set") {
    struct Case { uint8_t level; uint64_t region; const char* name; uint8_t expected_count; };
    const Case cases[] = {
        {0, 1, "region only", 2},
        {1, 0, "warning level only", 2},
        {0, 0, "both zero ends the list", 0},
    };

    for (const Case& c : cases) {
        CAPTURE(c.name);
        uint8_t bits[32];
        beginMt43Frame(bits, /*category=*/11);
        putFloodEntry(bits, 0, c.level, c.region);
        putFloodEntry(bits, 1, 3, 100);            // 終端していなければ 2 件目も読まれる
        finishFrame(bits);

        Message msg;
        REQUIRE(decodeMt43Bits(bits, msg, 0));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const FloodData* flood = mt43->getFlood();
        REQUIRE(flood != nullptr);
        CHECK(flood->count == c.expected_count);
        if (c.expected_count == 2) {
            CHECK(flood->entries[0].warning_level == c.level);
            CHECK(flood->entries[0].region_code == c.region);
            // 1 件目が非ゼロなら終端しないので、後続のエントリも読まれる
            CHECK(flood->entries[1].warning_level == 3);
            CHECK(flood->entries[1].region_code == 100);
        }
    }
}

TEST_CASE("Flood: all three entries are read") {
    uint8_t bits[32];
    beginMt43Frame(bits, /*category=*/11);
    for (uint8_t i = 0; i < 3; ++i) {
        putFloodEntry(bits, i, static_cast<uint8_t>(i + 1), static_cast<uint64_t>(i + 1));
    }
    finishFrame(bits);

    Message msg;
    REQUIRE(decodeMt43Bits(bits, msg, 0));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const FloodData* flood = mt43->getFlood();
    REQUIRE(flood != nullptr);
    REQUIRE(flood->count == 3);                    // 容量の境界（3 件で満杯）
    for (uint8_t i = 0; i < 3; ++i) {
        CAPTURE(i);
        CHECK(flood->entries[i].warning_level == static_cast<uint8_t>(i + 1));
        CHECK(flood->entries[i].region_code == static_cast<uint64_t>(i + 1));
    }
}

TEST_CASE("Flood: every bit of an entry decodes to its field") {
    // 44 bit を 1 bit ずつ立て、4 bit の Lv と 40 bit の予報区の境界を固定する。
    for (uint8_t bit = 0; bit < 44; ++bit) {
        CAPTURE(bit);
        const uint8_t level = (bit >= 40) ? static_cast<uint8_t>(1u << (bit - 40)) : 0;
        const uint64_t region = (bit < 40) ? (1ull << bit) : 0ull;

        uint8_t bits[32];
        beginMt43Frame(bits, /*category=*/11);
        putFloodEntry(bits, 0, level, region);
        finishFrame(bits);

        Message msg;
        REQUIRE(decodeMt43Bits(bits, msg, 0));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const FloodData* flood = mt43->getFlood();
        REQUIRE(flood != nullptr);
        REQUIRE(flood->count == 1);
        CHECK(flood->entries[0].warning_level == level);
        CHECK(flood->entries[0].region_code == region);
    }
}
#endif // AZARAC_ENABLE_FLOOD

#if (AZARAC_ENABLE_MARINE)
TEST_CASE("Marine: entries end at the first all-zero entry") {
    uint8_t bits[32];
    beginMt43Frame(bits, /*category=*/14);
    putMarineEntry(bits, 0, 10, 5);
    putMarineEntry(bits, 1, 0, 16383);
    // 3 件目（index 2）は 0 のままなので、そこで終端する。4 件目の値は読まれない。
    putMarineEntry(bits, 3, 23, 100);
    finishFrame(bits);

    Message msg;
    REQUIRE(decodeMt43Bits(bits, msg, 0));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const MarineData* marine = mt43->getMarine();
    REQUIRE(marine != nullptr);
    REQUIRE(marine->count == 2);
    CHECK(marine->entries[0].warning_code == 10);
    CHECK(marine->entries[0].region_code == 5);
    CHECK(marine->entries[1].warning_code == 0);
    CHECK(marine->entries[1].region_code == 16383);
}

TEST_CASE("Marine: an entry is read while either field is set") {
    struct Case { uint8_t dw; uint16_t region; const char* name; uint8_t expected_count; };
    const Case cases[] = {
        {0, 5, "region only (解除)", 2},
        {31, 0, "warning code only", 2},
        {0, 0, "both zero ends the list", 0},
    };

    for (const Case& c : cases) {
        CAPTURE(c.name);
        uint8_t bits[32];
        beginMt43Frame(bits, /*category=*/14);
        putMarineEntry(bits, 0, c.dw, c.region);
        putMarineEntry(bits, 1, 10, 5);            // 終端していなければ 2 件目も読まれる
        finishFrame(bits);

        Message msg;
        REQUIRE(decodeMt43Bits(bits, msg, 0));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const MarineData* marine = mt43->getMarine();
        REQUIRE(marine != nullptr);
        CHECK(marine->count == c.expected_count);
        if (c.expected_count == 2) {
            CHECK(marine->entries[0].warning_code == c.dw);
            CHECK(marine->entries[0].region_code == c.region);
            // 1 件目が非ゼロなら終端しないので、後続のエントリも読まれる
            CHECK(marine->entries[1].warning_code == 10);
            CHECK(marine->entries[1].region_code == 5);
        }
    }
}

TEST_CASE("Marine: all eight entries are read") {
    uint8_t bits[32];
    beginMt43Frame(bits, /*category=*/14);
    for (uint8_t i = 0; i < 8; ++i) {
        putMarineEntry(bits, i, static_cast<uint8_t>(i + 1), static_cast<uint16_t>(100 + i));
    }
    finishFrame(bits);

    Message msg;
    REQUIRE(decodeMt43Bits(bits, msg, 0));
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    const MarineData* marine = mt43->getMarine();
    REQUIRE(marine != nullptr);
    REQUIRE(marine->count == 8);                   // 容量の境界（8 件で満杯）
    for (uint8_t i = 0; i < 8; ++i) {
        CAPTURE(i);
        CHECK(marine->entries[i].warning_code == static_cast<uint8_t>(i + 1));
        CHECK(marine->entries[i].region_code == static_cast<uint16_t>(100 + i));
    }
}

TEST_CASE("Marine: every bit of an entry decodes to its field") {
    // 19 bit を 1 bit ずつ立て、5 bit の Dw と 14 bit の予報区の境界を固定する。
    for (uint8_t bit = 0; bit < 19; ++bit) {
        CAPTURE(bit);
        const uint8_t dw = (bit >= 14) ? static_cast<uint8_t>(1u << (bit - 14)) : 0;
        const uint16_t region = (bit < 14) ? static_cast<uint16_t>(1u << bit) : 0;

        uint8_t bits[32];
        beginMt43Frame(bits, /*category=*/14);
        putMarineEntry(bits, 0, dw, region);
        finishFrame(bits);

        Message msg;
        REQUIRE(decodeMt43Bits(bits, msg, 0));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const MarineData* marine = mt43->getMarine();
        REQUIRE(marine != nullptr);
        REQUIRE(marine->count == 1);
        CHECK(marine->entries[0].warning_code == dw);
        CHECK(marine->entries[0].region_code == region);
    }
}
#endif // AZARAC_ENABLE_MARINE


// EEW 依存のテスト（dc=1）

#if (AZARAC_ENABLE_EEW)

// reset の framer 状態クリアを検証するための最小 EEW 文。
static std::string makeEewNmea58() {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    setBits(bits, 226, 24, crc24qRef(bits, 226));
    return makeNmeaQzqsm(58, bits);
}

static std::vector<uint8_t> makeEewUbx193() {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    setBits(bits, 226, 24, crc24qRef(bits, 226));
    return makeUbxSfrbx(193, bits);
}

TEST_CASE("Parser AUTO mode: NMEA message decoded") {
    Parser parser;
    Message msg;

    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);
    std::string nmea = makeNmeaQzqsm(58, bits);

    bool output = false;
    for (size_t i = 0; i < nmea.length(); i++) {
        if (parser.feed(nmea[i], msg, 0)) {
            output = true;
            break;
        }
    }

    CHECK(output);
    CHECK(msg.valid);
    CHECK(msg.msg_type == 43);
    CHECK(msg.payload_type == MsgPayloadType::Mt43);
}

TEST_CASE("Parser: CRC 不正のフレームは svid を残さない") {
    Parser parser;
    Message msg;

    // 正常なフレームで svid を入れる
    const std::string good = makeEewNmea58();
    bool output = false;
    for (size_t i = 0; i < good.length(); ++i) {
        if (parser.feed(good[i], msg, 0)) { output = true; break; }
    }
    CHECK(output);
    CHECK(msg.svid == 186);  // NMEA の Satellite ID 58 は PRN 186 に正規化される

    // CRC だけ壊す（NMEA チェックサムは作り直すのでフレーマは通る）
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    setBits(bits, 226, 24, 0xDEADBEu);
    const std::string bad = makeNmeaQzqsm(61, bits);

    bool accepted = false;
    for (size_t i = 0; i < bad.length(); ++i) {
        if (parser.feed(bad[i], msg, 0)) accepted = true;
    }
    CHECK_FALSE(accepted);
    CHECK_FALSE(msg.valid);
    CHECK(msg.svid == 0);  // 直前の 186 も、壊れたフレームの 189 も残らない
}

// F1 契約: 不完全入力は feed=false を返し続け、完成フレームでフレーマ状態が回復する。
// 回復フレームは別 identity（report minute を変更）にして、dedup 有効でも抑止されず全ビルドで回復を検証する。
TEST_CASE("Parser: incomplete input never reports success and recovers") {
    Parser parser;
    Message msg;

    const std::string good = makeEewNmea58();
    bool output = false;
    for (size_t i = 0; i < good.length(); ++i) {
        if (parser.feed(good[i], msg, 0)) { output = true; break; }
    }
    REQUIRE(output);
    CHECK(msg.valid == true);

    // 不完全な $QZQSM 文（チェックサム無し）を 1 バイトずつ投入 → すべて false。
    const std::string partial = "$QZQSM,58,9AAF";
    for (size_t i = 0; i < partial.length(); ++i) {
        INFO("partial byte ", i);
        CHECK_FALSE(parser.feed(partial[i], msg, 0));
    }

    // 別 identity の完成フレームで状態が回復する（同一再投入は dedup が抑止するのが正しいため minute を変える）。
    uint8_t rbits[32] = {};
    setBits(rbits, 0, 8, 0x53);
    setBits(rbits, 8, 6, 43);
    setBits(rbits, 14, 3, 1);
    setBits(rbits, 17, 4, 1);
    setBits(rbits, 35, 6, 1);   // report minute=1 → 先頭フレームと別の dedup identity
    setBits(rbits, 214, 6, 1);
    setBits(rbits, 226, 24, crc24qRef(rbits, 226));
    const std::string recovery = makeNmeaQzqsm(58, rbits);
    bool recovered = false;
    for (size_t i = 0; i < recovery.length(); ++i) {
        if (parser.feed(recovery[i], msg, 0)) { recovered = true; break; }
    }
    CHECK(recovered);
    CHECK(msg.valid == true);
}

TEST_CASE("Parser AUTO mode: UBX message decoded") {
    Parser parser;
    Message msg;

    uint8_t nav_bits[32] = {};
    setBits(nav_bits, 0, 8, 0x53);
    setBits(nav_bits, 8, 6, 43);
    setBits(nav_bits, 17, 4, 1);
    setBits(nav_bits, 214, 6, 1);
    uint32_t crc = crc24qRef(nav_bits, 226);
    setBits(nav_bits, 226, 24, crc);
    auto ubx = makeUbxSfrbx(193, nav_bits);

    bool output = false;
    for (auto b : ubx) {
        if (parser.feed(b, msg, 0)) {
            output = true;
            break;
        }
    }

    CHECK(output);
    CHECK(msg.valid);
    CHECK(msg.msg_type == 43);
    CHECK(msg.payload_type == MsgPayloadType::Mt43);
    REQUIRE(msg.getMt43() != nullptr);
    CHECK(msg.getMt43()->disaster_category == 1);
}

#if AZARAC_ENABLE_DEDUP
TEST_CASE("Parser EEW duplicate suppression") {
    Parser parser;
    Message msg;

    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);
    std::string nmea = makeNmeaQzqsm(58, bits);

    bool output1 = false;
    for (size_t i = 0; i < nmea.length(); i++) {
        if (parser.feed(nmea[i], msg, 0)) {
            output1 = true;
            break;
        }
    }
    CHECK(output1);
    CHECK(msg.valid);

    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    CHECK(mt43->disaster_category == 1);

    bool output2 = false;
    for (size_t i = 0; i < nmea.length(); i++) {
        if (parser.feed(nmea[i], msg, 0)) {
            output2 = true;
            break;
        }
    }
    CHECK_FALSE(output2);
}
#endif // AZARAC_ENABLE_DEDUP

TEST_CASE("Parser reset clears state") {
    Parser parser;
    Message msg;

    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);
    std::string nmea = makeNmeaQzqsm(58, bits);

    bool output1 = false;
    for (size_t i = 0; i < nmea.length(); i++) {
        if (parser.feed(nmea[i], msg, 0)) {
            output1 = true;
            break;
        }
    }
    CHECK(output1);

    parser.reset();

    bool output2 = false;
    for (size_t i = 0; i < nmea.length(); i++) {
        if (parser.feed(nmea[i], msg, 0)) {
            output2 = true;
            break;
        }
    }
    CHECK(output2);
}

// NMEA 部は EEW (dc=1)、UBX 部は DCX (MT=44) を使う。両マクロが必要。
#if (AZARAC_ENABLE_DCX_CAMF)
TEST_CASE("Parser handles mixed NMEA and UBX messages") {
    Parser parser;
    Message msg;

    uint8_t bits1[32] = {};
    setBits(bits1, 0, 8, 0x53);
    setBits(bits1, 8, 6, 43);
    setBits(bits1, 14, 3, 1);
    setBits(bits1, 17, 4, 1);
    setBits(bits1, 214, 6, 1);
    uint32_t crc1 = crc24qRef(bits1, 226);
    setBits(bits1, 226, 24, crc1);
    std::string nmea1 = makeNmeaQzqsm(58, bits1);

    bool output1 = false;
    for (size_t i = 0; i < nmea1.length(); i++) {
        if (parser.feed(nmea1[i], msg, 0)) {
            output1 = true;
            break;
        }
    }
    CHECK(output1);
    CHECK(msg.payload_type == MsgPayloadType::Mt43);

    uint8_t nav_bits[32] = {};
    setBits(nav_bits, 0, 8, 0x53);
    setBits(nav_bits, 8, 6, 44);
    setBits(nav_bits, 24, 2, 1);
    setBits(nav_bits, 26, 9, 111);
    setBits(nav_bits, 214, 6, 1);
    uint32_t crc2 = crc24qRef(nav_bits, 226);
    setBits(nav_bits, 226, 24, crc2);
    auto ubx = makeUbxSfrbx(193, nav_bits);

    bool output2 = false;
    for (auto b : ubx) {
        if (parser.feed(b, msg, 0)) {
            output2 = true;
            break;
        }
    }
    CHECK(output2);
    CHECK(msg.payload_type == MsgPayloadType::Mt44);
}
#endif // AZARAC_ENABLE_DCX_CAMF


TEST_CASE("Parser: long garbage between valid frames recovers") {
    azaraC::Parser parser;
    azaraC::Message msg;

    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);
    std::string nmea = makeNmeaQzqsm(58, bits);

    std::string garbage;
    for (int i = 0; i < 1000; ++i) {
        garbage += static_cast<char>(0x41 + (i % 26));
    }
    std::string stream = garbage + nmea;

    bool output = false;
    for (size_t i = 0; i < stream.length(); ++i) {
        if (parser.feed(stream[i], msg, 0)) {
            output = true;
            break;
        }
    }
    CHECK(output);
    CHECK(msg.valid);
    CHECK(msg.payload_type == azaraC::MsgPayloadType::Mt43);
}

TEST_CASE("Parser: rapid consecutive resets still decode") {
    azaraC::Parser parser;
    azaraC::Message msg;

    const std::string partial = "$QZQSM,58,9AAF";
    for (int r = 0; r < 10; ++r) {
        for (char c : partial) {
            parser.feed(static_cast<uint8_t>(c), msg, 0);
        }
        parser.reset();
    }

    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);
    std::string nmea = makeNmeaQzqsm(58, bits);

    bool output = false;
    for (size_t i = 0; i < nmea.length(); ++i) {
        if (parser.feed(nmea[i], msg, 0)) {
            output = true;
            break;
        }
    }
    CHECK(output);
    CHECK(msg.valid);
}

TEST_CASE("Parser: reset clears NMEA framer state") {
    const std::string nmea = makeEewNmea58();
    const size_t cut = nmea.size() * 2 / 3;   // '$' と prefix、payload の途中まで

    azaraC::Parser parser;
    azaraC::Message msg;
    for (size_t i = 0; i < cut; ++i) {
        parser.feed(static_cast<uint8_t>(nmea[i]), msg, 0);
    }
    parser.reset();

    // '$' を除いた残りを流す。framer が reset されていれば WAIT のままで出力しない。
    bool output = false;
    for (size_t i = cut; i < nmea.size(); ++i) {
        if (parser.feed(static_cast<uint8_t>(nmea[i]), msg, 0)) {
            output = true;
            break;
        }
    }
    CHECK_FALSE(output);

    // 陽性対照: 完全な文は 1 回で復号できる。
    azaraC::Parser fresh;
    azaraC::Message fresh_msg;
    bool decoded = false;
    for (char c : nmea) {
        if (fresh.feed(static_cast<uint8_t>(c), fresh_msg, 0)) {
            decoded = true;
            break;
        }
    }
    CHECK(decoded);
    CHECK(fresh_msg.valid);
}

TEST_CASE("Parser: reset clears UBX framer state") {
    const std::vector<uint8_t> pkt = makeEewUbx193();
    const size_t cut = 12;   // sync + header + payload の途中まで

    azaraC::Parser parser;
    azaraC::Message msg;
    for (size_t i = 0; i < cut; ++i) {
        parser.feed(pkt[i], msg, 0);
    }
    parser.reset();

    bool output = false;
    for (size_t i = cut; i < pkt.size(); ++i) {
        if (parser.feed(pkt[i], msg, 0)) {
            output = true;
            break;
        }
    }
    CHECK_FALSE(output);

    // 陽性対照: 完全な packet は 1 回で復号できる。
    azaraC::Parser fresh;
    azaraC::Message fresh_msg;
    bool decoded = false;
    for (uint8_t b : pkt) {
        if (fresh.feed(b, fresh_msg, 0)) {
            decoded = true;
            break;
        }
    }
    CHECK(decoded);
    CHECK(fresh_msg.valid);
}

TEST_CASE("Parser: mode switch NMEA to UBX after partial frame") {
    azaraC::Parser parser;
    azaraC::Message msg;

    std::string nmea_partial = "$QZQSM,58,9AAF";
    uint8_t nav_bits[32] = {};
    setBits(nav_bits, 0, 8, 0x53);
    setBits(nav_bits, 8, 6, 43);
    setBits(nav_bits, 17, 4, 1);
    setBits(nav_bits, 214, 6, 1);
    uint32_t crc = crc24qRef(nav_bits, 226);
    setBits(nav_bits, 226, 24, crc);
    auto ubx = makeUbxSfrbx(193, nav_bits);

    for (char c : nmea_partial) {
        parser.feed((uint8_t)c, msg, 0);
    }

    bool ubx_found = false;
    for (auto b : ubx) {
        if (parser.feed(b, msg, 0)) {
            ubx_found = true;
            break;
        }
    }
    CHECK(ubx_found);
    CHECK(msg.valid);
    CHECK(msg.payload_type == azaraC::MsgPayloadType::Mt43);
}

TEST_CASE("Parser: stale NMEA partial data doesn't leak") {
    azaraC::Parser parser;
    azaraC::Message msg;

    std::string stale_prefix = "$GPGGA,1234";
    for (char c : stale_prefix) {
        parser.feed((uint8_t)c, msg, 0);
    }

    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 214, 6, 1);
    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);
    std::string nmea = makeNmeaQzqsm(58, bits);

    bool output = false;
    for (size_t i = 0; i < nmea.length(); ++i) {
        if (parser.feed(nmea[i], msg, 0)) {
            output = true;
            break;
        }
    }
    CHECK(output);
    CHECK(msg.valid);
    const azaraC::Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    CHECK(mt43->disaster_category == 1);
}

// 手順③ の照合対象は MT～VN（bit 8..219 = 212 bit。
// 付属フローチャートも「MT～Vnの212bit」と明記）。
// プリアンブル（bit 0..7）は A(0x53)→B(0x9A)→C(0xC6)、Reserved（bit 220..225）は 16 値で巡回するため、どちらも含めず 1 情報 1 通知に固定する。
#if AZARAC_ENABLE_DEDUP
TEST_CASE("Parser: プリアンブル/Reserved が違っても同一 MT～VN は 1 回だけ通知される") {
    Parser parser;
    Message msg;

    // minute: MT～VN 内の唯一の内容マーカー（bit 35..40）。preamble/reserved は MT～VN 外で identity を変えない。
    auto feedFrame = [&](uint8_t preamble, uint8_t minute, uint8_t reserved) -> int {
        uint8_t bits[32] = {};
        setBits(bits, 0, 8, preamble);
        setBits(bits, 8, 6, 43);
        setBits(bits, 14, 3, 1);      // report_classification
        setBits(bits, 17, 4, 1);      // disaster_category = 1 (EEW)
        setBits(bits, 35, 6, minute); // report_time minute
        setBits(bits, 214, 6, 1);     // version (Vn = bit 214..219)
        setBits(bits, 220, 6, reserved);
        setBits(bits, 226, 24, crc24qRef(bits, 226));
        const std::string nmea = makeNmeaQzqsm(58, bits);
        int emitted = 0;
        for (size_t i = 0; i < nmea.size(); ++i) {
            if (parser.feed(static_cast<uint8_t>(nmea[i]), msg, 0)) ++emitted;
        }
        return emitted;
    };

    CHECK(feedFrame(0x53, 0, 0) == 1);   // 新規情報
    CHECK(feedFrame(0x9A, 0, 0) == 0);   // プリアンブルだけ違う → 重複
    CHECK(feedFrame(0xC6, 0, 0) == 0);   // 同様
    CHECK(feedFrame(0x53, 0, 5) == 0);   // Reserved(220..225) だけ違う → 重複
    CHECK(feedFrame(0x53, 0, 15) == 0);  // 同様（218 bit 鍵なら別情報になる）
    CHECK(feedFrame(0x53, 1, 0) == 1);   // MT～VN が変われば別情報
}
#endif // AZARAC_ENABLE_DEDUP
#endif // AZARAC_ENABLE_EEW

#if (AZARAC_ENABLE_DCX_CAMF)
// QZS 事務局回答: 照合範囲「MT および CAMF〜EM」に SDMT（bit 14）・SDM（bit 15..23）を含めず、SD だけが違う同一内容は 1 回だけ通知する。
#if AZARAC_ENABLE_DEDUP
TEST_CASE("Parser: MT44 は SDMT/SDM が違っても同一内容を 1 回だけ通知する") {
    Parser parser;
    Message msg;

    // MT=44 の L-Alert（A2=Japan, A3=FMMC）。SDMT/SDM と A8 以外は固定。
    auto feed = [&](uint8_t sdmt, uint16_t sdm, uint8_t a8) -> int {
        uint8_t bits[32] = {};
        setBits(bits, 0, 8, 0x53);
        setBits(bits, 8, 6, 44);
        setBits(bits, 14, 1, sdmt);
        setBits(bits, 15, 9, sdm);
        setBits(bits, 24, 2, 1);       // A1=Alert
        setBits(bits, 26, 9, 111);     // A2=Japan
        setBits(bits, 35, 5, 1);       // A3=FMMC (L-Alert)
        setBits(bits, 40, 7, 1);       // A4=Rainfall（NullMessage 判定を避ける）
        setBits(bits, 64, 2, a8);      // A8=Hazard Duration
        setBits(bits, 226, 24, crc24qRef(bits, 226));
        const std::string nmea = makeNmeaQzqsm(58, bits);
        int emitted = 0;
        for (size_t i = 0; i < nmea.size(); ++i) {
            if (parser.feed(static_cast<uint8_t>(nmea[i]), msg, 0)) ++emitted;
        }
        return emitted;
    };

    CHECK(feed(0, 0x000, 1) == 1);   // 新規情報
    CHECK(feed(1, 0x1FF, 1) == 0);   // SD だけ違う → 重複（Step 1 前は 1 になる）
    CHECK(feed(0, 0x1FF, 2) == 1);   // A8 が違う → 別情報
}
#endif // AZARAC_ENABLE_DEDUP
#endif // AZARAC_ENABLE_DCX_CAMF

#if (AZARAC_ENABLE_EEW)
TEST_CASE("Parser: bulk feed returns exact consumed byte count (i + 1)") {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);
    setBits(bits, 17, 4, 1);
    setBits(bits, 21, 4, 6);
    setBits(bits, 25, 5, 15);
    setBits(bits, 30, 5, 12);
    setBits(bits, 35, 6, 0);
    setBits(bits, 214, 6, 1);
    setBits(bits, 226, 24, crc24qRef(bits, 226));

    auto pkt = makeUbxSfrbx(2, bits);
    const size_t expected_consumed = pkt.size();
    pkt.push_back(0x00);
    pkt.push_back(0x00);

    Parser parser;
    Message out{};
    size_t consumed = parser.feedUntilMessage(pkt.data(), pkt.size(), out, 1718452800u);
    CHECK(consumed == expected_consumed);
    CHECK(out.valid);
}
#endif
