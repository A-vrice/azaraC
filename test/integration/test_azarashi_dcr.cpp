// MT=43 DCR の azarashi 比較テスト（データ駆動、定義テーブルは azarashi 0.17.1）

#include "../test_helpers.h"
#include "../src/json/JsonSerializer.h"
#include "../src/internal/PrintShim.h"
#include "doctest.h"
#include <cstring>
#include <string>

using namespace azaraC;

// hasField: value の直後が JSON の区切り文字であることまで見る（境界チェック）。test_json.cpp と同じ流儀。
[[maybe_unused]] static bool hasField(const std::string& s, const std::string& key_val) {
    auto pos = s.find(key_val);
    if (pos == std::string::npos) return false;
    size_t end = pos + key_val.size();
    return end >= s.size() || s[end] == ',' || s[end] == '}' || s[end] == '\n' || s[end] == ' ';
}

// Vn（Version Number）— 6bit at [214..219]、仕様は 1 を要求。
// decodeQzqsm は Vn != 1 を UnsupportedVersion として拒否するので、保持された値は「フィールドが無い」ではなく「1 だった」ことを示す。
// EEW 電文なので EEW 無効時は検証対象外。

#if (AZARAC_ENABLE_EEW)
TEST_CASE("DCR: version (Vn) is retained on decoded reports") {
    // Vn=1 の実電文（EEW）。デコードが通る＝1 が検証を通過した証拠。
    const char* nmea = "$QZQSM,56,C6AF8C542000DB240000A8400548C5E2C000000003DFF8001C000010ADDB5D8*0D";
    Message msg{};
    REQUIRE(decodeNmea(nmea, msg));
    REQUIRE(msg.msg_type == 43);

    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    CHECK(mt43->version == 1);

    // シリアライザ出力を固定する。"version":1 の直後は , か } でなければならない（境界まで見る）。
    StringPrint sp;
    internal::JsonSerializer::serialize(msg, sp);
    const std::string& s = sp.str();
    CHECK(hasField(s, "\"version\":1"));
}
#endif // AZARAC_ENABLE_EEW

TEST_CASE("DCR: version defaults to 0 before decode") {
    // 生の 0 と「Vn=1 を読んだ」が区別できることを固定する。
    Mt43Data fresh;
    CHECK(fresh.version == 0);
}

// Nankai Trough 20メッセージ (test_scenario3): azarashi でデコードした page_number と total_page を検証

#if (AZARAC_ENABLE_NANKAI)
TEST_CASE("DCR: Nankai Trough 20 messages - page tracking") {
    struct NankaiCase {
        const char* nmea;
        uint8_t expected_page;
        uint8_t expected_total;
    };

    NankaiCase cases[] = {
        // 1ページ目
        {"$QZQSM,58,C6AFA19C918002F2C6CBF35ADBF1C1C471C1D4F1C1CAF3595F82D81262EF438*02", 1, 27},
        // 26ページ目
        {"$QZQSM,58,9AAFA19C918002F1C0D471C0D1F1C0D371C0C7F1C0D071C0CAB4D812D45BCD0*06", 26, 27},
        // 25ページ目
        {"$QZQSM,58,9AAFA19C918002F1C0CFF4CC5973C0DEF2D7DF72DFCE71C14932D813A64867C*0C", 25, 27},
        // 24ページ目
        {"$QZQSM,58,53AFA19C918002F1C0C5F1C0C8F3D6C4F1C0D5F2DFCE71C0CC30D81029188EC*0F", 24, 27},
        // 23ページ目
        {"$QZQSM,58,C6AFA19C918002F1C0D4F1C0C5F1C144F1C0D772C8DE71C0D9AED8108F361A8*7A", 23, 27},
        // 22ページ目
        {"$QZQSM,58,9AAFA19C918002F2DD4E71C1427443D573595DF25EC9F1C0D52CD81113EFC54*00", 22, 27},
        // 21ページ目
        {"$QZQSM,58,9AAFA19C918002F1C0CCF1C041725DC572DF4671C0D7734A5FAAD811D504B9C*09", 21, 27},
        // 20ページ目
        {"$QZQSM,58,53AFA19C918002F1C0D4744041F1C0C471C144F1C14671C0DF28D8127EDCCCC*02", 20, 27},
        // 19ページ目
        {"$QZQSM,58,C6AFA19C918002F4D5CC71C0DF71C0D1F1C0D371C0C271C145A6D812E9F0C70*03", 19, 27},
        // 18ページ目
        {"$QZQSM,58,9AAFA19C918002F1C0DCF1C0D373CDDC72D7DF73CD4271C0D5A4D813579A170*78", 18, 27},
        // 17ページ目
        {"$QZQSM,58,9AAFA19C918002F1C0C672DCD9F2DC5C734CC171C0D5F357CA22D8100D3A898*07", 17, 27},
        // 16ページ目
        {"$QZQSM,58,53AFA19C918002F1C0D773CCDD73CA4FF2C7D7F441DEF34053A0D8108524298*01", 16, 27},
        // 15ページ目
        {"$QZQSM,58,C6AFA19C918002F1C040F2D253F45347F35450F2CE5874CE439ED8113990640*7D", 15, 27},
        // 14ページ目
        {"$QZQSM,58,9AAFA19C918002F2D74D74CE43F35D4872CFCFF1C0D3F1C0D79CD8118D63AC8*07", 14, 27},
        // 13ページ目
        {"$QZQSM,58,9AAFA19C918002F1C1D4F1C1CAF2CE5874CE43F1C0D77341D99AD81268C2E7C*73", 13, 27},
        // 12ページ目
        {"$QZQSM,58,53AFA19C918002F1C14471C14571C040F2C6CBF35ADBF1C1C418D812DC94FA0*7F", 12, 27},
        // 11ページ目
        {"$QZQSM,58,C6AFA19C918002F1C0DCF1C14571C0D773CCDD73CA4FF1C0D596D81357F75D0*74", 11, 27},
        // 10ページ目
        {"$QZQSM,58,9AAFA19C918002F1C145F1C14371C0D1F1C0C7F1C14571C0CC94D813ED6741C*0C", 10, 27},
        // 9ページ目
        {"$QZQSM,58,9AAFA19C918002F4C04D72DC5C71C0D471C0D7F3CAD871C0D512D810ADB00F0*78", 9, 27},
        // 8ページ目
        {"$QZQSM,58,53AFA19C918002F1C14671C0DF71C0CCF1C04171C0C9F1C0D710D8112F31B60*73", 8, 27},
    };

    for (size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        Message msg{};
        CAPTURE(i);
        CAPTURE(cases[i].nmea);
        REQUIRE(decodeNmea(cases[i].nmea, msg));
        CHECK(msg.msg_type == 43);
        CHECK(msg.payload_type == MsgPayloadType::Mt43);
        
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        CHECK(mt43->disaster_category == 4);
        
        const NankaiData* nankai = mt43->getNankai();
        REQUIRE(nankai != nullptr);
        CHECK(nankai->page == cases[i].expected_page);
        CHECK(nankai->total_page == cases[i].expected_total);
    }
}
#endif // AZARAC_ENABLE_NANKAI

// Ash Fall 5メッセージ (test_scenario5): azarashi でデコードした volcano_name, warning_codes, local_governments を検証

#if (AZARAC_ENABLE_ASH_FALL)
TEST_CASE("DCR: Ash Fall Detailed 5 messages - field verification") {
    struct AshCase {
        const char* nmea;
        uint16_t expected_volcano;
        uint8_t expected_warning_type;
        uint8_t expected_entry_count;
        uint8_t expected_time_0;
        uint8_t expected_code_0;
        uint32_t expected_lg_0;
    };

    AshCase cases[] = {
        // メッセージ1: 阿蘇山, 詳細, 4エントリ, time=1, code=2(やや多量), lg=4321400(阿蘇市)
        {"$QZQSM,58,C6AFC99CAA0001CAA43EE541F0782A1220813091811183E0F000001329B16E0*7F",
         503, 2, 4, 1, 2, 4321400},
        // メッセージ2: 阿蘇山, 詳細, 4エントリ, time=2, code=1(少量), lg=4342800(高森町)
        {"$QZQSM,58,C6AFC99CAA0001CAA43EE8C2441046123023307C1E19848820000013E2F3E6C*00",
         503, 2, 4, 2, 1, 4342800},
        // メッセージ3: 阿蘇山, 詳細, 4エントリ, time=3, code=1(少量), lg=4343300(南阿蘇村)
        {"$QZQSM,58,9AAFC99CAA0001CAA43EECC24604860F83C430910421848C080000106286874*00",
         503, 2, 4, 3, 1, 4343300},
        // メッセージ4: 阿蘇山, 詳細, 4エントリ, time=5, code=1(少量), lg=4321400(阿蘇市)
        {"$QZQSM,58,53AFC99CAA0001CAA43EF4C1F078A61220853091813183E0F0000010CE8C39C*77",
         503, 2, 4, 5, 1, 4321400},
        // メッセージ5: 阿蘇山, 詳細, 2エントリ, time=6, code=1(少量), lg=4342800(高森町)
        {"$QZQSM,58,C6AFC99CAA0001CAA43EF8C24410C61230200000000000000000001148565F4*0A",
         503, 2, 2, 6, 1, 4342800},
    };

    for (size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        Message msg{};
        CAPTURE(i);
        CAPTURE(cases[i].nmea);
        REQUIRE(decodeNmea(cases[i].nmea, msg));
        CHECK(msg.msg_type == 43);
        CHECK(msg.payload_type == MsgPayloadType::Mt43);
        
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        CHECK(mt43->disaster_category == 9);
        
        const AshFallData* ash = mt43->getAshFall();
        REQUIRE(ash != nullptr);
        CHECK(ash->volcano_name == cases[i].expected_volcano);
        CHECK(ash->warning_type == cases[i].expected_warning_type);
        CHECK(ash->count == cases[i].expected_entry_count);
        CHECK(ash->entries_time[0] == cases[i].expected_time_0);
        CHECK(ash->entries_code[0] == cases[i].expected_code_0);
        CHECK(ash->entries_lg[0] == cases[i].expected_lg_0);
    }
}
#endif // AZARAC_ENABLE_ASH_FALL

// Weather 3メッセージ (test_scenario6): azarashi でデコードした sub_categories, region_codes を検証

#if (AZARAC_ENABLE_WEATHER)
TEST_CASE("DCR: Weather 3 messages - field verification") {
    struct WxCase {
        const char* nmea;
        uint8_t expected_state;
        uint8_t expected_count;
        uint8_t expected_sub_0;
        uint32_t expected_region_0;
    };

    WxCase cases[] = {
        // メッセージ1: 発表, 6エントリ, sub=2(大雨特別警報), region=80000(茨城県)
        {"$QZQSM,58,C6AFD19CB18001113880115F901186A011ADB011D4C011FBD00000135EAA3F8*73",
         1, 6, 2, 80000},
        // メッセージ2: 発表, 6エントリ, sub=2(大雨特別警報), region=140000(神奈川県)
        {"$QZQSM,58,9AAFD19CB180011222E0B93880B95F90B986A0B9ADB0B9D4C0000013D276B60*0D",
         1, 6, 2, 140000},
        // メッセージ3: 発表, 2エントリ, sub=23(土砂災害警戒), region=130000(東京都)
        {"$QZQSM,58,53AFD19CB18001B9FBD0BA22E00000000000000000000000000000107AA71EC*76",
         1, 2, 23, 130000},
    };

    for (size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        Message msg{};
        CAPTURE(i);
        CAPTURE(cases[i].nmea);
        REQUIRE(decodeNmea(cases[i].nmea, msg));
        CHECK(msg.msg_type == 43);
        CHECK(msg.payload_type == MsgPayloadType::Mt43);
        
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        CHECK(mt43->disaster_category == 10);
        
        const WeatherData* wx = mt43->getWeather();
        REQUIRE(wx != nullptr);
        CHECK(wx->warning_state == cases[i].expected_state);
        CHECK(wx->count == cases[i].expected_count);
        CHECK(wx->entries[0].sub_category == cases[i].expected_sub_0);
        CHECK(wx->entries[0].region_code == cases[i].expected_region_0);
    }
}
#endif // AZARAC_ENABLE_WEATHER

// EEW 長周期地震動階級 — 仕様書ベースの網羅テスト

#if (AZARAC_ENABLE_EEW)
TEST_CASE("DCR: EEW Long Period Ground Motion - exhaustive") {
    // LgL1=3, LgU3=3 のテスト
    Message msg{};
    const char* nmea = "$QZQSM,56,9AAF88A48000DB24000049000548C5E2C000000003DFF8001C000012101445C*7B";
    REQUIRE(decodeNmea(nmea, msg));
    CHECK(msg.msg_type == 43);
    CHECK(msg.payload_type == MsgPayloadType::Mt43);
    
    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    CHECK(mt43->disaster_category == 1);
    
    const EewData* eew = mt43->getEew();
    REQUIRE(eew != nullptr);
    CHECK(eew->long_period_lower == 3);
    CHECK(eew->long_period_upper == 3);

    // 3 bit の全コード（8x8）で抽出が一致すること。
    for (uint8_t lo = 0; lo < 8; ++lo) {
        for (uint8_t up = 0; up < 8; ++up) {
            INFO("lower=", static_cast<int>(lo), " upper=", static_cast<int>(up));
            uint8_t bits[32] = {};
            setBits(bits, 0, 8, 0x53);
            setBits(bits, 8, 6, 43);
            setBits(bits, 14, 3, 1);
            setBits(bits, 17, 4, 1);
            setBits(bits, 47, 3, lo);
            setBits(bits, 50, 3, up);
            setBits(bits, 214, 6, 1);
            setBits(bits, 226, 24, crc24qRef(bits, 226));

            Message m2{};
            REQUIRE(decodeNmea(makeNmeaQzqsm(58, bits).c_str(), m2));
            const EewData* e2 = m2.getMt43()->getEew();
            REQUIRE(e2 != nullptr);
            CHECK(e2->long_period_lower == lo);
            CHECK(e2->long_period_upper == up);
        }
    }
}
#endif // AZARAC_ENABLE_EEW

#if (AZARAC_ENABLE_HYPOCENTER)
TEST_CASE("DCR: Hypocenter depth and magnitude boundary codes") {
    struct Case { uint16_t depth; uint8_t magnitude; };
    const Case cases[] = {
        {501, 126}, // depth=501 (501km+), magnitude=126 (不明: 8.0より大きい)
        {511, 127}, // depth=511 (unknown), magnitude=127 (unknown)
    };
    for (const auto& c : cases) {
        INFO("depth=", c.depth, " magnitude=", static_cast<int>(c.magnitude));
        uint8_t bits[32] = {};
        setBits(bits, 0, 8, 0x53);
        setBits(bits, 8, 6, 43);
        setBits(bits, 17, 4, 2); // Hypocenter
        setBits(bits, 96, 9, c.depth);
        setBits(bits, 105, 7, c.magnitude);
        setBits(bits, 214, 6, 1);
        setBits(bits, 226, 24, crc24qRef(bits, 226));

        Message msg{};
        REQUIRE(decodeNmea(makeNmeaQzqsm(55, bits).c_str(), msg));
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        const HypocenterData* hypo = mt43->getHypocenter();
        REQUIRE(hypo != nullptr);
        CHECK(hypo->depth == c.depth);
        CHECK(hypo->magnitude == c.magnitude);
    }
}
#endif // AZARAC_ENABLE_HYPOCENTER

// Tsunami 到達時刻境界値テスト

#if (AZARAC_ENABLE_TSUNAMI)
TEST_CASE("DCR: Tsunami arrival time boundary - arrived (hour=31, min=63)") {
    // 津波が既に到達した場合、azaraC は hour/minute/unix_time を 0 にクリアする（仕様書の「到達済み」フラグ）。
    uint8_t bits[32] = {};
    Message msg{};

    setBits(bits, 0, 8, 0x53);    // preamble
    setBits(bits, 8, 6, 43);      // msg_type
    setBits(bits, 17, 4, 5);      // disaster_category = Tsunami
    setBits(bits, 214, 6, 1);     // version

    // 報告時刻: 月=4, 日=25, 時=13, 分=0
    setBits(bits, 21, 4, 4);
    setBits(bits, 25, 5, 25);
    setBits(bits, 30, 5, 13);
    setBits(bits, 35, 6, 0);

    // Warning Code = 3 (津波警報)
    setBits(bits, 80, 4, 3);

    // 津波エントリ（IS-QZSS-DCR-016: Ta(12) + Th(4) + Pl(10)） Ta: NextDay=0, Hour=31, Min=63 (到達済み/不明)
    setBits(bits, 84, 12, (0u << 11) | (31u << 6) | 63u);
    // Th: 高さ=2
    setBits(bits, 96, 4, 2);
    // Pl: 区域=1
    setBits(bits, 100, 10, 1);

    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);

    // 完全な復号フローで Mt43Data を正しく初期化する
    Frame frame{};
    memcpy(frame.bits, bits, 32);
    frame.svid = 55;
    Decoder dec;
    REQUIRE(dec.decode(frame, msg, 1777122000u));

    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    
    const TsunamiData* tsunami = mt43->getTsunami();
    REQUIRE(tsunami != nullptr);
    CHECK(tsunami->warning_code == 3);
    REQUIRE(tsunami->count == 1);
    CHECK(tsunami->entries[0].arrival_time_raw == ((0u << 11) | (31u << 6) | 63u));
    CHECK(tsunami->entries[0].arrival_time.hour == 0);
    CHECK(tsunami->entries[0].arrival_time.minute == 0);
    CHECK(tsunami->entries[0].arrival_time.unix_time == 0);
    CHECK(tsunami->entries[0].height_code == 2);
    CHECK(tsunami->entries[0].region_code == 1);
}
#endif // AZARAC_ENABLE_TSUNAMI

// NW Pacific Tsunami Tsunamigenic Potential 網羅テスト

#if (AZARAC_ENABLE_NW_PAC_TSUNAMI)
TEST_CASE("DCR: NW Pacific Tsunami - Tsunamigenic Potential patterns") {
    // Pattern 1: potential=4 (最大: 広域津波の可能性あり)
    {
        Message msg{};
        const char* nmea = "$QZQSM,55,53AD360D5B80047FFFFE3000000000000000000000000000000000118372EC8*0C";
        REQUIRE(decodeNmea(nmea, msg));
        CHECK(msg.msg_type == 43);
        CHECK(msg.payload_type == MsgPayloadType::Mt43);
        
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        CHECK(mt43->disaster_category == 6);
        
        const NwPacTsunamiData* nw_pac = mt43->getNwPac();
        REQUIRE(nw_pac != nullptr);
        CHECK(nw_pac->potential == 4);
    }
    // Pattern 2: potential=2 (広域津波の可能性あり)
    {
        Message msg{};
        const char* nmea = "$QZQSM,56,9AAD3609E080023AE008D3D1008E449009D457009E3E5011F00000138B3E720*09";
        REQUIRE(decodeNmea(nmea, msg));
        CHECK(msg.msg_type == 43);
        CHECK(msg.payload_type == MsgPayloadType::Mt43);
        
        const Mt43Data* mt43 = msg.getMt43();
        REQUIRE(mt43 != nullptr);
        CHECK(mt43->disaster_category == 6);
        
        const NwPacTsunamiData* nw_pac = mt43->getNwPac();
        REQUIRE(nw_pac != nullptr);
        CHECK(nw_pac->potential == 2);  // 広域津波の可能性あり
    }
}
#endif // AZARAC_ENABLE_NW_PAC_TSUNAMI

#if (AZARAC_ENABLE_VOLCANO)
// lg スロットは 0 に達した時点で打ち切る（0 は「以降に区域なし」の終端）。
// 5 スロット中 2 番目が 0 で、その後に非 0 が続く電文を固定する。
TEST_CASE("DCR: Volcano local governments stop at the first zero slot") {
    uint8_t bits[32] = {};
    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 43);
    setBits(bits, 14, 3, 1);       // report_classification
    setBits(bits, 17, 4, 8);       // disaster_category = Volcano
    setBits(bits, 21, 4, 1);       // report_time month
    setBits(bits, 25, 5, 1);       // day
    setBits(bits, 30, 5, 0);       // hour
    setBits(bits, 35, 6, 0);       // minute
    setBits(bits, 41, 2, 0);       // information_type
    setBits(bits, 50, 3, 2);       // ambiguity
    setBits(bits, 69, 7, 52);      // warning_code
    setBits(bits, 76, 12, 503);    // volcano_name
    setBits(bits, 88 + 0 * 23, 23, 4600000);
    setBits(bits, 88 + 1 * 23, 23, 14100);
    setBits(bits, 88 + 2 * 23, 23, 22100);
    setBits(bits, 88 + 3 * 23, 23, 0);        // 終端
    setBits(bits, 88 + 4 * 23, 23, 13101);    // 終端より後ろ（取り込まない）
    setBits(bits, 214, 6, 1);      // Vn
    setBits(bits, 226, 24, crc24qRef(bits, 226));

    Frame frame{};
    memcpy(frame.bits, bits, 32);
    frame.svid = 193;
    Decoder dec;
    Message msg{};
    REQUIRE(dec.decode(frame, msg, 0));

    const Mt43Data* mt43 = msg.getMt43();
    REQUIRE(mt43 != nullptr);
    REQUIRE(mt43->disaster_category == 8);
    const VolcanoData* vol = mt43->getVolcano();
    REQUIRE(vol != nullptr);
    CHECK(vol->warning_code == 52);
    CHECK(vol->volcano_name == 503);
    REQUIRE(vol->lg_count == 3);
    CHECK(vol->local_govs[0] == 4600000);
    CHECK(vol->local_govs[1] == 14100);
    CHECK(vol->local_govs[2] == 22100);
    CHECK(vol->local_govs[3] == 0);   // 終端より後ろは書き込まない
}
#endif // AZARAC_ENABLE_VOLCANO
