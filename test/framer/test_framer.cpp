// UBX/NMEA とカスタムフレーマーの統合テスト

#define ARDUINO 0
#include <azaraC.h>
#include "../test_helpers.h"
#include "doctest.h"
#include <cstring>

using namespace azaraC;

namespace custom_framer_example {
class SerialStub : public Print {
public:
    void begin(unsigned long) {}
    explicit operator bool() const { return true; }
    int available() const { return 0; }
    int read() const { return -1; }
};

SerialStub Serial;
uint32_t millis() { return 0; }
void delay(uint32_t) {}

#include "../../examples/custom_framer/custom_framer.ino"
}

TEST_CASE("Custom framer discards overlong lines and recovers") {
    custom_framer_example::AzcLineFramer framer;
    Frame out{};
    const std::string valid = "AZC,184,53" + std::string(62, '0');
    const std::string overlong = valid + '\0' + std::string(80, 'x');
    for (uint8_t byte : overlong) CHECK_FALSE(framer.feed(byte, out));

    SUBCASE("newline discards the overlong line") {
        CHECK_FALSE(framer.feed('\n', out));
    }
    SUBCASE("reset discards the partial overlong line") {
        framer.reset();
    }

    for (uint8_t byte : valid) CHECK_FALSE(framer.feed(byte, out));
    CHECK_FALSE(framer.feed('\r', out));
    REQUIRE(framer.feed('\n', out));
    CHECK(out.svid == 184);
    CHECK(out.bits[0] == 0x53);
}

// UBX テスト

TEST_CASE("UBX Framer: basic decode with multiple svIds") {
    // svId → PRN 対応: 2→184, 3→185, 7→189
    struct SvidCase { uint8_t svid; uint8_t expected_prn; uint8_t bits0; };
    SvidCase cases[] = {
        {2, 184, 0x53},  // svId=2 -> PRN184 (QZS-2 L1S)
        {3, 185, 0x9A},  // svId=3 -> PRN185 (QZS-4 L1S)
        {7, 189, 0x53},  // svId=7 -> PRN189 (QZS-3 L1S)
    };
    for (auto& tc : cases) {
        uint8_t bits[32] = {tc.bits0, 0xAB};
        auto pkt = makeUbxSfrbx(tc.svid, bits);

        UbxFramer framer;
        Frame out;
        bool found = false;
        for (auto b : pkt) {
            if (framer.feed(b, out)) { found = true; break; }
        }

        INFO("svId=", (int)tc.svid);
        REQUIRE(found);
        CHECK(out.svid == tc.expected_prn);
        CHECK(out.bits[0] == tc.bits0);
    }
}

TEST_CASE("UBX Checksum Error: corrupted payload and checksum") {
    // 方法 1: ヘッダ／ペイロードの 1 バイトを壊す
    {
        uint8_t bits[32] = {0};
        auto pkt = makeUbxSfrbx(2, bits);
        pkt[10] ^= 0xFF;

        UbxFramer framer;
        Frame out;
        bool found = false;
        for (auto b : pkt) {
            if (framer.feed(b, out)) found = true;
        }
        CHECK_FALSE(found);
    }
    // 方法 2: チェックサム最終バイトを壊す
    {
        uint8_t bits[32] = {0x53, 0xAB};
        auto pkt = makeUbxSfrbx(2, bits);
        pkt[pkt.size() - 1] ^= 0xFF;

        UbxFramer framer;
        Frame out;
        bool found = false;
        for (auto b : pkt) {
            if (framer.feed(b, out)) found = true;
        }
        CHECK_FALSE(found);
    }
}

TEST_CASE("UBX Garbage Recovery: multiple svIds after garbage") {
    struct SvidCase { uint8_t svid; uint8_t expected_prn; };
    SvidCase cases[] = {
        {2, 184},  // svId=2 -> PRN184
        {3, 185},  // svId=3 -> PRN185
        {4, 186},  // svId=4 -> PRN186
    };
    for (auto& tc : cases) {
        uint8_t bits[32] = {0x9A};
        auto pkt = makeUbxSfrbx(tc.svid, bits);

        UbxFramer framer;
        Frame out;
        // ゴミを入力
        for (int i = 0; i < 100; ++i) framer.feed(0xAA, out);

        // 妥当な電文を入力
        bool found = false;
        for (auto b : pkt) {
            if (framer.feed(b, out)) { found = true; break; }
        }
        INFO("svId=", (int)tc.svid);
        REQUIRE(found);
        CHECK(out.svid == tc.expected_prn);
    }
}

TEST_CASE("UBX: SFRBX round-trip with NMEA") {
    // svId=7 (u-blox) -> PRN189 (QZS-3 L1S)
    uint8_t nav_bits[32] = {};
    nav_bits[0] = 0x53;
    nav_bits[1] = 0x2F;

    auto pkt = makeUbxSfrbx(7, nav_bits);

    UbxFramer framer;
    Frame ubx_frame;
    bool found = false;
    for (auto b : pkt) {
        if (framer.feed(b, ubx_frame)) { found = true; break; }
    }
    REQUIRE(found);
    CHECK(ubx_frame.svid == 189);  // svId=7 -> PRN189
}

TEST_CASE("UBX: SFRBX with different svid") {
    // svId=4 (u-blox) -> PRN186 (QZS-1R L1S)
    uint8_t nav_bits[32] = {0x9A, 0xCD};
    auto pkt = makeUbxSfrbx(4, nav_bits);

    UbxFramer framer;
    Frame ubx_frame;
    bool found = false;
    for (auto b : pkt) {
        if (framer.feed(b, ubx_frame)) { found = true; break; }
    }
    REQUIRE(found);
    CHECK(ubx_frame.svid == 186);  // svId=4 -> PRN186
}

// NMEA テスト

TEST_CASE("NMEA Framer Basic") {
    // $QZQSM svid=56 -> PRN184 (QZS-2 L1S)
    uint8_t bits[32];
    for(int i=0; i<32; ++i) bits[i] = i;
    auto pkt = makeNmeaQzqsm(56, bits);

    NmeaFramer framer;
    Frame out;
    bool found = false;
    for (char c : pkt) {
        if (framer.feed((uint8_t)c, out)) { found = true; break; }
    }
    REQUIRE(found);
    CHECK(out.svid == 184);  // NMEA 56 + 128 = PRN184
    CHECK(out.bits[1] == 1);
}

TEST_CASE("NMEA: invalid checksum is rejected") {
    enum class Kind { LastDigit, Zero, FF };
    struct Case { Kind kind; const char* name; };
    const Case cases[] = {
        {Kind::LastDigit, "last digit corrupted"},
        {Kind::Zero,      "*00"},
        {Kind::FF,        "*FF"},
    };
    for (const Case& c : cases) {
        INFO(c.name);
        uint8_t bits[32] = {};
        auto pkt = makeNmeaQzqsm(56, bits);
        switch (c.kind) {
            case Kind::LastDigit: pkt[pkt.size() - 3] = '0'; break;
            case Kind::Zero:      pkt[pkt.size() - 4] = '0'; pkt[pkt.size() - 3] = '0'; break;
            case Kind::FF:        pkt[pkt.size() - 4] = 'F'; pkt[pkt.size() - 3] = 'F'; break;
        }

        NmeaFramer framer;
        Frame out;
        bool found = false;
        for (char ch : pkt) {
            if (framer.feed((uint8_t)ch, out)) { found = true; break; }
        }
        CHECK_FALSE(found);
    }
}

TEST_CASE("NMEA: control characters inside a sentence are rejected and the next sentence survives") {
    // チェックサムは制御文字も含めて合わせる: 落とす理由をチェックサム不一致にしない。
    const std::string valid = makeNmeaQzqsmHex(63);
    const std::string body = valid.substr(1, valid.find('*') - 1);
    const std::string tails[] = {std::string("\0", 1), std::string("\0ZZ", 3), std::string("\0,garbage", 9),
                                 std::string("\x01", 1), std::string("\x1f", 1)};
    for (const auto& tail : tails) {
        CAPTURE(tail.size());
        const std::string s = body + tail;
        uint8_t x = 0;
        for (char c : s) x ^= static_cast<uint8_t>(c);
        char cs[8];
        snprintf(cs, sizeof(cs), "*%02X\r\n", static_cast<unsigned>(x));
        NmeaFramer framer;
        Frame out;
        int accepted = 0;
        for (char c : "$" + s + cs) accepted += framer.feed(static_cast<uint8_t>(c), out);
        CHECK(accepted == 0);
        for (char c : valid) accepted += framer.feed(static_cast<uint8_t>(c), out);
        CHECK(accepted == 1);
    }
}

TEST_CASE("NMEA: garbage and partial frames recover") {
    const std::string crlf = std::string(1, static_cast<char>(13)) + static_cast<char>(10);
    std::string bursts;
    for (int i = 0; i < 10; ++i) {
        bursts += "N$GPGARBAGE,123,456,789*00" + crlf + "$XXFOO,bar,baz" + crlf;
    }

    struct Case {
        const char* name;
        std::string prelude;
        uint8_t svid;
        uint8_t bits0;
        uint8_t bits1;
    };
    const Case cases[] = {
        {"partial frame",     "$QZQSM,55,9AAF", 55, 0x53, 0xAD},
        {"partial then junk", "$QZQSM,1" + std::string(50, '?'), 57, 0x12, 0x34},
        {"oversize",          "$" + std::string(300, 'A'), 61, 0x55, 0x00},
        {"between garbage",   std::string("garbage_line_1") + crlf + "garbage_line_2" + crlf, 56, 0x53, 0x00},
        {"repeated bursts",   bursts, 55, 0x53, 0x00},
        {"invalid lines",     std::string("$XXXXX,123*00") + crlf + "$YYYYY,456*FF" + crlf, 56, 0x53, 0x00},
    };
    for (const Case& c : cases) {
        INFO(c.name);
        NmeaFramer framer;
        Frame out;
        for (char ch : c.prelude) framer.feed((uint8_t)ch, out);

        uint8_t bits[32] = {c.bits0, c.bits1};
        const std::string valid = makeNmeaQzqsm(c.svid, bits);
        bool found = false;
        for (char ch : valid) {
            if (framer.feed((uint8_t)ch, out)) { found = true; break; }
        }
        REQUIRE(found);
        CHECK(out.svid == static_cast<uint8_t>(c.svid + 128));
    }
}

// NMEA ペイロード長検証: NmeaFramer のみ（Decoder を経由しない）

TEST_CASE("NMEA: payload length must be 63 or 64 hex chars") {
    // 65 hex は _buf[82] に収まる（overrun は 73 hex 以上）ため、このテストは長さ検証のみ。
    // overrun 時の reset() は、その長さが必ず 63/64 検証で拒否されるため等価変異（監査時に reset() 削除でも全テストが緑のままだったことを確認済み）。
    struct Case { int hex_chars; bool accept; };
    const Case cases[] = {
        {62, false}, {63, true}, {64, true}, {65, false},
    };
    for (const Case& c : cases) {
        INFO("hex_chars=", c.hex_chars);
        Frame out{};
        auto nmea = makeNmeaQzqsmHex(c.hex_chars);
        const bool ok = feedNmeaRaw(nmea.c_str(), out);
        CHECK(ok == c.accept);
        if (c.accept) CHECK(out.svid == 183);  // NMEA 55 + 128 = PRN183
    }
}

// Satellite ID は「PRN を表す 8bit の下位 6bit」(DCR-017 §4.3.1 / DCX-004 §4.4.1) なので Frame::svid は常に PRN (id | 0x80)。
// 53/54 も実データに現れるためケースに含める。
TEST_CASE("NMEA: Satellite ID は生 ID から PRN に正規化される") {
    struct Case { uint8_t id; uint8_t expected_prn; };
    const Case cases[] = {
        {53, 181},   // QZS-1R 系 (DCX 実データに 5 通)
        {54, 182},   // (DCX 実データに 56 通)
        {55, 183},
        {56, 184},
        {57, 185},
        {58, 186},
        {61, 189},
        {63, 191},   // 6bit の上限
    };
    for (const auto& c : cases) {
        uint8_t bits[32] = {0};
        auto pkt = makeNmeaQzqsm(c.id, bits);
        NmeaFramer framer;
        Frame out{};
        bool found = false;
        for (char ch : pkt) {
            if (framer.feed(static_cast<uint8_t>(ch), out)) { found = true; break; }
        }
        INFO("input id=", (int)c.id);
        REQUIRE(found);
        CHECK(out.svid == c.expected_prn);
    }
}

// 仕様の Satellite ID は PRN 下位 6bit の2桁10進（DCR-017 Table 4.3.1-1）。azarashi も長さ 2 を要求する。
// 1桁/3桁/6bit を超える2桁を通すと `| 0x80` の結果が PRN 契約（181-191）の外に出る（64 → 192, 100 → 228）。
TEST_CASE("NMEA: Satellite ID は 2 桁かつ 6bit に限る") {
    auto sentence = [](const char* id_field) {
        std::string s = std::string("$QZQSM,") + id_field + ",";
        for (int i = 0; i < 31; ++i) {
            char hex[3];
            snprintf(hex, sizeof(hex), "%02X", 0);
            s += hex;
        }
        s += '0';
        uint8_t xsum = 0;
        for (size_t i = 1; i < s.size(); ++i) xsum ^= static_cast<uint8_t>(s[i]);
        char tail[8];
        snprintf(tail, sizeof(tail), "*%02X\r\n", xsum);
        return s + tail;
    };

    struct Case { const char* id_field; bool accepted; uint8_t expected_prn; };
    const Case cases[] = {
        {"5",   false, 0},     // 1 桁
        {"55",  true,  183},   // 2 桁（仕様どおり）
        {"63",  true,  191},   // 6bit の上限
        {"64",  false, 0},     // 6bit 外 → 192
        {"99",  false, 0},     // 6bit 外 → 227
        {"100", false, 0},     // 3 桁 → 228 になり PRN 契約外
    };
    for (const auto& c : cases) {
        NmeaFramer framer;
        Frame out{};
        bool found = false;
        const std::string pkt = sentence(c.id_field);
        for (char ch : pkt) {
            if (framer.feed(static_cast<uint8_t>(ch), out)) { found = true; break; }
        }
        INFO("id field=", c.id_field);
        CHECK(found == c.accepted);
        if (c.accepted) CHECK(out.svid == c.expected_prn);
    }
}

// UBX SFRBX 境界値テスト

TEST_CASE("UBX: SFRBX length must be 40") {
    // length=8（ヘッダのみ、words なし）でチェックサムは整合させ、parse() に _len < 8 + numWords*4 で落とさせる（失敗理由を長さ不一致に限定する）。
    std::vector<uint8_t> pkt;
    pkt.push_back(0xB5); pkt.push_back(0x62); // SYNC
    pkt.push_back(0x02); pkt.push_back(0x13); // CLASS/ID (RXM-SFRBX)
    pkt.push_back(0x08); pkt.push_back(0x00); // length = 8 (should be 40)
    // SFRBX ヘッダ: gnssId=5(QZSS), svId=2, sigId=0, freqId=0, numWords=8, chn=0, ver=1, reserved=0
    pkt.push_back(5); pkt.push_back(2); pkt.push_back(0); pkt.push_back(0);
    pkt.push_back(8); pkt.push_back(0); pkt.push_back(1); pkt.push_back(0);
    // バイト [2..end) の UBX チェックサム
    uint8_t cka = 0, ckb = 0;
    for (size_t i = 2; i < pkt.size(); ++i) { cka += pkt[i]; ckb += cka; }
    pkt.push_back(cka);
    pkt.push_back(ckb);

    UbxFramer framer;
    Frame out;
    bool found = false;
    for (auto b : pkt) {
        if (framer.feed(b, out)) { found = true; break; }
    }
    CHECK_FALSE(found);
}

namespace {

// UBX-RXM-SFRBX パケットを組み立てる。SFRBX ヘッダのフィールドを直接指定し、長さとチェックサムを整合させたまま 1 フィールドだけ不正にできる。
std::vector<uint8_t> makeSfrbxRaw(uint8_t gnssId, uint8_t sigId, uint8_t numWords) {
    std::vector<uint8_t> pkt;
    pkt.push_back(0xB5); pkt.push_back(0x62);  // SYNC
    pkt.push_back(0x02); pkt.push_back(0x13);  // CLASS/ID (RXM-SFRBX)
    const uint16_t len = static_cast<uint16_t>(8 + numWords * 4);
    pkt.push_back(static_cast<uint8_t>(len & 0xFF));
    pkt.push_back(static_cast<uint8_t>(len >> 8));
    pkt.push_back(gnssId);    // SFRBX header[0]
    pkt.push_back(2);         // svId
    pkt.push_back(sigId);     // sigId
    pkt.push_back(0);         // freqId
    pkt.push_back(numWords);  // numWords
    pkt.push_back(0);         // chn
    pkt.push_back(1);         // version
    pkt.push_back(0);         // reserved
    for (uint8_t w = 0; w < numWords; ++w) {
        pkt.push_back(0); pkt.push_back(0); pkt.push_back(0); pkt.push_back(0);
    }
    uint8_t cka = 0, ckb = 0;
    for (size_t i = 2; i < pkt.size(); ++i) { cka += pkt[i]; ckb += cka; }
    pkt.push_back(cka);
    pkt.push_back(ckb);
    return pkt;
}

bool feedSfrbx(const std::vector<uint8_t>& pkt) {
    UbxFramer framer;
    Frame out;
    for (auto b : pkt) {
        if (framer.feed(b, out)) return true;
    }
    return false;
}

} // namespace

TEST_CASE("UBX: non-QZSS gnssId rejected (length and checksum valid)") {
    CHECK_FALSE(feedSfrbx(makeSfrbxRaw(/*gnssId=*/3, /*sigId=*/0, /*numWords=*/8)));
    // 対照: gnssId=5 なら同じ組み立てで受理される
    CHECK(feedSfrbx(makeSfrbxRaw(/*gnssId=*/5, /*sigId=*/0, /*numWords=*/8)));
}

TEST_CASE("UBX: sigId outside {0,1} rejected") {
    CHECK_FALSE(feedSfrbx(makeSfrbxRaw(/*gnssId=*/5, /*sigId=*/2, /*numWords=*/8)));
    CHECK(feedSfrbx(makeSfrbxRaw(/*gnssId=*/5, /*sigId=*/1, /*numWords=*/8)));
}

TEST_CASE("UBX: numWords outside {8,9} rejected even when length matches") {
    // length は 8 + numWords*4 で整合させ、numWords 検査だけで弾かれることを確認する。
    CHECK_FALSE(feedSfrbx(makeSfrbxRaw(/*gnssId=*/5, /*sigId=*/0, /*numWords=*/1)));
    CHECK_FALSE(feedSfrbx(makeSfrbxRaw(/*gnssId=*/5, /*sigId=*/0, /*numWords=*/10)));
    // 対照: 8 words（仕様どおり）と 9 words（u-blox の実データ。余剰 word は無視）を受理する
    CHECK(feedSfrbx(makeSfrbxRaw(/*gnssId=*/5, /*sigId=*/0, /*numWords=*/8)));
    CHECK(feedSfrbx(makeSfrbxRaw(/*gnssId=*/5, /*sigId=*/0, /*numWords=*/9)));
}

TEST_CASE("UBX: Two consecutive frames decoded") {
    uint8_t bits1[32] = {0x53};
    uint8_t bits2[32] = {0x9A};
    auto pkt1 = makeUbxSfrbx(2, bits1);
    auto pkt2 = makeUbxSfrbx(3, bits2);

    std::vector<uint8_t> combined;
    combined.insert(combined.end(), pkt1.begin(), pkt1.end());
    combined.insert(combined.end(), pkt2.begin(), pkt2.end());

    UbxFramer framer;
    Frame out;
    int found_count = 0;
    for (auto b : combined) {
        if (framer.feed(b, out)) found_count++;
    }
    CHECK(found_count == 2);
}

// NMEA 部分フレーム復帰テスト

// NMEA: SVID フィールドの非数字と、3 桁で 255 を超える値は拒否される。
// パースはチェックサム検証の後に走るので、文は正しいチェックサム付きで組み立てる。
namespace {
std::string nmeaWithChecksum(const std::string& body) {
    std::string s = "$" + body;
    uint8_t x = 0;
    for (size_t i = 1; i < s.size(); ++i) x ^= static_cast<uint8_t>(s[i]);
    char tail[6];
    snprintf(tail, sizeof(tail), "*%02X\r\n", x);
    return s + tail;
}
} // namespace

TEST_CASE("NMEA: SVID の非数字と 255 超は拒否される") {
    const std::string payload(63, '0');
    Frame out;

    // 非数字（パースの else 分岐）
    CHECK_FALSE(feedNmeaRaw(nmeaWithChecksum("QZQSM,1a," + payload).c_str(), out));
    // 3 桁は 255 を超えるので引数として弾く
    CHECK_FALSE(feedNmeaRaw(nmeaWithChecksum("QZQSM,256," + payload).c_str(), out));
    // 対照: 同じ組み立てで 2 桁の SVID は受理される
    CHECK(feedNmeaRaw(nmeaWithChecksum("QZQSM,55," + payload).c_str(), out));
    CHECK(out.svid == 183);
}

// ペイロードの 16 進は大文字しか来ない前提にしない。小文字も同じ値として復号すること。
TEST_CASE("NMEA: 小文字の 16 進も大文字と同じに解釈される") {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 17, 4, 5);       // 津波
    setBits(bits, 214, 6, 1);
    setBits(bits, 226, 24, crc24qRef(bits, 226));

    std::string body = "QZQSM,55,";
    for (int i = 0; i < 31; ++i) {
        char h[3];
        snprintf(h, sizeof(h), "%02x", bits[i]);
        body += h;
    }
    char last[2];
    snprintf(last, sizeof(last), "%x", (bits[31] >> 4) & 0xF);
    body += last;

    Frame lower;
    REQUIRE(feedNmeaRaw(nmeaWithChecksum(body).c_str(), lower));
    Frame upper;
    REQUIRE(feedNmeaRaw(makeNmeaQzqsm(55, bits).c_str(), upper));

    CHECK(memcmp(lower.bits, upper.bits, sizeof(lower.bits)) == 0);
    CHECK(lower.svid == upper.svid);
    CHECK(upper.svid == 183);
}

TEST_CASE("UBX: SYNC2 resync on stray 0xB5") {
    uint8_t bits[32] = {0x53};
    auto pkt = makeUbxSfrbx(2, bits);
    UbxFramer framer;
    Frame out;
    framer.feed(0xB5, out);  // stray sync byte
    int found = 0;
    for (auto b : pkt) {
        if (framer.feed(b, out)) found++;
    }
    CHECK(found == 1);
    CHECK(out.svid == 184);
}

TEST_CASE("UBX: resync on 0xB5 at every failure point (bad len, CK_A, CK_B, class/id, parse)") {
    uint8_t valid_bits[32] = {};
    valid_bits[0] = 0x53;
    valid_bits[1] = 0xAB;
    auto valid_pkt = makeUbxSfrbx(2, valid_bits);
    std::vector<uint8_t> tail(valid_pkt.begin() + 1, valid_pkt.end());

    auto feedAndExpectOne = [&](const std::vector<uint8_t>& prefix) {
        UbxFramer framer;
        Frame out{};
        int found = 0;
        for (auto b : prefix) {
            if (framer.feed(b, out)) found++;
        }
        CHECK(found == 0);
        for (auto b : tail) {
            if (framer.feed(b, out)) found++;
        }
        CHECK(found == 1);
        CHECK(out.bits[0] == 0x53);
        CHECK(out.bits[1] == 0xAB);
    };

    // 1. 不正な長さ (_len > sizeof(_buf)) で上位バイトが 0xB5
    feedAndExpectOne({0xB5, 0x62, 0x02, 0x13, 0x00, 0xB5});

    // 2. CK_A 不一致バイトが 0xB5
    {
        auto bad_cka = makeUbxSfrbx(2, valid_bits);
        bad_cka.pop_back();
        if (bad_cka.back() == 0xB5) {
            valid_bits[2] ^= 0x01;
            bad_cka = makeUbxSfrbx(2, valid_bits);
            bad_cka.pop_back();
        }
        bad_cka.back() = 0xB5;
        feedAndExpectOne(bad_cka);
    }

    // 3. CK_B 不一致バイトが 0xB5
    {
        auto bad_ckb = makeUbxSfrbx(2, valid_bits);
        if (bad_ckb.back() == 0xB5) {
            bad_ckb[6] ^= 0x01;
            uint8_t cka = 0;
            for (size_t i = 2; i < bad_ckb.size() - 2; ++i) cka += bad_ckb[i];
            bad_ckb[bad_ckb.size() - 2] = cka;
        }
        bad_ckb.back() = 0xB5;
        feedAndExpectOne(bad_ckb);
    }

    // 4. 非 RXM-SFRBX (class=0x01, id=0x07) で正規 CK_B が 0xB5
    {
        std::vector<uint8_t> other;
        for (uint16_t v = 0; v < 256; ++v) {
            std::vector<uint8_t> cand = {0xB5, 0x62, 0x01, 0x07, 0x01, 0x00, static_cast<uint8_t>(v)};
            uint8_t cka = 0, ckb = 0;
            for (size_t i = 2; i < cand.size(); ++i) { cka += cand[i]; ckb += cka; }
            if (ckb == 0xB5) {
                cand.push_back(cka);
                cand.push_back(ckb);
                other = cand;
                break;
            }
        }
        REQUIRE(!other.empty());
        feedAndExpectOne(other);
    }

    // 5. RXM-SFRBX だが parse() で拒否されるフレーム (len=4 < 8) で正規 CK_B が 0xB5
    {
        std::vector<uint8_t> bad_parse;
        for (uint16_t v = 0; v < 256; ++v) {
            std::vector<uint8_t> cand = {0xB5, 0x62, 0x02, 0x13, 0x04, 0x00, static_cast<uint8_t>(v), 0, 0, 0};
            uint8_t cka = 0, ckb = 0;
            for (size_t i = 2; i < cand.size(); ++i) { cka += cand[i]; ckb += cka; }
            if (ckb == 0xB5) {
                cand.push_back(cka);
                cand.push_back(ckb);
                bad_parse = cand;
                break;
            }
        }
        REQUIRE(!bad_parse.empty());
        feedAndExpectOne(bad_parse);
    }

    // _len == 0 は拒否される
    {
        UbxFramer framer;
        Frame out{};
        const uint8_t zero_len[] = {0xB5, 0x62, 0x02, 0x13, 0x00, 0x00, 0x15, 0x3D};
        for (auto b : zero_len) CHECK_FALSE(framer.feed(b, out));
    }
}

TEST_CASE("NMEA: lowercase hex payload, SVID=255, and 63/65 hex length boundaries") {
    auto buildRawNmea = [](const std::string& body) {
        uint8_t xsum = 0;
        for (char c : body) xsum ^= static_cast<uint8_t>(c);
        char tail[8];
        snprintf(tail, sizeof(tail), "*%02X\r\n", xsum);
        return "$" + body + tail;
    };

    // 小文字 a-f を含む 63 文字ペイロード + SVID=63 (上限ちょうど -> PRN 191)
    {
        std::string hex63 = "abcdef0123456789abcdef0123456789abcdef0123456789abcdef01234567f";
        REQUIRE(hex63.size() == 63);
        std::string sentence = buildRawNmea("QZQSM,63," + hex63);
        NmeaFramer framer;
        Frame out{};
        bool got = false;
        for (char c : sentence) {
            if (framer.feed(static_cast<uint8_t>(c), out)) got = true;
        }
        REQUIRE(got);
        CHECK(out.svid == (63u | 0x80u));
        CHECK(out.bits[0] == 0xAB);
        CHECK(out.bits[1] == 0xCD);
        CHECK(out.bits[2] == 0xEF);
        CHECK(out.bits[31] == 0xC0);
    }

    // SVID=64 (上限超過) は拒否される
    {
        std::string hex63(63, 'a');
        std::string sentence = buildRawNmea("QZQSM,64," + hex63);
        NmeaFramer framer;
        Frame out{};
        bool got = false;
        for (char c : sentence) {
            if (framer.feed(static_cast<uint8_t>(c), out)) got = true;
        }
        CHECK_FALSE(got);
    }

    // 65 文字 (64 超過) は拒否される
    {
        std::string hex65(65, 'a');
        std::string sentence = buildRawNmea("QZQSM,55," + hex65);
        NmeaFramer framer;
        Frame out{};
        bool got = false;
        for (char c : sentence) {
            if (framer.feed(static_cast<uint8_t>(c), out)) got = true;
        }
        CHECK_FALSE(got);
    }
}

#if (AZARAC_ENABLE_MARINE)
TEST_CASE("UBX: SFRBX sv56 pattern1 - Marine (round-trip with NMEA)") {
    // azarashi ublox_sv56_p1: svid=2, Marine, Regular, 8 regions
    std::vector<uint8_t> ubx_data = {
        0xB5, 0x62, 0x02, 0x13, 0x2C, 0x00,
        0x05, 0x02, 0x01, 0x00, 0x09, 0x40, 0x02, 0x00,
        0xC5, 0xF1, 0xAD, 0x9A, 0x04, 0x05, 0x80, 0x11,
        0x54, 0x8D, 0xA0, 0x60, 0x3F, 0x82, 0xD2, 0x11,
        0x0F, 0xAA, 0x7D, 0x50, 0x28, 0x0C, 0x43, 0xC9,
        0x10, 0x00, 0x50, 0x7D, 0x31, 0x79, 0xF0, 0x28,
        0x73, 0x18, 0x10, 0xB2, 0x62, 0x2F
    };

    SUBCASE("Parser receives the marine warning after 36 of 48 GPS payload bytes") {
        std::vector<uint8_t> gps = {0xB5, 0x62, 2, 0x13, 48, 0, 0, 3, 0, 0, 10, 0, 2, 0};
        gps.resize(6 + 36);
        Parser parser;
        Message warning{};
        for (auto b : gps) CHECK_FALSE(parser.feed(b, warning));
        for (size_t i = 0; i < ubx_data.size(); ++i) {
            REQUIRE(parser.feed(ubx_data[i], warning) == (i + 1 == ubx_data.size()));
        }
        REQUIRE(warning.valid);
        CHECK(warning.svid == 184);
        CHECK(warning.msg_type == 43);
        REQUIRE(warning.getMt43() != nullptr);
        CHECK(warning.getMt43()->disaster_category == 14);
    }

    UbxFramer framer;
    Frame frame{};
    bool found = false;
    for (auto b : ubx_data) {
        if (framer.feed(b, frame)) { found = true; break; }
    }
    REQUIRE(found);
    CHECK(frame.svid == 184);  // svId=2 -> PRN184

    std::string nmea = makeNmeaQzqsm(frame.svid, frame.bits);
    Message msg{};
    REQUIRE(decodeNmea(nmea.c_str(), msg));
    CHECK(msg.msg_type == 43);
    CHECK(msg.payload_type == MsgPayloadType::Mt43);

    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    CHECK(mt43->disaster_category == 14); // Marine
}
#endif // AZARAC_ENABLE_MARINE

TEST_CASE("UBX: Mixed gnssId stream preserves QZSS") {
    // GPS -> QZSS -> GLONASS -> QZSS の混在で非 QZSS を無視しつつ QZSS のみ取得
    auto makeGnss = [](uint8_t gnssId, uint8_t rawSvId, const uint8_t* nav_bits) {
        auto pkt = makeUbxSfrbx(rawSvId, nav_bits);
        pkt[6] = gnssId;
        uint8_t cka = 0, ckb = 0;
        for (size_t i = 2; i < pkt.size() - 2; ++i) {
            cka += pkt[i];
            ckb += cka;
        }
        pkt[pkt.size() - 2] = cka;
        pkt[pkt.size() - 1] = ckb;
        return pkt;
    };

    struct TestFrame { uint8_t gnssId; bool expect; uint8_t expected_svid; };
    const TestFrame frames[] = {
        {0, false, 0},    // GPS
        {2, false, 0},    // Galileo
        {5, true, 184},   // QZSS svId=2 -> PRN184
        {6, false, 0},    // GLONASS
        {7, false, 0},    // 未定義 ID
        {5, true, 185},   // QZSS svId=3 -> PRN185
    };

    UbxFramer framer;
    uint8_t bits1[32] = {0x53, 0x2F};
    uint8_t bits2[32] = {0x9A, 0x1E};

    for (const auto& f : frames) {
        const uint8_t* nav_bits = (f.gnssId == 5 && f.expected_svid == 185) ? bits2 : bits1;
        uint8_t svid = (f.expected_svid > 0) ? static_cast<uint8_t>(f.expected_svid - 182) : 2;
        auto pkt = makeGnss(f.gnssId, svid, nav_bits);

        Frame out{};
        bool found = false;
        for (auto b : pkt) {
            if (framer.feed(b, out)) { found = true; break; }
        }

        if (f.expect) {
            REQUIRE(found);
            CHECK(out.svid == f.expected_svid);
            CHECK(out.bits[0] == nav_bits[0]);
            CHECK(out.bits[1] == nav_bits[1]);
        } else {
            CHECK_FALSE(found);
        }
    }
}

TEST_CASE("UBX: 48-byte non-L1S packet containing 0xB5 0x62 does not break following QZSS L1S frame") {
    // 例: GPS L1 C/A RXM-SFRBX (10 ワード = 48 B) のペイロード内に 0xB5 0x62 を含む非対象 UBX パケット
    std::vector<uint8_t> stream;
    stream.push_back(0xB5);
    stream.push_back(0x62);
    stream.push_back(0x02); // class: RXM
    stream.push_back(0x13); // id: SFRBX
    stream.push_back(48);   // LEN_L = 48 (> 44 B)
    stream.push_back(0x00); // LEN_H

    std::vector<uint8_t> skip_payload(48, 0x00);
    skip_payload[0] = 0x00;  // gnssId = GPS
    skip_payload[4] = 10;    // numWords = 10
    // ペイロード途中に偽の UBX 同期ヘッダ (0xB5 0x62) と偽の大きな長さを埋め込む
    skip_payload[12] = 0xB5;
    skip_payload[13] = 0x62;
    skip_payload[14] = 0x02;
    skip_payload[15] = 0x13;
    skip_payload[16] = 0x28;
    skip_payload[17] = 0x00;
    stream.insert(stream.end(), skip_payload.begin(), skip_payload.end());

    uint8_t cka = 0, ckb = 0;
    for (size_t i = 2; i < stream.size(); ++i) {
        cka += stream[i];
        ckb += cka;
    }
    stream.push_back(cka);
    stream.push_back(ckb);

    // 直後に正規の QZSS L1S UBX-RXM-SFRBX フレームを連結する
    uint8_t nav_bits[32] = {};
    nav_bits[0] = 0x53;
    nav_bits[1] = 0xAC;
    auto l1s_pkt = makeUbxSfrbx(2, nav_bits); // svId=2 -> PRN 184
    stream.insert(stream.end(), l1s_pkt.begin(), l1s_pkt.end());

    UbxFramer framer;
    Frame out{};
    int found = 0;
    for (auto b : stream) {
        if (framer.feed(b, out)) {
            ++found;
        }
    }
    REQUIRE(found == 1);
    CHECK(out.svid == 184);
    CHECK(out.bits[0] == 0x53);
    CHECK(out.bits[1] == 0xAC);
}

namespace {
void setUbxChecksum(std::vector<uint8_t>& packet) {
    uint8_t a = 0, b = 0;
    for (size_t i = 2; i < packet.size() - 2; ++i) {
        a += packet[i];
        b += a;
    }
    packet[packet.size() - 2] = a;
    packet.back() = b;
}

std::vector<uint8_t> gpsSfrbx() {
    std::vector<uint8_t> packet = {0xB5, 0x62, 2, 0x13, 48, 0, 0, 3, 0, 0, 10, 0, 2, 0};
    packet.resize(6 + 48 + 2);
    setUbxChecksum(packet);
    return packet;
}
} // namespace

TEST_CASE("UBX: truncated GPS SFRBX preserves the immediately following L1S") {
    uint8_t bits[32] = {0x53, 0xAC, 0x12, 0x34, 0x56};
    bits[31] = 0xC0;
    for (uint8_t words : {8, 9}) {
        auto good = makeUbxSfrbx(2, bits);
        good[4] = 8 + 4 * words;
        good[10] = words;
        good.resize(6 + good[4] + 2);
        setUbxChecksum(good);
        for (size_t kept = 8; kept <= 48; ++kept) {
            CAPTURE(words);
            CAPTURE(kept);
            for (bool match_a : {false, true}) {
                CAPTURE(match_a);
                auto gps = gpsSfrbx();
                gps.resize(6 + kept);
                // 欠落後に外側の CK_A だけが偶然一致する場合も、次の CK_B で復旧する。
                auto mixed = gps;
                mixed.insert(mixed.end(), good.begin(), good.begin() + 48 - kept + 2);
                setUbxChecksum(mixed);
                gps[11] += good[48 - kept] - mixed[54] + (match_a ? 0 : 1);
                mixed[11] = gps[11];
                setUbxChecksum(mixed);
                if (match_a && mixed[55] == good[49 - kept]) {
                    ++gps[11];
                    --gps[12];
                }
                UbxFramer framer;
                Frame out{};
                for (auto b : gps) CHECK_FALSE(framer.feed(b, out));
                for (size_t i = 0; i < good.size(); ++i) {
                    CHECK(framer.feed(good[i], out) == (i + 1 == good.size()));
                }
                CHECK(out.svid == 184);
                CHECK(std::memcmp(out.bits, bits, sizeof(bits)) == 0);
            }
        }
    }
}

TEST_CASE("UBX: incomplete recovery prefixes do not consume the next L1S") {
    uint8_t bits[32] = {0x53, 0xAC};
    const auto good = makeUbxSfrbx(2, bits);
    for (size_t prefix = 1; prefix <= 10; ++prefix) {
        CAPTURE(prefix);
        auto gps = gpsSfrbx();
        // 偽の先頭候補の末尾が外側の CK_A に重なる。
        for (size_t i = 0; i < prefix; ++i) gps[55 - prefix + i] = good[i];
        setUbxChecksum(gps);
        // CK_A の偶然の一致だけはペイロードを 1 増やして避け、必ず CK_A で復旧に入る。
        if (gps[54] == good[prefix - 1]) ++gps[11];
        gps[54] = good[prefix - 1];
        gps.pop_back();
        UbxFramer framer;
        Frame out{};
        for (auto b : gps) CHECK_FALSE(framer.feed(b, out));
        for (size_t i = 0; i < good.size(); ++i) {
            CHECK(framer.feed(good[i], out) == (i + 1 == good.size()));
        }
        CHECK(out.svid == 184);
        CHECK(std::memcmp(out.bits, bits, sizeof(bits)) == 0);
    }
}

TEST_CASE("UBX: missing checksums before a non-target packet do not expose embedded L1S") {
    uint8_t bits[32] = {0x53, 0xAC};
    const auto good = makeUbxSfrbx(2, bits);
    auto gps = gpsSfrbx();
    gps.resize(6 + 48);
    std::vector<uint8_t> packet;
    SUBCASE("64-byte GPS with a complete L1S") {
        packet = gpsSfrbx();
        packet.resize(6 + 64 + 2);
        packet[4] = 64;
        packet[10] = 14;
        for (size_t i = 0; i < good.size(); ++i) packet[14 + i] = good[i];
    }
    SUBCASE("16-byte UBX with an L1S header") {
        packet = {0xB5, 0x62, 1, 3, 16, 0};
        packet.insert(packet.end(), good.begin(), good.begin() + 16);
        packet.resize(6 + 16 + 2);
    }
    SUBCASE("40-byte non-target SFRBX with an L1S header") {
        packet = good;
        SUBCASE("non-QZSS") { packet[6] = 0; }
        SUBCASE("non-L1S signal") { packet[8] = 2; }
        SUBCASE("false sync at the shortened boundary") {
            packet[6] = 0;
            packet[10] = 0;
        }
        SUBCASE("numWords exceeds LEN") {
            packet[6] = 0;
            packet[10] = 10;
        }
        for (size_t i = 0; i < 16; ++i) packet[14 + i] = good[i];
    }
    setUbxChecksum(packet);
    UbxFramer framer;
    Frame out{};
    for (auto b : gps) CHECK_FALSE(framer.feed(b, out));
    for (auto b : packet) CHECK_FALSE(framer.feed(b, out));
    for (size_t i = 0; i < good.size(); ++i) {
        CHECK(framer.feed(good[i], out) == (i + 1 == good.size()));
    }
    CHECK(out.svid == 184);
    CHECK(std::memcmp(out.bits, bits, sizeof(bits)) == 0);
}

TEST_CASE("UBX: valid skipped packets ignore embedded L1S prefixes and complete packets") {
    uint8_t bits[32] = {0x53, 0xAC};
    auto good = makeUbxSfrbx(2, bits);
    for (uint8_t len : {48, 64}) {
        for (size_t offset = 8; offset < len; ++offset) {
            CAPTURE(len);
            CAPTURE(offset);
            auto gps = gpsSfrbx();
            gps.resize(6 + len + 2);
            gps[4] = len;
            gps[10] = (len - 8) / 4;
            for (size_t i = 0; i < good.size() && offset + i < len; ++i) {
                gps[6 + offset + i] = good[i];
            }
            setUbxChecksum(gps);
            UbxFramer framer;
            Frame out{};
            for (auto b : gps) CHECK_FALSE(framer.feed(b, out));
            for (size_t i = 0; i < good.size(); ++i) {
                CHECK(framer.feed(good[i], out) == (i + 1 == good.size()));
            }
            CHECK(out.svid == 184);
            CHECK(std::memcmp(out.bits, bits, sizeof(bits)) == 0);
        }
    }
}

TEST_CASE("UBX: corrupted LEN_L on 40-byte RXM-SFRBX does not swallow following QZSS L1S frame") {
    uint8_t bad_bits[32] = {};
    bad_bits[0] = 0x53;
    bad_bits[1] = 0x11;

    uint8_t good_bits[32] = {};
    good_bits[0] = 0x9A;
    good_bits[1] = 0x22;
    auto good_pkt = makeUbxSfrbx(2, good_bits); // svId=2 -> PRN 184

    // 0x28 (40 B) -> 0x68 (104 B > kMaxSkipPayloadLen=64), 0x28 -> 0x38 (56 B, SKIP_PAYLOAD で numWords 不一致検出),
    // 0x28 -> 0x2C (44 B, PAYLOAD で numWords 不一致検出) の各 1-bit 反転ケースを検証する。
    const uint8_t corrupted_lens[] = {0x68, 0x38, 0x2C};
    for (uint8_t bad_len : corrupted_lens) {
        auto bad_pkt = makeUbxSfrbx(3, bad_bits);
        REQUIRE(bad_pkt[4] == 0x28);
        bad_pkt[4] = bad_len; // LEN_L の 1-bit 反転（ペイロード実長は 40 B のまま）

        std::vector<uint8_t> stream = bad_pkt;
        stream.insert(stream.end(), good_pkt.begin(), good_pkt.end());

        UbxFramer framer;
        Frame out{};
        int found = 0;
        for (auto b : stream) {
            if (framer.feed(b, out)) {
                ++found;
            }
        }
        REQUIRE(found == 1);
        CHECK(out.svid == 184);
        CHECK(out.bits[0] == 0x9A);
        CHECK(out.bits[1] == 0x22);
    }
}

TEST_CASE("UBX: corrupted numWords on 48-byte GPS SFRBX does not swallow following QZSS L1S frame") {
    // Devin Review 2026-12-11 の指摘: LEN は正しいまま numWords だけ 10 -> 11 に化け、
    // ペイロード内の偽同期ヘッダに引っかかると、直後の正常な L1S が呑まれる。
    // 92eb694 の早期中断はこの経路を開ける。短い方の示す長さまで読み捨てて
    // チェックサムで落とす設計なら、L1S は届く。
    std::vector<uint8_t> stream;
    stream.push_back(0xB5);
    stream.push_back(0x62);
    stream.push_back(0x02); // class: RXM
    stream.push_back(0x13); // id: SFRBX
    stream.push_back(48);   // LEN_L = 48 (> 44 B)
    stream.push_back(0x00); // LEN_H

    std::vector<uint8_t> skip_payload(48, 0x00);
    skip_payload[0] = 0x00;  // gnssId = GPS
    skip_payload[4] = 10;    // numWords = 10 (送信時の正値)
    skip_payload[12] = 0xB5;
    skip_payload[13] = 0x62;
    skip_payload[14] = 0x02;
    skip_payload[15] = 0x13;
    skip_payload[16] = 0x28;
    skip_payload[17] = 0x00;
    skip_payload[22] = 8;    // 見かけの numWords = 8
    stream.insert(stream.end(), skip_payload.begin(), skip_payload.end());

    uint8_t cka = 0, ckb = 0;
    for (size_t i = 2; i < stream.size(); ++i) {
        cka += stream[i];
        ckb += cka;
    }
    stream.push_back(cka);
    stream.push_back(ckb);

    // 線上で numWords だけ 10 -> 11 に化ける (チェックサムは元の 10 で付けたまま)
    stream[6 + 4] = 11;

    uint8_t nav_bits[32] = {};
    nav_bits[0] = 0x53;
    nav_bits[1] = 0xAC;
    auto l1s_pkt = makeUbxSfrbx(2, nav_bits); // svId=2 -> PRN 184
    stream.insert(stream.end(), l1s_pkt.begin(), l1s_pkt.end());

    UbxFramer framer;
    Frame out{};
    int found = 0;
    for (auto b : stream) {
        if (framer.feed(b, out)) ++found;
    }
    REQUIRE(found == 1);
    CHECK(out.svid == 184);
    CHECK(out.bits[0] == 0x53);
    CHECK(out.bits[1] == 0xAC);
}

TEST_CASE("UBX: corrupted numWords (down) with fake sync at payload tail does not swallow following QZSS L1S frame") {
    // S7: numWords 10 -> 8 (下方化け) で短縮ドレインの終端に偽同期があるケース。
    // 終端バイトは化けたヘッダが指す位置なので、チェックサム不一致時に
    // 同期候補として SYNC2 へ渡さないこと。
    std::vector<uint8_t> stream;
    stream.push_back(0xB5);
    stream.push_back(0x62);
    stream.push_back(0x02);
    stream.push_back(0x13);
    stream.push_back(48);
    stream.push_back(0x00);

    std::vector<uint8_t> skip_payload(48, 0x00);
    skip_payload[0] = 0x00;  // gnssId = GPS
    skip_payload[4] = 10;    // numWords = 10 (送信時の正値)
    skip_payload[40] = 0xB5; // 末尾の偽同期 (offset 40)
    skip_payload[41] = 0x62;
    skip_payload[42] = 0x02;
    skip_payload[43] = 0x13;
    skip_payload[44] = 0x28;
    skip_payload[45] = 0x00;
    stream.insert(stream.end(), skip_payload.begin(), skip_payload.end());

    uint8_t cka = 0, ckb = 0;
    for (size_t i = 2; i < stream.size(); ++i) {
        cka += stream[i];
        ckb += cka;
    }
    stream.push_back(cka);
    stream.push_back(ckb);

    stream[6 + 4] = 8;  // 線上で numWords だけ 10 -> 8 に化ける

    uint8_t nav_bits[32] = {};
    nav_bits[0] = 0x53;
    nav_bits[1] = 0xAC;
    auto l1s_pkt = makeUbxSfrbx(2, nav_bits);
    stream.insert(stream.end(), l1s_pkt.begin(), l1s_pkt.end());

    UbxFramer framer;
    Frame out{};
    int found = 0;
    for (auto b : stream) {
        if (framer.feed(b, out)) ++found;
    }
    REQUIRE(found == 1);
    CHECK(out.svid == 184);
    CHECK(out.bits[0] == 0x53);
    CHECK(out.bits[1] == 0xAC);
}

TEST_CASE("UBX: corrupted LEN (48 -> 40) with fake sync at payload tail does not swallow following QZSS L1S frame") {
    // S9: LEN だけ 48 -> 40 に化けたケース。implied (48) と LEN (40) の
    // 不一致を検出済みのフレームでは、終端の偽同期を同期候補にしないこと。
    std::vector<uint8_t> stream;
    stream.push_back(0xB5);
    stream.push_back(0x62);
    stream.push_back(0x02);
    stream.push_back(0x13);
    stream.push_back(48);
    stream.push_back(0x00);

    std::vector<uint8_t> skip_payload(48, 0x00);
    skip_payload[0] = 0x00;
    skip_payload[4] = 10;
    skip_payload[40] = 0xB5;
    skip_payload[41] = 0x62;
    skip_payload[42] = 0x02;
    skip_payload[43] = 0x13;
    skip_payload[44] = 0x28;
    skip_payload[45] = 0x00;
    stream.insert(stream.end(), skip_payload.begin(), skip_payload.end());

    uint8_t cka = 0, ckb = 0;
    for (size_t i = 2; i < stream.size(); ++i) {
        cka += stream[i];
        ckb += cka;
    }
    stream.push_back(cka);
    stream.push_back(ckb);

    stream[4] = 40;  // 線上で LEN_L だけ 48 -> 40 に化ける

    uint8_t nav_bits[32] = {};
    nav_bits[0] = 0x53;
    nav_bits[1] = 0xAC;
    auto l1s_pkt = makeUbxSfrbx(2, nav_bits);
    stream.insert(stream.end(), l1s_pkt.begin(), l1s_pkt.end());

    UbxFramer framer;
    Frame out{};
    int found = 0;
    for (auto b : stream) {
        if (framer.feed(b, out)) ++found;
    }
    REQUIRE(found == 1);
    CHECK(out.svid == 184);
    CHECK(out.bits[0] == 0x53);
    CHECK(out.bits[1] == 0xAC);
}

TEST_CASE("UBX: corrupted numWords (down) with fake sync in payload body does not swallow following QZSS L1S frame") {
    // S8: numWords 10 -> 8 + 偽同期がペイロード前方。早期中断して走査に戻ると
    // 偽同期に乗る。短い方まで読み捨てる設計なら届く。
    std::vector<uint8_t> stream;
    stream.push_back(0xB5);
    stream.push_back(0x62);
    stream.push_back(0x02);
    stream.push_back(0x13);
    stream.push_back(48);
    stream.push_back(0x00);

    std::vector<uint8_t> skip_payload(48, 0x00);
    skip_payload[0] = 0x00;
    skip_payload[4] = 10;
    skip_payload[12] = 0xB5;
    skip_payload[13] = 0x62;
    skip_payload[14] = 0x02;
    skip_payload[15] = 0x13;
    skip_payload[16] = 0x28;
    skip_payload[17] = 0x00;
    skip_payload[22] = 8;
    stream.insert(stream.end(), skip_payload.begin(), skip_payload.end());

    uint8_t cka = 0, ckb = 0;
    for (size_t i = 2; i < stream.size(); ++i) {
        cka += stream[i];
        ckb += cka;
    }
    stream.push_back(cka);
    stream.push_back(ckb);

    stream[6 + 4] = 8;  // 線上で numWords だけ 10 -> 8 に化ける

    uint8_t nav_bits[32] = {};
    nav_bits[0] = 0x53;
    nav_bits[1] = 0xAC;
    auto l1s_pkt = makeUbxSfrbx(2, nav_bits);
    stream.insert(stream.end(), l1s_pkt.begin(), l1s_pkt.end());

    UbxFramer framer;
    Frame out{};
    int found = 0;
    for (auto b : stream) {
        if (framer.feed(b, out)) ++found;
    }
    REQUIRE(found == 1);
    CHECK(out.svid == 184);
    CHECK(out.bits[0] == 0x53);
    CHECK(out.bits[1] == 0xAC);
}

TEST_CASE("UBX: checksum collision at shortened suspect boundary does not seed payload sync") {
    // 短縮ドレインの終端が本来のペイロード内にあり、そこの2バイトが偶然チェックサムに一致するケース。
    // CK_B に来たペイロード内の 0xB5 を同期候補にすると、直後の L1S を偽フレームが呑む。
    struct CollisionCase { uint8_t wire_len; uint8_t wire_num_words; };
    const CollisionCase cases[] = {
        {48, 8},   // numWords だけ 10 -> 8 に化ける
        {40, 10},  // LEN だけ 48 -> 40 に化ける
    };

    for (const auto& tc : cases) {
        std::vector<uint8_t> payload(48, 0x00);
        payload[0] = 0x00;  // gnssId = GPS
        payload[1] = 32;
        payload[4] = tc.wire_num_words;
        payload[42] = 0x62;
        payload[43] = 0x02;
        payload[44] = 0x13;
        payload[45] = 0x28;
        payload[46] = 0x00;

        // payload[31] を調整し、短縮境界の40バイトに対する CK_B がちょうど 0xB5 になる衝突を作る。
        uint8_t boundary_cka = 0;
        uint8_t boundary_ckb = 0;
        bool collision = false;
        for (uint16_t filler = 0; filler < 256 && !collision; ++filler) {
            payload[31] = static_cast<uint8_t>(filler);
            boundary_cka = 0;
            boundary_ckb = 0;
            const uint8_t wire_header[] = {0x02, 0x13, tc.wire_len, 0x00};
            for (uint8_t b : wire_header) {
                boundary_cka += b;
                boundary_ckb += boundary_cka;
            }
            for (size_t i = 0; i < 40; ++i) {
                boundary_cka += payload[i];
                boundary_ckb += boundary_cka;
            }
            collision = (boundary_ckb == 0xB5);
        }
        REQUIRE(collision);
        payload[40] = boundary_cka;
        payload[41] = 0xB5;

        // 送信側は LEN=48, numWords=10 の正しいフレームを送り、線上で1フィールドだけ化けた想定にする。
        std::vector<uint8_t> sender_payload = payload;
        sender_payload[4] = 10;
        uint8_t sender_cka = 0;
        uint8_t sender_ckb = 0;
        const uint8_t sender_header[] = {0x02, 0x13, 48, 0x00};
        for (uint8_t b : sender_header) {
            sender_cka += b;
            sender_ckb += sender_cka;
        }
        for (uint8_t b : sender_payload) {
            sender_cka += b;
            sender_ckb += sender_cka;
        }

        std::vector<uint8_t> stream;
        stream.push_back(0xB5);
        stream.push_back(0x62);
        stream.push_back(0x02);
        stream.push_back(0x13);
        stream.push_back(tc.wire_len);
        stream.push_back(0x00);
        stream.insert(stream.end(), payload.begin(), payload.end());
        stream.push_back(sender_cka);
        stream.push_back(sender_ckb);

        uint8_t nav_bits[32] = {};
        nav_bits[0] = 0x53;
        nav_bits[1] = 0xAC;
        auto l1s_pkt = makeUbxSfrbx(2, nav_bits);
        stream.insert(stream.end(), l1s_pkt.begin(), l1s_pkt.end());

        UbxFramer framer;
        Frame out{};
        int found = 0;
        for (auto b : stream) {
            if (framer.feed(b, out)) ++found;
        }
        INFO("wire_len=", static_cast<unsigned>(tc.wire_len), " wire_num_words=", static_cast<unsigned>(tc.wire_num_words));
        REQUIRE(found == 1);
        CHECK(out.svid == 184);
        CHECK(out.bits[0] == 0x53);
        CHECK(out.bits[1] == 0xAC);
    }
}
