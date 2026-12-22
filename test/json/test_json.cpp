// test/json/test_json.cpp - JsonSerializer の出力検証
#define ARDUINO 0
#include "../src/azaraC.h"
#include "../src/internal/PrintShim.h"
#include "../src/json/JsonWriter.h"
#include "../test_helpers.h"
#include "JsonCheck.h"
#include "doctest.h"
#include <cstring>
#include <string>
#include <vector>

using namespace azaraC;

namespace {
class FixedBytePrint : public Print {
public:
    using Print::write;
    char bytes[4096] = {};
    size_t used = 0;
    size_t limit = sizeof(bytes);

    size_t write(uint8_t byte) override {
        if (used == limit) return 0;
        bytes[used++] = static_cast<char>(byte);
        return 1;
    }
};

class BufferDispatchPrint : public FixedBytePrint {
public:
    using FixedBytePrint::write;
    size_t buffer_calls = 0;

    size_t write(const uint8_t* buffer, size_t size) override {
        ++buffer_calls;
        return Print::write(buffer, size);
    }
};
} // namespace

TEST_CASE("Print shim: print and println reach a byte-only sink") {
    FixedBytePrint sink;
    Print& out = sink;
    CHECK(out.write("ab", 2) == 2);
    out.print('c');
    out.print("de");
    out.print(std::string_view("fg"));
    out.println();
    out.println("hi");
    out.println(std::string_view("jk"));
    static const char expected[] = "abcdefg\nhi\njk\n";
    REQUIRE(sink.used == sizeof(expected) - 1);
    CHECK(std::memcmp(sink.bytes, expected, sink.used) == 0);
}

TEST_CASE("Print shim: buffer forwarding stops when a byte write fails") {
    FixedBytePrint sink;
    sink.limit = 2;
    Print& out = sink;
    CHECK(out.write("abc", 3) == 2);
    CHECK(sink.used == 2);
    CHECK(std::memcmp(sink.bytes, "ab", 2) == 0);
    CHECK(out.write(static_cast<const char*>(nullptr)) == 0);
    CHECK(out.write(static_cast<const uint8_t*>(nullptr), 0) == 0);
    CHECK(out.write("", 0) == 0);
    CHECK(sink.used == 2);
}

TEST_CASE("Print shim: character buffers dispatch through the virtual byte buffer overload") {
    BufferDispatchPrint sink;
    Print& out = sink;
    CHECK(out.write("ab", 2) == 2);
    out.print("cd");
    out.print(std::string_view("ef"));
    CHECK(sink.buffer_calls == 3);
    REQUIRE(sink.used == 6);
    CHECK(std::memcmp(sink.bytes, "abcdef", 6) == 0);
}

TEST_CASE("toJson(buffer): capacity boundaries match Print output and preserve guards") {
    Message msg;
    msg.svid = 193;
    msg.msg_type = 49;
    msg.crc24 = 0x123456;
    SUBCASE("unknown message type") {}
    SUBCASE("missing MT43 payload") { msg.msg_type = 43; }
#if AZARAC_ENABLE_SEISMIC
    SUBCASE("seismic payload with labels") {
        msg.msg_type = 43;
        msg.initPayload<Mt43Data>();
        Mt43Data* data = msg.getMt43();
        data->disaster_category = 3;
        data->initAs<SeismicData>();
        data->getSeismic()->count = 1;
        data->getSeismic()->entries[0].prefecture_code = 13;
        data->getSeismic()->entries[0].intensity_code = 5;
    }
#endif
#if AZARAC_ENABLE_DCX_CAMF
    SUBCASE("DCX payload") {
        msg.msg_type = 44;
        msg.initPayload<Mt44Data>();
    }
#endif
    FixedBytePrint reference;
    toJson(msg, reference);
    const size_t full = reference.used;
    REQUIRE(full > 16);
    REQUIRE(full + 2 < sizeof(reference.bytes));

    for (size_t capacity = 0; capacity <= full + 2; ++capacity) {
        CAPTURE(capacity);
        char guarded[4098];
        std::memset(guarded, 'X', sizeof(guarded));
        size_t required = 0;
        const size_t written = toJson(msg, guarded + 1, capacity, &required);
        const size_t expected = capacity == 0 ? 0 : (full < capacity ? full : capacity - 1);
        CHECK(required == full);
        REQUIRE(written == expected);
        CHECK(guarded[0] == 'X');
        CHECK(guarded[capacity + 1] == 'X');
        CHECK(std::memcmp(guarded + 1, reference.bytes, written) == 0);
        if (capacity > 0) CHECK(guarded[written + 1] == '\0');
        else CHECK(guarded[1] == 'X');

        std::memset(guarded, 'X', sizeof(guarded));
        CHECK(toJson(msg, guarded + 1, capacity) == expected);
        CHECK(std::memcmp(guarded + 1, reference.bytes, expected) == 0);
        if (capacity > 0) CHECK(guarded[expected + 1] == '\0');
        CHECK(guarded[0] == 'X');
        CHECK(guarded[capacity + 1] == 'X');
    }

    const size_t capacities[] = {0, 1, 2, 16, full, full + 1, full + 2};
    for (size_t capacity : capacities) {
        size_t required = 0;
        CHECK(toJson(msg, nullptr, capacity, &required) == 0);
        CHECK(required == full);
        CHECK(toJson(msg, nullptr, capacity) == 0);
    }
    char untouched = 'Y';
    size_t required = 0;
    CHECK(toJson(msg, &untouched, 0, &required) == 0);
    CHECK(untouched == 'Y');
    CHECK(required == full);
}

static bool has(const std::string& s, const char* sub) {
    return s.find(sub) != std::string::npos;
}

static bool has(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

// ラベルはビルド時の言語で出力される。検証対象はコード→ラベルの対応（S1-lookup 回帰）なので、期待値を言語別に持たせてどの構成でも意味を保つ。
#if AZARAC_LANG_JA
#  define LBL(ja, en) ja
#elif AZARAC_LANG_EN
#  define LBL(ja, en) en
#else
#  define LBL(ja, en) ""
#endif

// ラベル表が無い構成（JA=0 かつ EN=0）でも、ラベルのキーは常に出力され値は null になる
// （docs/json-formats.md §1.5）。その構成では期待値の一致ではなく「キーが存在し null」を検証する。
// キーごと欠落した場合は仕様違反なので成功にしない。
static bool hasLabel(const std::string& s, const char* key, const char* value) {
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
    return s.find(std::string("\"") + key + "\":\"" + value + "\"") != std::string::npos;
#else
    (void)value;
    return jsonFieldIsNull(s, key);
#endif
}

// JSON 中で "key":value が境界つきで存在することを検証（value の直後が区切り文字か文字列終端）。
static bool hasField(const std::string& s, const std::string& key_val) {
    auto pos = s.find(key_val);
    if (pos == std::string::npos) return false;
    size_t end = pos + key_val.size();
    return end >= s.size() || s[end] == ',' || s[end] == '}' || s[end] == '\n' || s[end] == ' ';
}

static void initMt43(Message& m, uint8_t disaster_category) {
    m.msg_type = 43;
    m.initPayload<Mt43Data>();
    Mt43Data* mt43 = m.getMt43();
    if (mt43) {
        mt43->disaster_category = disaster_category;
    }
}

#if (AZARAC_ENABLE_DCX_CAMF)
static void initMt44(Message& m) {
    m.msg_type = 44;
    m.initPayload<Mt44Data>();
}
#endif // AZARAC_ENABLE_DCX_CAMF

// Mt43 を sub-type ごとに初期化（initAs の定型をまとめる）
static void initMt43As(Message& m, uint8_t dc) {
    initMt43(m, dc);
    Mt43Data* mt43 = m.getMt43();
    if (!mt43) return;
    switch (dc) {
#if (AZARAC_ENABLE_EEW)
        case 1: mt43->initAs<EewData>(); break;
#endif
#if (AZARAC_ENABLE_HYPOCENTER)
        case 2: mt43->initAs<HypocenterData>(); break;
#endif
#if (AZARAC_ENABLE_SEISMIC)
        case 3: mt43->initAs<SeismicData>(); break;
#endif // AZARAC_ENABLE_SEISMIC
#if (AZARAC_ENABLE_NANKAI)
        case 4: mt43->initAs<NankaiData>(); break;
#endif
#if (AZARAC_ENABLE_TSUNAMI)
        case 5: mt43->initAs<TsunamiData>(); break;
#endif // AZARAC_ENABLE_TSUNAMI
#if (AZARAC_ENABLE_NW_PAC_TSUNAMI)
        case 6: mt43->initAs<NwPacTsunamiData>(); break;
#endif // AZARAC_ENABLE_NW_PAC_TSUNAMI
#if (AZARAC_ENABLE_VOLCANO)
        case 8: mt43->initAs<VolcanoData>(); break;
#endif // AZARAC_ENABLE_VOLCANO
#if (AZARAC_ENABLE_ASH_FALL)
        case 9: mt43->initAs<AshFallData>(); break;
#endif // AZARAC_ENABLE_ASH_FALL
#if (AZARAC_ENABLE_WEATHER)
        case 10: mt43->initAs<WeatherData>(); break;
#endif // AZARAC_ENABLE_WEATHER
#if (AZARAC_ENABLE_FLOOD)
        case 11: mt43->initAs<FloodData>(); break;
#endif // AZARAC_ENABLE_FLOOD
#if (AZARAC_ENABLE_TYPHOON)
        case 12: mt43->initAs<TyphoonData>(); break;
#endif // AZARAC_ENABLE_TYPHOON
#if (AZARAC_ENABLE_MARINE)
        case 14: mt43->initAs<MarineData>(); break;
#endif // AZARAC_ENABLE_MARINE
        default: break;
    }
}

// MT=44 DCX JSON 出力テスト

#if (AZARAC_ENABLE_DCX_CAMF)
TEST_CASE("JSON Serialization: MT=44 DCX L-Alert") {
    Message m{};
    m.svid = 193; m.crc24 = 0xABCDEF;
    initMt44(m);
    Mt44Data* mt44 = m.getMt44();
    REQUIRE(mt44 != nullptr);

    mt44->service_kind = Mt44ServiceKind::LAlert;
    mt44->is_null_message = false;
    mt44->ex_kind = ExtendedKind::LAlertOrLocal;
    mt44->camf.a1 = 1; mt44->camf.a2 = 111; mt44->camf.a3 = 1;
    mt44->camf.a4 = 10; mt44->camf.a5 = 3; mt44->camf.a8 = 4;
    mt44->camf.a11 = 1;
    mt44->ex.ex_lalert_local.ex1 = 1100;
    mt44->ex.ex_lalert_local.vn = 1;
    mt44->sd.sdmt = 0; mt44->sd.sdm = 0x1FF;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"msg_type\":44"));
    CHECK(hasField(s, "\"dcx_type\":\"L_ALERT\""));
    CHECK(hasField(s, "\"a2_country\":111"));
    CHECK(hasField(s, "\"a3_provider\":1"));
    CHECK(hasField(s, "\"ex1_target_area\":1100"));
    CHECK(hasField(s, "\"sd_sdmt\":0"));
    CHECK(hasField(s, "\"sd_sdm\":511"));
}

TEST_CASE("JSON Serialization: MT=44 DCX J-Alert") {
    Message m{};
    m.svid = 193; m.crc24 = 0xABCDEF;
    initMt44(m);
    Mt44Data* mt44 = m.getMt44();
    REQUIRE(mt44 != nullptr);

    mt44->service_kind = Mt44ServiceKind::JAlert;
    mt44->is_null_message = false;
    mt44->ex_kind = ExtendedKind::JAlert;
    mt44->camf.a1 = 1; mt44->camf.a2 = 111; mt44->camf.a3 = 2;
    mt44->camf.a4 = 5; mt44->camf.a5 = 3;
    mt44->ex.ex_jalert.ex8 = 0;
    mt44->ex.ex_jalert.ex9 = 7;
    mt44->ex.ex_jalert.vn = 1;
    mt44->mt44_decoded.jalert_prefecture_mode = true;
    mt44->mt44_decoded.prefecture_count = 3;
    mt44->mt44_decoded.prefecture_positions[0] = 47;
    mt44->mt44_decoded.prefecture_positions[1] = 46;
    mt44->mt44_decoded.prefecture_positions[2] = 45;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"msg_type\":44"));
    CHECK(hasField(s, "\"dcx_type\":\"J_ALERT\""));
    CHECK(hasField(s, "\"a2_country\":111"));
    CHECK(hasField(s, "\"a3_provider\":2"));
    CHECK(hasField(s, "\"ex8_area_type\":0"));
    CHECK(has(s, "\"jalert_target\":{"));
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
    CHECK(has(s, std::string("\"prefectures\":[{\"code\":47,\"label\":\"")
                             + LBL("沖縄県", "Okinawa Prefecture") + "\""));
#else
    CHECK(hasField(s, "\"prefectures\":[{\"code\":47,\"label\":null}"));
    CHECK(hasField(s, "\"code\":46,\"label\":null"));
    CHECK(hasField(s, "\"code\":45,\"label\":null"));
    CHECK(s.find("\"label\":\"") == std::string::npos);
#endif
    CHECK(hasField(s, "\"code\":46"));
    CHECK(hasField(s, "\"code\":45"));
    CHECK(s.find("prefecture_mode") == std::string::npos);
    CHECK(s.find("prefecture_positions") == std::string::npos);
    CHECK(s.find("prefecture_labels") == std::string::npos);
    // array の閉じ括弧の直後にカンマ、その後に ex_vn（無いと不正 JSON）
    CHECK(s.find("},\"ex_vn\"") != std::string::npos);
    CHECK(s.find("]\"ex_vn\"") == std::string::npos);
}

TEST_CASE("JSON Serialization: MT=44 DCX Local Government") {
    Message m{};
    m.svid = 193; m.crc24 = 0xABCDEF;
    initMt44(m);
    Mt44Data* mt44 = m.getMt44();
    REQUIRE(mt44 != nullptr);

    mt44->service_kind = Mt44ServiceKind::LocalGovernment;
    mt44->is_null_message = false;
    mt44->ex_kind = ExtendedKind::LAlertOrLocal;
    mt44->camf.a1 = 1; mt44->camf.a2 = 111; mt44->camf.a3 = 4;
    mt44->camf.a4 = 10; mt44->camf.a5 = 3;
    mt44->ex.ex_lalert_local.ex1 = 1100;
    mt44->ex.ex_lalert_local.ex2 = 1;
    mt44->ex.ex_lalert_local.ex3 = 91522;
    mt44->ex.ex_lalert_local.ex4 = 68950;
    mt44->ex.ex_lalert_local.ex5 = 10;
    mt44->ex.ex_lalert_local.ex6 = 8;
    mt44->ex.ex_lalert_local.ex7 = 96;
    mt44->ex.ex_lalert_local.vn = 1;
    mt44->mt44_decoded.additional_area.present = true;
    mt44->mt44_decoded.additional_area.head_to_area = true;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"msg_type\":44"));
    CHECK(hasField(s, "\"dcx_type\":\"LOCAL_GOV\""));
    CHECK(hasField(s, "\"a3_provider\":4"));
    CHECK(hasField(s, "\"ex1_target_area\":1100"));
    CHECK(has(s, "\"additional_area\":{"));
    CHECK(hasField(s, "\"head_to_area\":true"));
}

TEST_CASE("JSON Serialization: MT=44 DCX classification (outside/null/unknown)") {
    struct Case {
        Mt44ServiceKind kind;
        ExtendedKind ex;
        bool is_null;
        uint8_t a2;
        uint8_t a3;
        const char* dcx_type;
    };
    const Case cases[] = {
        {Mt44ServiceKind::OutsideJapan, ExtendedKind::OutsideJapan, false, 32,  1, "OUTSIDE_JAPAN"},
        {Mt44ServiceKind::NullMessage,  ExtendedKind::None,         true,  111, 0, "NULL"},
        {Mt44ServiceKind::Unknown,      ExtendedKind::None,         false, 111, 5, "UNKNOWN"},
    };
    for (const Case& c : cases) {
        INFO(c.dcx_type);
        Message m{};
        m.svid = 193; m.crc24 = 0xABCDEF;
        initMt44(m);
        Mt44Data* mt44 = m.getMt44();
        REQUIRE(mt44 != nullptr);

        mt44->service_kind = c.kind;
        mt44->is_null_message = c.is_null;
        mt44->ex_kind = c.ex;
        mt44->camf.a1 = 1;
        mt44->camf.a2 = c.a2;
        mt44->camf.a3 = c.a3;

        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        const auto& s = sp.str();

        CHECK(hasField(s, "\"msg_type\":44"));
        CHECK(has(s, std::string("\"dcx_type\":\"") + c.dcx_type + "\""));
        if (c.kind == Mt44ServiceKind::OutsideJapan) {
            CHECK(hasField(s, "\"a2_country\":32"));
        }
    }
}

TEST_CASE("JSON Serialization: MT=44 DCX main ellipse") {
    Message m{};
    m.svid = 193; m.crc24 = 0xABCDEF;
    initMt44(m);
    Mt44Data* mt44 = m.getMt44();
    REQUIRE(mt44 != nullptr);

    mt44->service_kind = Mt44ServiceKind::LAlert;
    mt44->camf.a1 = 1; mt44->camf.a2 = 111;
    mt44->camf.a3 = 1; mt44->camf.a4 = 1;
    mt44->camf.a5 = 3; mt44->camf.a8 = 4;
    mt44->mt44_decoded.main_ellipse_present = true;
    mt44->mt44_decoded.main_ellipse.lat_microdeg = 35600000;  // 35.6° in microdegrees
    mt44->mt44_decoded.main_ellipse.lon_microdeg = 139600000; // 139.6° in microdegrees

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s,"\"svid\":193"));
    CHECK(hasField(s,"\"msg_type\":44"));
    CHECK(hasField(s,"\"a2_country\":111"));
    CHECK(has(s,"\"main_ellipse\":{"));
    CHECK(hasField(s,"\"lat_deg\":35.600000"));
    CHECK(hasField(s,"\"lon_deg\":139.600000"));
}
#endif // AZARAC_ENABLE_DCX_CAMF

// MT=43 DCR JSON 出力テスト

TEST_CASE("JSON: svid is the raw PRN, no svid_label") {
    // フレーマは svid を PRN（128–191）に正規化する。v2 はそれをそのまま出しラベルを付けない（読み手が PRN から引く）。
    Message m{};
    initMt43As(m, 1);

    for (uint8_t svid : {uint8_t{184}, uint8_t{186}, uint8_t{247}, uint8_t{119}}) {
        m.svid = svid;
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        const auto& s = sp.str();
        INFO("svid=", (int)svid);
        CHECK(hasField(s, std::string("\"svid\":") + std::to_string(svid)));
        CHECK(s.find("svid_label") == std::string::npos);
    }
}

// `note` は値も Flash の JsonKey で出す（wf_s(JsonKey, JsonKey)）。
// キーと値を同じ 1 次コピー先で書き出すため、順序が崩れると文字列が壊れる — 出力をここで固定する。
TEST_CASE("JSON Serialization: note の値は Flash の JsonKey 経路で出る") {
    {
        Message m{};                      // payload 未設定の MT=43
        m.msg_type = 43;
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        CHECK(hasField(sp.str(), "\"note\":\"invalid_mt43\""));
        CHECK(sp.str().find("\"is_test\"") == std::string::npos);
    }
    {
        Message m{};
        initMt43As(m, 7);                 // 7 は仕様に無い災害種別 → どの serializer も引き受けない
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        CHECK(hasField(sp.str(), "\"note\":\"unsupported_category\""));
    }
    {
        Message m{};                      // MT=43/44 以外
        m.msg_type = 45;
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        CHECK(hasField(sp.str(), "\"note\":\"unsupported_msg_type\""));
        CHECK(sp.str().find("\"is_test\"") == std::string::npos);
    }
}

#if (AZARAC_ENABLE_EEW)
TEST_CASE("JSON Serialization: MT=43 EEW") {
    Message m{};
    initMt43As(m, 1);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    EewData* eew = mt43->getEew();
    REQUIRE(eew != nullptr);

    eew->depth = 60; eew->magnitude = 65; eew->epicenter = 42;
    eew->intensity_lower = 5; eew->intensity_upper = 6;
    eew->addRegion(1); eew->addRegion(12);

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s,"\"disaster_category\":1"));
    // disaster_category は疎キー（binary_search）テーブル
    CHECK(hasLabel(s, "disaster_category_label", LBL("緊急地震速報", "Earthquake Early Warning")));
    // seismic_intensity_lower/upper_limit の疎キーテーブル
    CHECK(hasLabel(s, "intensity_lower_label", LBL("震度4", "Seismic intensity of 4")));
    CHECK(hasLabel(s, "intensity_upper_label", LBL("震度5弱", "Seismic intensity of 5-lower")));
    // eew_forecast_region の疎キーテーブル（code 1 → 北海道道央）
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
    CHECK(has(s, std::string("\"code\":1,\"label\":\"") + LBL("北海道道央", "Central Area of Hokkaido (Do'o)") + "\""));
#else
    CHECK(hasField(s, "\"code\":1,\"label\":null"));
    CHECK(hasField(s, "\"code\":12,\"label\":null"));
    CHECK(s.find("\"label\":\"") == std::string::npos);
#endif
    CHECK(has(s,"\"data\":{"));
    CHECK(hasField(s,"\"depth\":60"));
    CHECK(hasField(s,"\"magnitude\":65"));
    CHECK(hasLabel(s, "depth_label", LBL("60km", "60 km")));
    CHECK(hasLabel(s, "magnitude_label", LBL("6.5", "6.5")));
    CHECK(has(s,"\"regions\":["));
}
#endif // AZARAC_ENABLE_EEW

// _label_en は _label と別言語のラベルを併記し、両言語 ON のときだけ出る。 AZARAC_LANG_EN 単独でガードすると JA=0/EN=1 でも走り、その構成では _label が EN になり JA 前提の期待値が崩れる。
#if (AZARAC_ENABLE_EEW) && (AZARAC_LANG_JA) && (AZARAC_LANG_EN)
TEST_CASE("JSON Serialization: label_en is emitted when both languages are on") {
    Message m{};
    initMt43As(m, 1);                    // EEW
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);
    EewData* eew = mt43->getEew();
    REQUIRE(eew != nullptr);
    eew->depth = 60;
    eew->magnitude = 65;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    // _label は JA、_label_en は EN（併記）
    CHECK(hasLabel(s, "depth_label", "60km"));
    CHECK(hasLabel(s, "depth_label_en", "60 km"));
    CHECK(hasLabel(s, "magnitude_label", "6.5"));
    CHECK(hasLabel(s, "magnitude_label_en", "6.5"));
}
#endif // AZARAC_ENABLE_EEW && AZARAC_LANG_JA && AZARAC_LANG_EN

// 数量コードの境界値とセンチネルがラベルとして可視化されること（501/101 は境界超過、511/127 は不明で、生コード値では利用者が判別できない）。
#if (AZARAC_ENABLE_EEW)
// 両言語無効では LBL が "" を返すため、値の一致を見るラベル検証は意味を成さない（hasLabel はその構成で「キーが存在し null」を検証する）。値まで見るこのテストはテストごとコンパイルしない。
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
TEST_CASE("JSON Serialization: quantity labels expose bounds and sentinels") {
    Message m{};
    initMt43As(m, 1);                    // EEW
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);
    EewData* eew = mt43->getEew();
    REQUIRE(eew != nullptr);

    eew->depth = 501;      // 500km より深い（境界）
    eew->magnitude = 101;  // 10.0 より大きい（境界）
    StringPrint sp1;
    internal::JsonSerializer::serialize(m, sp1);
    CHECK(hasLabel(sp1.str(), "depth_label", LBL("500kmより深い", "Deeper than 500 km")));
    CHECK(hasLabel(sp1.str(), "magnitude_label", LBL("10.0より大きい", "Over 10.0")));
    // ラベルが空振りしていないことを生コード側でも押さえる
    CHECK(hasField(sp1.str(), "\"depth\":501"));
    CHECK(hasField(sp1.str(), "\"magnitude\":101"));

    eew->depth = 511;      // 不明（センチネル）
    eew->magnitude = 127;  // 不明（センチネル）
    StringPrint sp2;
    internal::JsonSerializer::serialize(m, sp2);
    CHECK(hasLabel(sp2.str(), "depth_label", LBL("不明", "Unknown")));
    CHECK(hasLabel(sp2.str(), "magnitude_label", LBL("不明", "Unknown")));
    CHECK(hasField(sp2.str(), "\"depth\":511"));
    CHECK(hasField(sp2.str(), "\"magnitude\":127"));

#if (AZARAC_LANG_JA) && (AZARAC_LANG_EN)
    // 併記される英語ラベルも境界/センチネルを反映すること
    eew->depth = 501;
    eew->magnitude = 127;
    StringPrint sp3;
    internal::JsonSerializer::serialize(m, sp3);
    CHECK(hasLabel(sp3.str(), "depth_label_en", "Deeper than 500 km"));
    CHECK(hasLabel(sp3.str(), "magnitude_label_en", "Unknown"));
#endif
}
#endif // (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
#endif // AZARAC_ENABLE_EEW

#if (AZARAC_ENABLE_SEISMIC)
TEST_CASE("JSON Serialization: MT=43 Seismic Intensity") {
    Message m{};
    initMt43As(m, 3);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    SeismicData* seis = mt43->getSeismic();
    REQUIRE(seis != nullptr);

    seis->count = 2;
    seis->entries[0] = {4, 13};
    seis->entries[1] = {5, 14};

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s,"\"disaster_category\":3"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("震度", "Seismic Intensity")));
    CHECK(has(s,"\"entries\":["));
    CHECK(hasField(s,"\"intensity\":4"));
    CHECK(hasLabel(s, "intensity_label", LBL("5強", "5-upper")));
    CHECK(hasField(s,"\"prefecture\":13"));
    CHECK(hasLabel(s, "prefecture_label", LBL("東京都", "Tokyo Metropolis")));
}
#endif // AZARAC_ENABLE_SEISMIC

#if (AZARAC_ENABLE_HYPOCENTER)
TEST_CASE("JSON Serialization: MT=43 Hypocenter") {
    Message m{};
    initMt43As(m, 2);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    HypocenterData* hypo = mt43->getHypocenter();
    REQUIRE(hypo != nullptr);

    hypo->depth = 40;
    hypo->magnitude = 64;
    hypo->epicenter = 791;
    hypo->notification_count = 1;
    hypo->notification[0] = 201;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":2"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("震源", "Hypocenter")));
    CHECK(has(s, "\"data\":{"));
    CHECK(hasField(s, "\"depth\":40"));
    CHECK(hasField(s, "\"magnitude\":64"));
    CHECK(hasLabel(s, "depth_label", LBL("40km", "40 km")));
    CHECK(hasLabel(s, "magnitude_label", LBL("6.4", "6.4")));
    CHECK(hasField(s, "\"epicenter\":791"));
    CHECK(hasLabel(s, "epicenter_label", LBL("日向灘", "Hyuganada Sea")));
    CHECK(has(s, "\"notifications\":["));
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
    CHECK(has(s, std::string("\"code\":201,\"label\":\"") + LBL("強い揺れに警戒してください。", "Watch out for strong tremors.") + "\""));
#else
    CHECK(hasField(s, "\"code\":201,\"label\":null"));
    CHECK(s.find("\"label\":\"") == std::string::npos);
#endif
}

#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
TEST_CASE("JSON Serialization: hypocenter quantity labels expose bounds and sentinels") {
    Message m{};
    initMt43As(m, 2);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);
    HypocenterData* hypo = mt43->getHypocenter();
    REQUIRE(hypo != nullptr);
    hypo->epicenter = 791;   // 既存テストと同じ値。epicenter_label を非空に保つ

    // depth は EEW と同じ depth_of_hypocenter テーブル。実ガードは (EEW || HYPOCENTER || NW_PAC_TSUNAMI) なので、EEW=0 構成でもここで境界とセンチネルを検証できる。
    hypo->depth = 501;       // 500km より深い
    hypo->magnitude = 126;   // 不明(8.0より大きい) — Hypocenter 専用の境界マーカー
    StringPrint sp1;
    internal::JsonSerializer::serialize(m, sp1);
    CHECK(hasField(sp1.str(), "\"depth\":501"));
    CHECK(hasLabel(sp1.str(), "depth_label", LBL("500kmより深い", "Deeper than 500 km")));
    CHECK(hasField(sp1.str(), "\"magnitude\":126"));
    CHECK(hasLabel(sp1.str(), "magnitude_label", LBL("不明(8.0より大きい)", "Unknown (Over 8.0)")));

    hypo->depth = 511;       // 不明
    hypo->magnitude = 127;   // 不明
    StringPrint sp2;
    internal::JsonSerializer::serialize(m, sp2);
    CHECK(hasField(sp2.str(), "\"depth\":511"));
    CHECK(hasLabel(sp2.str(), "depth_label", LBL("不明", "Unknown")));
    CHECK(hasField(sp2.str(), "\"magnitude\":127"));
    CHECK(hasLabel(sp2.str(), "magnitude_label", LBL("不明", "Unknown")));
}
#endif // (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
#endif // AZARAC_ENABLE_HYPOCENTER

#if (AZARAC_ENABLE_TSUNAMI)
TEST_CASE("JSON Serialization: MT=43 Tsunami") {
    Message m{};
    initMt43As(m, 5);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    TsunamiData* tsunami = mt43->getTsunami();
    REQUIRE(tsunami != nullptr);

    tsunami->warning_code = 3;
    tsunami->count = 4;
    tsunami->entries[0].region_code = 65;
    tsunami->entries[0].height_code = 4;   // 3 < h ≤ 5
    tsunami->entries[1].region_code = 66;
    tsunami->entries[1].height_code = 2;   // 0.2 < h ≤ 1
    tsunami->entries[2].region_code = 67;
    tsunami->entries[2].height_code = 1;   // h < 0.2（下端なし）
    tsunami->entries[3].region_code = 68;
    tsunami->entries[3].height_code = 13;  // 該当情報なし（境界なし）

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":5"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("津波", "Tsunami")));
    CHECK(has(s, "\"data\":{"));
    CHECK(hasField(s, "\"warning_code\":3"));
    CHECK(hasLabel(s, "warning_code_label", LBL("津波警報", "Tsunami Warning")));
    CHECK(has(s, "\"entries\":["));
    CHECK(hasField(s, "\"region\":65"));
    CHECK(hasField(s, "\"height\":4"));
    CHECK(hasLabel(s, "height_label", LBL("5m", "5 m")));
    // 高さコードは範囲（下端は開・上端は閉）。境界は azarashi の PROFILES と同じ m 単位。
    CHECK(hasField(s, "\"height_lower_m\":3.0,\"height_upper_m\":5.0"));
    CHECK(hasField(s, "\"height_lower_m\":0.2,\"height_upper_m\":1.0"));
    // 片側だけ無い区分と、境界を持たないセンチネル
    CHECK(hasField(s, "\"height_lower_m\":null,\"height_upper_m\":0.2"));
    CHECK(hasField(s, "\"height_lower_m\":null,\"height_upper_m\":null"));
}

// 高さコード → 境界の全数。コードごとに 1 通組んで区分の取り違えを落とす（境界は 10 分の 1 m の整数を wf_deg で出すので、値の対応が崩れるとここで落ちる）。
TEST_CASE("JSON Serialization: MT=43 Tsunami height bounds (全コード)") {
    static const struct { uint16_t code; const char* bounds; } cases[] = {
        {1,  "\"height_lower_m\":null,\"height_upper_m\":0.2"},   // h < 0.2
        {2,  "\"height_lower_m\":0.2,\"height_upper_m\":1.0"},
        {3,  "\"height_lower_m\":1.0,\"height_upper_m\":3.0"},
        {4,  "\"height_lower_m\":3.0,\"height_upper_m\":5.0"},
        {5,  "\"height_lower_m\":5.0,\"height_upper_m\":10.0"},
        {6,  "\"height_lower_m\":10.0,\"height_upper_m\":null"},
        {13, "\"height_lower_m\":null,\"height_upper_m\":null"},  // 該当情報なし
    };
    for (const auto& c : cases) {
        Message m{};
        initMt43As(m, 5);
        TsunamiData* t = m.getMt43()->getTsunami();
        REQUIRE(t != nullptr);
        t->count = 1;
        t->entries[0].region_code = 65;
        t->entries[0].height_code = c.code;

        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        INFO("height_code ", c.code);
        CHECK(hasField(sp.str(), c.bounds));
    }
}
#endif // AZARAC_ENABLE_TSUNAMI

#if (AZARAC_ENABLE_NANKAI)
TEST_CASE("JSON Serialization: MT=43 Nankai Trough") {
    Message m{};
    initMt43As(m, 4);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    NankaiData* nankai = mt43->getNankai();
    REQUIRE(nankai != nullptr);

    nankai->info_code = 1;
    nankai->page = 2;
    nankai->total_page = 3;
    nankai->text[0] = 'T';
    nankai->text[1] = 'e';
    nankai->text[2] = 's';
    nankai->text[3] = 't';

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":4"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("南海トラフ地震", "Nankai Trough Earthquake")));
    CHECK(has(s, "\"data\":{"));
    CHECK(hasField(s, "\"info_code\":1"));
    // 日本語専用の表（azarashi に EN 版が無い）なので、JA 無効の構成では表ごと無くて null になる。
#if (AZARAC_LANG_JA)
    CHECK(hasField(s, "\"info_code_label\":\"調査中A（監視領域内でマグニチュード6.8以上の地震が発生したことにより、臨時に「南海トラフ沿いの地震に関する評価検討会」を開催）\""));
#else
    CHECK(hasField(s, "\"info_code_label\":null"));
#endif
    CHECK(hasField(s, "\"page\":2"));
    CHECK(hasField(s, "\"total_page\":3"));
}
#endif // AZARAC_ENABLE_NANKAI

#if (AZARAC_ENABLE_NW_PAC_TSUNAMI)
TEST_CASE("JSON Serialization: MT=43 NW Pacific Tsunami") {
    Message m{};
    initMt43As(m, 6);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    NwPacTsunamiData* nw_pac = mt43->getNwPac();
    REQUIRE(nw_pac != nullptr);

    nw_pac->potential = 2;
    nw_pac->count = 2;
    nw_pac->entries[0].region_code = 1;
    nw_pac->entries[0].height_code = 3;   // 3m~5m
    nw_pac->entries[1].region_code = 2;
    nw_pac->entries[1].height_code = 508; // More than 10m（上端なし）

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":6"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("北西太平洋津波", "Northwest Pacific Tsunami")));
    CHECK(has(s, "\"data\":{"));
    CHECK(hasField(s, "\"potential\":2"));
    CHECK(hasField(s, "\"potential_label\":\"There is a Possibility of a Destructive Regional Tsunami\""));
    CHECK(has(s, "\"entries\":["));
    CHECK(hasField(s, "\"height_label\":\"3m~5m\""));
    // 北西太平洋も同じキー・同じ m 単位で境界を出す（508 は上端なし）
    CHECK(hasField(s, "\"height_lower_m\":3.0,\"height_upper_m\":5.0"));
    CHECK(hasField(s, "\"height_lower_m\":10.0,\"height_upper_m\":null"));
    // coastal_region_en の疎キーテーブル（code 1 → Ust-Kamchatsk）
    CHECK(hasField(s, "\"region\":1,\"region_label\":\"Ust-Kamchatsk (East Coasts of Kamchatka Peninsula)\""));
}

// 到着時刻が未解決になるコードは arrival_time を null にし、状態を arrival_status で出す。
// （Print の出し分けなので、値をそのまま書くと JSON の型が変わってしまう。）
TEST_CASE("JSON Serialization: MT=43 NW Pacific Tsunami 未解決の到着時刻") {
    Message m{};
    initMt43As(m, 6);
    NwPacTsunamiData* nw = m.getMt43()->getNwPac();
    REQUIRE(nw != nullptr);

    nw->potential = 2;
    nw->count = 3;
    // hour=31, min=63 → 到着済み/不明
    nw->entries[0].region_code = 1;
    nw->entries[0].height_code = 3;
    nw->entries[0].arrival_time_raw = static_cast<uint16_t>((31u << 6) | 63u);
    // hour=24 は範囲外 → 未認識コード
    nw->entries[1].region_code = 2;
    nw->entries[1].height_code = 3;
    nw->entries[1].arrival_time_raw = static_cast<uint16_t>(24u << 6);
    // 通常時刻は今までどおりオブジェクトで出る（対象行）
    nw->entries[2].region_code = 1;
    nw->entries[2].height_code = 1;
    nw->entries[2].arrival_time_raw = static_cast<uint16_t>((7u << 6) | 40u);

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"arrival_status\":\"arrived_or_unknown\""));
    CHECK(hasField(s, "\"arrival_status\":\"unrecognized_code\""));
    CHECK(has(s, "\"arrival_time\":null"));
    CHECK_FALSE(has(s, "\"arrival_status\":\"arrival_estimated\""));
}

// 表に無い高さコード（北西太平洋）は両端 null になる（NW-PAC の default 分岐）。
TEST_CASE("JSON Serialization: MT=43 NW Pacific Tsunami 表に無い高さコード") {
    Message m{};
    initMt43As(m, 6);
    NwPacTsunamiData* nw = m.getMt43()->getNwPac();
    REQUIRE(nw != nullptr);
    nw->potential = 2;
    nw->count = 1;
    nw->entries[0].region_code = 1;
    nw->entries[0].height_code = 7;   // 仕様表に無いコード

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    CHECK(hasField(sp.str(), "\"height_lower_m\":null,\"height_upper_m\":null"));
}

// 北西太平洋も全コード（508 は上端なし）。
TEST_CASE("JSON Serialization: MT=43 NW Pacific Tsunami height bounds (全コード)") {
    static const struct { uint16_t code; const char* bounds; } cases[] = {
        {1,   "\"height_lower_m\":0.3,\"height_upper_m\":1.0"},
        {2,   "\"height_lower_m\":1.0,\"height_upper_m\":3.0"},
        {3,   "\"height_lower_m\":3.0,\"height_upper_m\":5.0"},
        {4,   "\"height_lower_m\":5.0,\"height_upper_m\":10.0"},
        {508, "\"height_lower_m\":10.0,\"height_upper_m\":null"},  // 10m 超
    };
    for (const auto& c : cases) {
        Message m{};
        initMt43As(m, 6);
        NwPacTsunamiData* nw = m.getMt43()->getNwPac();
        REQUIRE(nw != nullptr);
        nw->potential = 2;
        nw->count = 1;
        nw->entries[0].region_code = 1;
        nw->entries[0].height_code = c.code;

        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        INFO("height_code ", c.code);
        CHECK(hasField(sp.str(), c.bounds));
    }
}
#endif // AZARAC_ENABLE_NW_PAC_TSUNAMI

#if (AZARAC_ENABLE_VOLCANO)
TEST_CASE("JSON Serialization: MT=43 Volcano") {
    Message m{};
    initMt43As(m, 8);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    VolcanoData* vol = mt43->getVolcano();
    REQUIRE(vol != nullptr);

    vol->warning_code = 52;
    vol->volcano_name = 503;
    vol->ambiguity = 5;   // 近似時刻（日）— 表に存在するコードで引く
    vol->lg_count = 1;
    vol->local_govs[0] = 4600000;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":8"));
    // dc=8 は火山（疎キーテーブルで降灰と取り違えないこと）
    CHECK(hasLabel(s, "disaster_category_label", LBL("火山", "Volcano")));
    CHECK(has(s, "\"data\":{"));
    // 言語非依存表（JA 兄弟なし）なので _label_en は出ず、常に同じ英語ラベル
    CHECK(hasField(s, "\"ambiguity\":5"));
    CHECK(hasField(s, "\"ambiguity_label\":\"Approximate time (day)\""));
    CHECK_FALSE(has(s, "ambiguity_label_en"));
    CHECK(hasField(s, "\"warning_code\":52"));
    CHECK(hasLabel(s, "warning_code_label", LBL("噴火", "Volcanic eruptions")));
    CHECK(hasField(s, "\"volcano_name\":503"));
    CHECK(hasLabel(s, "volcano_name_label", LBL("阿蘇山", "Asosan")));
    CHECK(has(s, "\"local_govs\":[{\"code\":4600000,\"label\":"));
}
#endif // AZARAC_ENABLE_VOLCANO

#if (AZARAC_ENABLE_ASH_FALL)
TEST_CASE("JSON Serialization: MT=43 Ash Fall") {
    Message m{};
    initMt43As(m, 9);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    AshFallData* ash = mt43->getAshFall();
    REQUIRE(ash != nullptr);

    ash->warning_type = 1;
    ash->volcano_name = 503;
    ash->count = 2;
    ash->entries_time[0] = 3;
    ash->entries_code[0] = 2;
    ash->entries_lg[0] = 1100000;
    ash->entries_time[1] = 6;
    ash->entries_code[1] = 5;
    ash->entries_lg[1] = 1200000;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":9"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("降灰", "Ash Fall")));
    CHECK(has(s, "\"data\":{"));
    CHECK(hasField(s, "\"warning_type\":1"));
    CHECK(hasLabel(s, "warning_type_label", LBL("速報", "Preliminary")));
    CHECK(hasField(s, "\"volcano_name\":503"));
    CHECK(hasLabel(s, "volcano_name_label", LBL("阿蘇山", "Asosan")));
    CHECK(has(s, "\"entries\":["));
    CHECK(hasField(s, "\"arrival_time_code\":3"));
    CHECK(hasLabel(s, "arrival_time_label", LBL("3時間", "3 hours")));
    CHECK(s.find("arrival_hour") == std::string::npos);
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
    CHECK(has(s, std::string("\"warning_code\":2,\"warning_code_label\":\"") + LBL("やや多量の降灰", "Moderate ash fall") + "\""));
#else
    CHECK(hasField(s, "\"warning_code\":2,\"warning_code_label\":null"));
    CHECK(hasField(s, "\"local_gov\":1100000,\"local_gov_label\":null"));
    CHECK(hasField(s, "\"local_gov\":1200000,\"local_gov_label\":null"));
#endif
    CHECK(has(s, "\"local_gov\":1100000,\"local_gov_label\":"));
    CHECK(has(s, "\"local_gov\":1200000,\"local_gov_label\":"));
}
#endif // AZARAC_ENABLE_ASH_FALL

#if (AZARAC_ENABLE_WEATHER)
TEST_CASE("JSON Serialization: MT=43 Weather") {
    Message m{};
    initMt43As(m, 10);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    WeatherData* wx = mt43->getWeather();
    REQUIRE(wx != nullptr);

    wx->warning_state = 1;
    wx->count = 3;
    wx->entries[0].sub_category = 2;
    wx->entries[0].region_code = 11000;
    wx->entries[1].sub_category = 3;
    wx->entries[1].region_code = 12000;
    wx->entries[2].sub_category = 7;
    wx->entries[2].region_code = 13000;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":10"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("気象", "Weather")));
    CHECK(has(s, "\"data\":{"));
    CHECK(hasField(s, "\"warning_state\":1"));
    CHECK(hasLabel(s, "warning_state_label", LBL("発表", "Announcement")));
    CHECK(has(s, "\"entries\":["));
    CHECK(hasField(s, "\"sub_category\":2"));
    CHECK(hasLabel(s, "sub_category_label", LBL("大雨特別警報", "Heavy Rain Emergency Warning")));
    CHECK(hasField(s, "\"region\":11000"));
    CHECK(hasLabel(s, "region_label", LBL("宗谷地方", "Soya Region")));
}
#endif // AZARAC_ENABLE_WEATHER

#if (AZARAC_ENABLE_FLOOD)
TEST_CASE("JSON Serialization: MT=43 Flood") {
    Message m{};
    initMt43As(m, 11);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    FloodData* flood = mt43->getFlood();
    REQUIRE(flood != nullptr);

    flood->count = 2;
    flood->entries[0].warning_level = 3;
    flood->entries[0].region_code = 1234567ULL;
    flood->entries[1].warning_level = 4;
    flood->entries[1].region_code = 890ULL;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":11"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("洪水", "Flood")));
    CHECK(has(s, "\"data\":{"));
    CHECK(has(s, "\"entries\":["));
    CHECK(hasField(s, "\"warning_level\":3"));
    CHECK(hasLabel(s, "warning_level_label", LBL("氾濫危険情報", "Information on potential flood hazards")));
    // 64 bit の予報区コードが切り捨てられないこと（1234567 は表外なのでラベルは null）。
    CHECK(hasField(s, "\"region\":1234567"));
    CHECK(hasField(s, "\"region\":890"));
}
#endif // AZARAC_ENABLE_FLOOD

#if (AZARAC_ENABLE_TYPHOON)
TEST_CASE("JSON Serialization: MT=43 Typhoon") {
    Message m{};
    initMt43As(m, 12);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    TyphoonData* typh = mt43->getTyphoon();
    REQUIRE(typh != nullptr);

    typh->number = 21;
    typh->scale = 3;
    typh->intensity = 2;
    typh->pressure = 980;
    typh->max_wind = 35;
    typh->max_gust = 50;
    typh->elapsed = 24;
    typh->coords.lat_ns = 0;
    typh->coords.lat_deg = 25;
    typh->coords.lon_ew = 0;
    typh->coords.lon_deg = 130;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":12"));
    CHECK(hasLabel(s, "disaster_category_label", LBL("台風", "Typhoon")));
    CHECK(has(s, "\"data\":{"));
    // writeLatLon の全フィールドを固定する（座標が 0 になっても気づけるように）。
    CHECK(has(s, "\"coords\":{\"lat_ns\":0,\"lat_d\":25,\"lat_min\":0,\"lat_sec\":0,"
                 "\"lon_ew\":0,\"lon_d\":130,\"lon_min\":0,\"lon_sec\":0}"));
    CHECK(hasField(s, "\"number\":21"));
    CHECK(hasLabel(s, "number_label", LBL("21号", "No. 21")));
    CHECK(hasField(s, "\"scale\":3"));
    CHECK(hasField(s, "\"intensity\":2"));
    CHECK(hasLabel(s, "intensity_label", LBL("非常に強い", "Very Strong")));
    CHECK(hasField(s, "\"pressure\":980"));
    CHECK(hasLabel(s, "pressure_label", LBL("980hPa", "980 hPa")));
    CHECK(hasField(s, "\"max_wind\":35"));
    CHECK(hasLabel(s, "max_wind_label", LBL("35m/s", "35 m/s")));
    CHECK(hasField(s, "\"max_gust\":50"));
    CHECK(hasLabel(s, "max_gust_label", LBL("50m/s", "50 m/s")));
    CHECK(hasField(s, "\"elapsed\":24"));
    CHECK(hasLabel(s, "elapsed_label", LBL("24時間後", "24 hours ahead")));

#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
    // max_gust 0 は「突風なし/不明」のセンチネル。生コード 0 では意味が取れない
    typh->max_gust = 0;
    StringPrint sp0;
    internal::JsonSerializer::serialize(m, sp0);
    CHECK(hasField(sp0.str(), "\"max_gust\":0"));
    CHECK(hasLabel(sp0.str(), "max_gust_label", LBL("不明", "Unknown")));
#endif
}
#endif // AZARAC_ENABLE_TYPHOON

#if (AZARAC_ENABLE_MARINE)
TEST_CASE("JSON Serialization: MT=43 Marine") {
    Message m{};
    initMt43As(m, 14);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    MarineData* marine = mt43->getMarine();
    REQUIRE(marine != nullptr);

    marine->count = 2;
    marine->entries[0].warning_code = 19;
    marine->entries[0].region_code = 100;
    marine->entries[1].warning_code = 20;
    marine->entries[1].region_code = 200;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"disaster_category\":14"));
    // dc=14 は海上（疎キーテーブルの上限側。配列索引なら範囲外で空になる）
    CHECK(hasLabel(s, "disaster_category_label", LBL("海上", "Marine")));
    CHECK(has(s, "\"data\":{"));
    CHECK(has(s, "\"entries\":["));
    CHECK(hasField(s, "\"warning_code\":19"));
    CHECK(hasField(s, "\"region\":100"));
    // 疎キー negative: marine warning code 19 は未定義→null, 20 → 海上風警報
    CHECK(hasField(s, "\"warning_code\":19,\"warning_code_label\":null"));
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
    CHECK(has(s, std::string("\"warning_code\":20,\"warning_code_label\":\"") + LBL("海上風警報", "Wind Warning") + "\""));
#else
    // warning_code 19 は未定義で常に null。キーだけの検索では 19 の null を拾ってしまうためコード付きで検証する。
    CHECK(hasField(s, "\"warning_code\":20,\"warning_code_label\":null"));
#endif
}
#endif // AZARAC_ENABLE_MARINE

// JSON エスケープ文字テスト (json_serialization.md #1)

TEST_CASE("JSON Serialization: Escape characters in writeStr") {
    SUBCASE("Double quote") {
        StringPrint sp;
        internal::writeStr(sp, std::string_view("test\"value"));
        const auto& s = sp.str();
        CHECK(s == "\"test\\\"value\"");
    }
    SUBCASE("Backslash") {
        StringPrint sp;
        internal::writeStr(sp, std::string_view("back\\slash"));
        const auto& s = sp.str();
        CHECK(s == "\"back\\\\slash\"");
    }
    SUBCASE("Newline") {
        StringPrint sp;
        internal::writeStr(sp, std::string_view("line1\nline2"));
        const auto& s = sp.str();
        CHECK(s == "\"line1\\nline2\"");
    }
    SUBCASE("Carriage return") {
        StringPrint sp;
        internal::writeStr(sp, std::string_view("cr\rhere"));
        const auto& s = sp.str();
        CHECK(s == "\"cr\\rhere\"");
    }
    SUBCASE("Tab") {
        StringPrint sp;
        internal::writeStr(sp, std::string_view("tab\there"));
        const auto& s = sp.str();
        CHECK(s == "\"tab\\there\"");
    }
    SUBCASE("Backspace") {
        StringPrint sp;
        internal::writeStr(sp, std::string_view("bs\bhere"));
        const auto& s = sp.str();
        CHECK(s == "\"bs\\bhere\"");
    }
    SUBCASE("Form feed") {
        StringPrint sp;
        internal::writeStr(sp, std::string_view("ff\fhere"));
        const auto& s = sp.str();
        CHECK(s == "\"ff\\fhere\"");
    }
    SUBCASE("Control character (0x01)") {
        StringPrint sp;
        std::string ctrl = std::string("ctrl") + '\x01' + "here";
        internal::writeStr(sp, std::string_view(ctrl));
        const auto& s = sp.str();
        CHECK(s == "\"ctrl\\u0001here\"");
    }
    SUBCASE("UTF-8 bytes pass through") {
        StringPrint sp;
        // Japanese UTF-8: こんにちは
        internal::writeStr(sp, std::string_view("\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF"));
        const auto& s = sp.str();
        CHECK(s == "\"\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF\"");
    }
}

// MT=43 report_time JSON 出力テスト (json_serialization.md #2)

#if (AZARAC_ENABLE_EEW)
TEST_CASE("JSON Serialization: MT=43 report_time output") {
    Message m{};
    m.msg_type = 43;
    m.initPayload<Mt43Data>();
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);
    mt43->disaster_category = 1;

    mt43->event_time.month = 1;
    mt43->event_time.day = 1;
    mt43->event_time.hour = 0;
    mt43->event_time.minute = 0;
    mt43->event_time.unix_time = 1704067200;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(has(s, "\"report_time\":"));
    CHECK(hasField(s, "\"month\":1"));
    CHECK(hasField(s, "\"day\":1"));
    CHECK(hasField(s, "\"hour\":0"));
    CHECK(hasField(s, "\"min\":0"));
    CHECK(hasField(s, "\"unix\":1704067200"));
}
#endif // AZARAC_ENABLE_EEW

// MT=44 onset_time JSON 出力テスト (json_serialization.md #3)

#if (AZARAC_ENABLE_DCX_CAMF)
TEST_CASE("JSON Serialization: MT=44 onset_time output") {
    Message m{};
    m.svid = 193; m.crc24 = 0xABCDEF;
    initMt44(m);
    Mt44Data* mt44 = m.getMt44();
    REQUIRE(mt44 != nullptr);

    mt44->service_kind = Mt44ServiceKind::LAlert;
    mt44->is_null_message = false;
    mt44->ex_kind = ExtendedKind::LAlertOrLocal;
    mt44->camf.a1 = 1; mt44->camf.a2 = 111; mt44->camf.a3 = 1;
    mt44->camf.a4 = 10; mt44->camf.a5 = 3; mt44->camf.a8 = 4;
    mt44->camf.a6 = 0; mt44->camf.a7 = 1;
    mt44->ex.ex_lalert_local.ex1 = 1100;
    mt44->ex.ex_lalert_local.vn = 1;
    mt44->sd.sdmt = 0; mt44->sd.sdm = 0x1FF;

    mt44->onset_time.month = 3;
    mt44->onset_time.day = 15;
    mt44->onset_time.hour = 14;
    mt44->onset_time.minute = 30;
    mt44->onset_time.unix_time = 1710508200;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(has(s, "\"onset_time\":"));
    CHECK(hasField(s, "\"month\":3"));
    CHECK(hasField(s, "\"day\":15"));
    CHECK(hasField(s, "\"hour\":14"));
    CHECK(hasField(s, "\"min\":30"));
    CHECK(hasField(s, "\"unix\":1710508200"));
}
#endif // AZARAC_ENABLE_DCX_CAMF

// MT=44 sd_sdmt=1 テスト (json_serialization.md #4)

#if (AZARAC_ENABLE_DCX_CAMF)
TEST_CASE("JSON Serialization: MT=44 sd_sdmt=1 output") {
    Message m{};
    m.svid = 193; m.crc24 = 0xABCDEF;
    initMt44(m);
    Mt44Data* mt44 = m.getMt44();
    REQUIRE(mt44 != nullptr);

    mt44->service_kind = Mt44ServiceKind::LAlert;
    mt44->is_null_message = false;
    mt44->ex_kind = ExtendedKind::LAlertOrLocal;
    mt44->camf.a1 = 1; mt44->camf.a2 = 111; mt44->camf.a3 = 1;
    mt44->camf.a4 = 10; mt44->camf.a5 = 3; mt44->camf.a8 = 4;
    mt44->ex.ex_lalert_local.ex1 = 1100;
    mt44->ex.ex_lalert_local.vn = 1;
    mt44->sd.sdmt = 1;
    mt44->sd.sdm = 0x1FF;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"sd_sdmt\":1"));
}
#endif // AZARAC_ENABLE_DCX_CAMF

// MT=44 a6/a8/a9/a10/a11=0 テスト (json_serialization.md #5)

#if (AZARAC_ENABLE_DCX_CAMF)
TEST_CASE("JSON Serialization: MT=44 zero-value fields output") {
    Message m{};
    m.svid = 193; m.crc24 = 0xABCDEF;
    initMt44(m);
    Mt44Data* mt44 = m.getMt44();
    REQUIRE(mt44 != nullptr);

    mt44->service_kind = Mt44ServiceKind::LAlert;
    mt44->is_null_message = false;
    mt44->ex_kind = ExtendedKind::LAlertOrLocal;
    mt44->camf.a1 = 1; mt44->camf.a2 = 111; mt44->camf.a3 = 1;
    mt44->camf.a4 = 10; mt44->camf.a5 = 3;
    mt44->camf.a6 = 0;
    mt44->camf.a7 = 1;
    mt44->camf.a8 = 0;
    mt44->camf.a9 = 0;
    mt44->camf.a10 = 0;
    mt44->camf.a11 = 0;
    mt44->ex.ex_lalert_local.ex1 = 1100;
    mt44->ex.ex_lalert_local.vn = 1;
    mt44->sd.sdmt = 0; mt44->sd.sdm = 0x1FF;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"a6_onset_week\":0"));
    CHECK(hasField(s, "\"a8_duration\":0"));
    CHECK(hasField(s, "\"a9_type_of_library\":0"));
    CHECK(hasField(s, "\"a10_library_version\":0"));
    CHECK(hasField(s, "\"a11_guidance\":0"));
}

// a11=0 は「定義済みの空ラベル」であって欠落ではない（AVR と非AVRは同じ結果でなければならない）。
// v2 の 3 値規則では `""` = 表に当たりラベルが空、`null` = 表に無い。
// 区別は test_definition_labels.cpp の lookup 検査が担い、ここは JSON 出力の回帰ガード。
TEST_CASE("JSON Serialization: A11 guidance library selection") {
    const char* const listA1 =
        "You are in the danger zone, leave the area immediately. "
        "Listen to radio or media for directions and information.";
    const char* const listB1 =
        "Check with the weather services and local authorities for additional information";

    struct Case {
        uint8_t a9;
        uint16_t a2;
        uint16_t a11;
        const char* label;   // nullptr = null
        const char* listB;   // nullptr = null
        bool international;
        const char* name;
    };
    const Case cases[] = {
        {0, 111, 1,  "",     listB1, true,  "international List B only"},
        {0, 111, 33, listA1, listB1, true,  "international both lists"},
        {0, 111, 61, listA1, nullptr, true, "international List B undefined"},
        {0, 111, 0,  "",     "",      true, "international empty labels"},
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
        {1, 111, 0,  LBL("指示なし", "No instruction"), nullptr, false, "Japan empty code"},
#else
        // ラベル表が無い構成では a11=0 でもラベルは解決せず null になる。
        {1, 111, 0,  nullptr, nullptr, false, "Japan empty code"},
#endif
        {1, 71,  1,  nullptr, nullptr, false, "outside Japan has no library"},
    };

    for (const Case& c : cases) {
        INFO(c.name, " a9=", static_cast<int>(c.a9), " a2=", c.a2,
             " a11=", c.a11);
        Message m{};
        m.svid = 193; m.crc24 = 0xABCDEF;
        initMt44(m);
        Mt44Data* mt44 = m.getMt44();
        REQUIRE(mt44 != nullptr);

        mt44->service_kind = (c.a2 == 111) ? Mt44ServiceKind::LAlert
                                          : Mt44ServiceKind::OutsideJapan;
        mt44->is_null_message = false;
        mt44->ex_kind = (c.a2 == 111) ? ExtendedKind::LAlertOrLocal
                                      : ExtendedKind::OutsideJapan;
        mt44->camf.a1 = 1; mt44->camf.a2 = c.a2; mt44->camf.a3 = 1;
        mt44->camf.a4 = 10; mt44->camf.a5 = 3;
        mt44->camf.a6 = 1; mt44->camf.a7 = 1; mt44->camf.a8 = 1;
        mt44->camf.a9 = c.a9;
        mt44->camf.a10 = 1;
        mt44->camf.a11 = c.a11;
        mt44->ex.ex_lalert_local.ex1 = 1100;
        mt44->ex.ex_lalert_local.vn = 1;
        mt44->sd.sdmt = 0; mt44->sd.sdm = 0x1FF;

        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        const std::string s = sp.str();

        auto checkGuidance = [&](const char* key, const char* expected) {
            if (expected == nullptr) {
                CHECK(hasField(s, std::string("\"") + key + "\":null"));
            } else {
                CHECK(hasField(s, std::string("\"") + key + "\":\"" + expected + "\""));
            }
        };
        checkGuidance("a11_guidance_label", c.label);
        checkGuidance("a11_guidance_list_b_label", c.listB);

        if (c.international) {
            CHECK_FALSE(has(s, "a11_guidance_label_en"));
            CHECK_FALSE(has(s, "a11_guidance_list_b_label_en"));
        }
        if (c.a9 == 1 && c.a2 != 111) {
            CHECK_FALSE(has(s, "You are in the danger zone"));
        }
    }
}

// 実データ (J-Alert, a2=111 / a9=1 / a10=0 / a11=136) で国/地域 library の日本語ラベルが出る。
TEST_CASE("JSON Serialization: real J-Alert resolves the A11 country library label") {
    Message msg{};
    REQUIRE(decodeNmea(
        "$QZQSM,55,53B0840DE3E208FD208800000000000000001FFFFFFFFFFFC0000011BFAF780*79", msg));
    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->camf.a2 == 111);
    CHECK(mt44->camf.a9 == 1);
    CHECK(mt44->camf.a11 == 136);

    StringPrint sp;
    internal::JsonSerializer::serialize(msg, sp);
    const auto& s = sp.str();
    CHECK(hasLabel(s, "a11_guidance_label",
                   LBL("これは、Jアラートのテストです。",
                       "This is a test message for J-Alert.")));
    CHECK(hasField(s, "\"a11_guidance_list_b_label\":null"));
#if (AZARAC_LANG_JA) && (AZARAC_LANG_EN)
    CHECK(hasLabel(s, "a11_guidance_label_en", "This is a test message for J-Alert."));
#endif
}
#endif // AZARAC_ENABLE_DCX_CAMF

// MT=43 event_time 未解決 (report_unix=0) テスト (json_serialization.md #6)

#if (AZARAC_ENABLE_EEW)
TEST_CASE("JSON Serialization: MT=43 unix_time=0 output") {
    Message m{};
    m.msg_type = 43;
    m.initPayload<Mt43Data>();
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);
    mt43->disaster_category = 1;

    mt43->event_time.month = 0;
    mt43->event_time.day = 0;
    mt43->event_time.hour = 0;
    mt43->event_time.minute = 0;
    mt43->event_time.unix_time = 0;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(hasField(s, "\"unix\":null"));
}
#endif // AZARAC_ENABLE_EEW

// Nankai 集約後 text_utf8 出力テスト (integration_e2e.md #2)

#if (AZARAC_ENABLE_NANKAI)
TEST_CASE("JSON Serialization: Nankai aggregated text_utf8 output") {
    Message m{};
    initMt43As(m, 4);  // Nankai
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    NankaiData* nankai = mt43->getNankai();
    REQUIRE(nankai != nullptr);

    nankai->is_aggregated = true;
    const char* aggregated = "南海トラフ地震に関する情報";
    nankai->aggregated_len = strlen(aggregated);
    nankai->aggregated_text_ptr = aggregated;

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(s.find("\"text_utf8\":") != std::string::npos);
    CHECK(s.find("\"text_hex\"") == std::string::npos);
    CHECK(has(s, aggregated));
    // truncated は既定 false。集約済みでも打ち切られていなければ 0。
    CHECK(hasField(s, "\"truncated\":false"));
}
#endif // AZARAC_ENABLE_NANKAI

#if (AZARAC_ENABLE_WEATHER) && (AZARAC_ENABLE_VOLCANO)
TEST_CASE("JSON Serialization: MT=43 category without its payload is unsupported") {
    // disaster_category と payload の型が食い違う（防御経路）: serializer は false を返し、
    // 呼び出し側は data の代わりに note を出す。
    Message m{};
    m.msg_type = 43;
    m.initPayload<Mt43Data>();
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);
    mt43->initAs<VolcanoData>();
    mt43->disaster_category = 10;      // Weather を名乗るが payload は Volcano
    REQUIRE(mt43->getWeather() == nullptr);

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const std::string& s = sp.str();
    CHECK(has(s, "\"data\":{"));
    CHECK(has(s, "\"note\":\"unsupported_category\""));
}
#endif

#if (AZARAC_ENABLE_NANKAI)
TEST_CASE("JSON Serialization: Nankai incomplete text_hex output") {
    Message m{};
    initMt43As(m, 4);  // Nankai
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    NankaiData* nankai = mt43->getNankai();
    REQUIRE(nankai != nullptr);

    nankai->is_aggregated = false;
    nankai->page = 3;
    nankai->total_page = 27;
    const uint8_t known[18] = {0x00, 0x0A, 0xA5, 0xFF, 0x10, 0x2F, 0x30, 0x4B, 0x50,
                               0x6D, 0x70, 0x8E, 0x90, 0xAB, 0xB0, 0xCD, 0xD0, 0xEF};
    // known と text はどちらも 18 バイトで、コピー長は sizeof(known) に固定される。
    memcpy(nankai->text, known, sizeof(known));  // nosemgrep

    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    const auto& s = sp.str();

    CHECK(has(s, "\"text_hex\":[\"00\",\"0A\",\"A5\",\"FF\",\"10\",\"2F\",\"30\",\"4B\","
                 "\"50\",\"6D\",\"70\",\"8E\",\"90\",\"AB\",\"B0\",\"CD\",\"D0\",\"EF\"]"));
    CHECK(s.find("\"text_utf8\"") == std::string::npos);
    CHECK(hasField(s, "\"page\":3"));
    CHECK(hasField(s, "\"total_page\":27"));
}
#endif // AZARAC_ENABLE_NANKAI

// JsonWriter 個別関数テスト

TEST_CASE("JsonWriter: writeHex exact") {
    StringPrint sp;
    internal::writeHex(sp, 0x00);
    internal::writeHex(sp, 0x0A);
    internal::writeHex(sp, 0xA5);
    internal::writeHex(sp, 0xFF);
    CHECK(sp.str() == "\"00\"\"0A\"\"A5\"\"FF\"");
}

TEST_CASE("wf_deg: negative values keep the sign") {
    StringPrint sp;
    internal::wf_deg(sp, AZARAC_KEY("k"), 1000000, -156250, false);
    CHECK(sp.str() == "\"k\":-0.156250,");

    StringPrint sp2;
    internal::wf_deg(sp2, AZARAC_KEY("k"), 1000000, -1, true);
    CHECK(sp2.str() == "\"k\":-0.000001");

    StringPrint sp3;
    internal::wf_deg(sp3, AZARAC_KEY("k"), 1000000, 0, true);
    CHECK(sp3.str() == "\"k\":0.000000");
}

TEST_CASE("wf_u64 出力") {
    StringPrint sp;

    // 最小値: 0
    internal::wf_u64(sp, AZARAC_KEY("zero"), 0ULL, true);
    CHECK(sp.str() == "\"zero\":0");

    // 最大値
    sp = StringPrint{};
    internal::wf_u64(sp, AZARAC_KEY("max"), 18446744073709551615ULL, false);
    CHECK(sp.str() == "\"max\":18446744073709551615,");

    // 中間値: last=true でカンマなし
    sp = StringPrint{};
    internal::wf_u64(sp, AZARAC_KEY("val"), 12345678901234ULL, true);
    CHECK(sp.str() == "\"val\":12345678901234");

    // last=false でカンマあり
    sp = StringPrint{};
    internal::wf_u64(sp, AZARAC_KEY("a"), 1ULL, false);
    CHECK(sp.str() == "\"a\":1,");
}

// v3 スキーマ (schema_version: 3)

TEST_CASE("writeOptStr: nullopt は null、空文字列は \"\"") {
    StringPrint sp;
    internal::writeOptStr(sp, std::nullopt);
    CHECK(sp.str() == "null");

    StringPrint sp2;
    internal::writeOptStr(sp2, std::optional<std::string_view>(std::string_view{"", 0}));
    CHECK(sp2.str() == "\"\"");
}

TEST_CASE("JSON v3: header and data layout") {
#if (AZARAC_ENABLE_TSUNAMI)
    // MT43: ルートに DCR の報告ヘッダ、本文は data
    {
        Message m{};
        m.svid = 186;
        m.crc24 = 0x00A6C5B8;
        initMt43As(m, 5);
        Mt43Data* mt43 = m.getMt43();
        REQUIRE(mt43 != nullptr);
        mt43->version = 1;

        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        const auto& s = sp.str();

        CHECK(s.rfind("{\"schema_version\":3,\"svid\":186,\"msg_type\":43,\"crc24\":\"0xA6C5B8\",", 0) == 0);
        CHECK(has(s, "\"data\":{\"warning_code\""));
        // メタ情報は data より前（ルート）にある
        CHECK(s.find("\"version\":1") < s.find("\"data\":{"));
        CHECK(s.find("\"report_time\"") < s.find("\"data\":{"));
        CHECK(s.find("\"detail\"") == std::string::npos);
        CHECK(s.find("svid_label") == std::string::npos);
        CHECK(s.find("msg_type_label") == std::string::npos);
    }
#endif // AZARAC_ENABLE_TSUNAMI
#if (AZARAC_ENABLE_DCX_CAMF)
    // MT44: ルートは svid/msg_type/crc24 と data だけ
    {
        Message m{};
        m.svid = 193;
        m.crc24 = 0x00074DAD;
        initMt44(m);
        Mt44Data* mt44 = m.getMt44();
        REQUIRE(mt44 != nullptr);
        mt44->service_kind = Mt44ServiceKind::JAlert;
        mt44->ex_kind = ExtendedKind::JAlert;
        mt44->ex.ex_jalert.ex8 = 0;
        mt44->ex.ex_jalert.vn = 1;
        mt44->sd.sdmt = 0;
        mt44->sd.sdm = 0;
        mt44->mt44_decoded.jalert_prefecture_mode = true;
        mt44->mt44_decoded.prefecture_count = 1;
        mt44->mt44_decoded.prefecture_positions[0] = 47;

        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        const auto& s = sp.str();

        CHECK(s.rfind("{\"schema_version\":3,\"svid\":193,\"msg_type\":44,\"crc24\":\"0x074DAD\",\"is_test\":true,\"data\":{\"dcx_type\":\"J_ALERT\",", 0) == 0);
        // data の中身: dcx_type が先頭、sd_sdmt/sd_sdm が最後
        CHECK(s.find("\"sd_sdmt\"") > s.find("\"data\":{"));
        CHECK(s.find("\"sd_sdm\"") > s.find("\"data\":{"));
        CHECK(s.rfind("\"sd_sdmt\":0,\"sd_sdm\":0}") != std::string::npos);
        // ルート直下に dcx_type / sd_sdmt は無い（最初の dcx_type は data の直後）
        const size_t dataPos = s.find("\"data\":{");
        CHECK(dataPos != std::string::npos);
        CHECK(s.compare(dataPos + 8, 11, "\"dcx_type\":") == 0);
        CHECK(s.find("\"dcx_type\"") == dataPos + 8);
        CHECK(has(s, "\"data\":{"));
        CHECK(s.find("dcx_type_label") == std::string::npos);
    }
#endif // AZARAC_ENABLE_DCX_CAMF
}

#if (AZARAC_ENABLE_TSUNAMI) || (AZARAC_ENABLE_NW_PAC_TSUNAMI)
TEST_CASE("JSON: arrival sentinel status") {
#if (AZARAC_ENABLE_TSUNAMI)
    auto tsunamiJson = [](uint16_t raw) {
        Message m{};
        m.svid = 186;
        initMt43As(m, 5);
        TsunamiData* t = m.getMt43()->getTsunami();
        t->count = 1;
        t->entries[0].arrival_time_raw = raw;
        t->entries[0].height_code = 4;
        t->entries[0].region_code = 65;
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        return sp.str();
    };
#endif // AZARAC_ENABLE_TSUNAMI
#if (AZARAC_ENABLE_NW_PAC_TSUNAMI)
    auto nwPacJson = [](uint16_t raw) {
        Message m{};
        m.svid = 186;
        initMt43As(m, 6);
        NwPacTsunamiData* t = m.getMt43()->getNwPac();
        t->count = 1;
        t->entries[0].arrival_time_raw = raw;
        t->entries[0].height_code = 3;
        t->entries[0].region_code = 1;
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        return sp.str();
    };
#endif // AZARAC_ENABLE_NW_PAC_TSUNAMI

#if (AZARAC_ENABLE_TSUNAMI)
    // cat 5: 31:63 推定
    {
        const std::string s = tsunamiJson(2047);
        CHECK(hasField(s, "\"arrival_time_raw\":2047"));
        CHECK(has(s, "\"arrival_status\":\"arrival_estimated\""));
        CHECK(has(s, "\"arrival_time\":null"));
        CHECK(s.find("arrival_day_offset") == std::string::npos);
    }
    // cat 5: day0/30:62 = 情報なし（範囲外チェックを先に置くと到達不能になる）
    {
        const std::string s = tsunamiJson(1982);
        CHECK(has(s, "\"arrival_status\":\"no_information\""));
        CHECK(has(s, "\"arrival_time\":null"));
    }
    // cat 5: raw=0 は解決不能（デコーダは空を返す）
    {
        const std::string s = tsunamiJson(0);
        CHECK(has(s, "\"arrival_status\":\"unrecognized_code\""));
        CHECK(has(s, "\"arrival_time\":null"));
    }
    // cat 5: 通常時刻（hour 7 min 40）は arrival_status:null、未解決なら unix が null
    {
        Message m{};
        m.svid = 186;
        initMt43As(m, 5);
        TsunamiData* t = m.getMt43()->getTsunami();
        t->count = 1;
        t->entries[0].arrival_time_raw = (7u << 6) | 40u;
        t->entries[0].arrival_time.month = 0;
        t->entries[0].arrival_time.day = 0;
        t->entries[0].arrival_time.hour = 7;
        t->entries[0].arrival_time.minute = 40;
        t->entries[0].arrival_time.unix_time = 0;   // 未解決
        t->entries[0].height_code = 4;
        t->entries[0].region_code = 65;
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        const std::string s = sp.str();
        CHECK(hasField(s, "\"arrival_status\":null"));
        CHECK(has(s, "\"arrival_time\":{\"month\":0,\"day\":0,\"hour\":7,\"min\":40,\"unix\":null}"));
    }
#endif // AZARAC_ENABLE_TSUNAMI
#if (AZARAC_ENABLE_NW_PAC_TSUNAMI)
    // cat 6: 31:63 は到着済み or 不明
    {
        const std::string s = nwPacJson(2047);
        CHECK(has(s, "\"arrival_status\":\"arrived_or_unknown\""));
        CHECK(has(s, "\"arrival_time\":null"));
    }
    // cat 6: 1982 は no_information ではなく範囲外
    {
        const std::string s = nwPacJson(1982);
        CHECK(has(s, "\"arrival_status\":\"unrecognized_code\""));
    }
    // cat 6: 通常時刻（hour 7 min 40）は arrival_status:null
    {
        Message m{};
        m.svid = 186;
        initMt43As(m, 6);
        NwPacTsunamiData* t = m.getMt43()->getNwPac();
        t->count = 1;
        t->entries[0].arrival_time_raw = (7u << 6) | 40u;
        t->entries[0].arrival_time.month = 0;
        t->entries[0].arrival_time.day = 0;
        t->entries[0].arrival_time.hour = 7;
        t->entries[0].arrival_time.minute = 40;
        t->entries[0].arrival_time.unix_time = 0;
        t->entries[0].height_code = 4;
        t->entries[0].region_code = 65;
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        const std::string s = sp.str();
        CHECK(hasField(s, "\"arrival_status\":null"));
        CHECK(has(s, "\"arrival_time\":{\"month\":0,\"day\":0,\"hour\":7,\"min\":40,\"unix\":null}"));
    }
#endif // AZARAC_ENABLE_NW_PAC_TSUNAMI
}
#endif // (AZARAC_ENABLE_TSUNAMI) || (AZARAC_ENABLE_NW_PAC_TSUNAMI)

#if (AZARAC_ENABLE_HYPOCENTER)
TEST_CASE("JSON: unix is null only when unresolved") {
    Message m{};
    initMt43As(m, 2);
    Mt43Data* mt43 = m.getMt43();
    REQUIRE(mt43 != nullptr);

    mt43->event_time.unix_time = 1704067200;
    {
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        CHECK(hasField(sp.str(), "\"unix\":1704067200"));
    }
    // quake_time 側にも unix:null が出るため、event_time の未解決だけを見るにはもう一方を解決済みにしておく（グローバルな "unix":null 検索では常に真になる）。
    HypocenterData* hypo = mt43->getHypocenter();
    REQUIRE(hypo != nullptr);
    hypo->quake_time.unix_time = 1704153600;
    mt43->event_time.unix_time = 0;
    {
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        CHECK(has(sp.str(), "\"report_time\":{\"month\":0,\"day\":0,\"hour\":0,\"min\":0,\"unix\":null}"));
        CHECK_FALSE(has(sp.str(), "\"unix\":0"));
    }
}
#endif // AZARAC_ENABLE_HYPOCENTER

#if (AZARAC_ENABLE_DCX_CAMF)
TEST_CASE("JSON: unknown label is null, empty label is a string") {
    auto labelJson = [](uint16_t a11, uint16_t a2, uint8_t a9) {
        Message m{};
        m.svid = 193;
        initMt44(m);
        Mt44Data* mt44 = m.getMt44();
        mt44->service_kind = Mt44ServiceKind::LAlert;
        mt44->ex_kind = ExtendedKind::LAlertOrLocal;
        mt44->camf.a1 = 1; mt44->camf.a2 = a2; mt44->camf.a3 = 1;
        mt44->camf.a4 = 10; mt44->camf.a5 = 3;
        mt44->camf.a9 = a9; mt44->camf.a11 = a11;
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        return sp.str();
    };

    // A9=0/A11=0: 国際表の定義済み空ラベル
    {
        const std::string s = labelJson(0, 111, 0);
        CHECK(hasField(s, std::string("\"a11_guidance_label\":\"") + LBL("", "") + "\""));
    }
    // A9=0/A11=61: List A=1（定義あり）/ List B=29（欠落 → null）
    {
        const std::string s = labelJson(61, 111, 0);
        CHECK(hasField(s, std::string("\"a11_guidance_label\":\"")
            + "You are in the danger zone, leave the area immediately. "
              "Listen to radio or media for directions and information." + "\""));
        CHECK(hasField(s, "\"a11_guidance_list_b_label\":null"));
    }
    // A9=1/A2=71: 表そのものが無い
    {
        const std::string s = labelJson(1, 71, 1);
        CHECK(hasField(s, "\"a11_guidance_label\":null"));
    }
}
#endif // AZARAC_ENABLE_DCX_CAMF

#if (AZARAC_ENABLE_DCX_CAMF)
TEST_CASE("JSON: J-Alert objects") {
    auto jalertJson = [](bool prefectureMode) {
        Message m{};
        m.svid = 193;
        initMt44(m);
        Mt44Data* mt44 = m.getMt44();
        mt44->service_kind = Mt44ServiceKind::JAlert;
        mt44->ex_kind = ExtendedKind::JAlert;
        mt44->camf.a1 = 1; mt44->camf.a2 = 111; mt44->camf.a3 = 2;
        mt44->camf.a4 = 5; mt44->camf.a5 = 3;
        mt44->ex.ex_jalert.ex8 = prefectureMode ? 0 : 1;
        mt44->ex.ex_jalert.vn = 1;
        mt44->mt44_decoded.jalert_prefecture_mode = prefectureMode;
        if (prefectureMode) {
            mt44->mt44_decoded.prefecture_count = 1;
            mt44->mt44_decoded.prefecture_positions[0] = 47;
        } else {
            mt44->mt44_decoded.city_code_count = 1;
            mt44->mt44_decoded.city_codes[0] = 1101;
        }
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        return sp.str();
    };

    {
        const std::string s = jalertJson(true);
        // code は JIS 都道府県コード（1 始まり）
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
        CHECK(has(s, std::string("\"prefectures\":[{\"code\":47,\"label\":\"")
                                 + LBL("沖縄県", "Okinawa Prefecture") + "\"}]"));
#else
        CHECK(hasField(s, "\"prefectures\":[{\"code\":47,\"label\":null}]"));
        CHECK(s.find("\"label\":\"") == std::string::npos);
#endif
        CHECK(s.find("prefecture_labels") == std::string::npos);
        CHECK(s.find("prefecture_mode") == std::string::npos);
        CHECK(s.find("cities") == std::string::npos);
    }
    {
        const std::string s = jalertJson(false);
#if (AZARAC_LANG_JA) || (AZARAC_LANG_EN)
        CHECK(has(s, std::string("\"cities\":[{\"code\":1101,\"label\":\"")
                                 + LBL("札幌市中央区", "Chuo Ward, Sapporo City") + "\"}]"));
#else
        CHECK(hasField(s, "\"cities\":[{\"code\":1101,\"label\":null}]"));
        CHECK(s.find("\"label\":\"") == std::string::npos);
#endif
        CHECK(s.find("city_codes") == std::string::npos);
        CHECK(s.find("city_labels") == std::string::npos);
        CHECK(s.find("prefectures") == std::string::npos);
    }
}
#endif // AZARAC_ENABLE_DCX_CAMF

// 境界付きバッファ版 toJson()（Print を持たない呼び出し側向け）。
// カテゴリに依存しないよう、未対応 MT の診断 JSON で検証する。
TEST_CASE("toJson(buffer): Print 出力とバイト一致し、境界を越えない") {
    Message m{};
    m.svid = 193;
    m.msg_type = 49;   // 43/44 以外
    m.crc24 = 0x123456;

    StringPrint sp;
    toJson(m, sp);
    const std::string full = sp.str();
    REQUIRE(!full.empty());

    char buf[256];
    const size_t n = toJson(m, buf, sizeof(buf));
    CHECK(n == full.size());
    CHECK(buf[n] == '\0');
    CHECK(std::string(buf, n) == full);
}

TEST_CASE("toJson(buffer): 切り詰めでも NUL 終端しバッファ外へ書かない") {
    Message m{};
    m.svid = 193;
    m.msg_type = 49;
    m.crc24 = 0x123456;

    StringPrint sp;
    toJson(m, sp);
    const std::string full = sp.str();

    char buf[18];
    memset(buf, 'X', sizeof(buf));
    const size_t n = toJson(m, buf, 16);
    CHECK(n == 15);
    CHECK(buf[15] == '\0');
    CHECK(std::string(buf, n) == full.substr(0, 15));
    CHECK(buf[16] == 'X');   // 番兵（境界の外）は不変

    // len=1 は空文字列、len=0 / nullptr は何も書かない。
    char one[2] = {'Z', 'Z'};
    CHECK(toJson(m, one, 1) == 0);
    CHECK(one[0] == '\0');
    CHECK(one[1] == 'Z');

    char tiny[1] = {'Y'};
    CHECK(toJson(m, tiny, 0) == 0);
    CHECK(tiny[0] == 'Y');
    CHECK(toJson(m, nullptr, 10) == 0);
}

TEST_CASE("toJson(buffer): required で完全な長さと切り詰めを判別できる") {
    Message m{};
    m.svid = 193;
    m.msg_type = 49;
    m.crc24 = 0x123456;

    StringPrint sp;
    toJson(m, sp);
    const size_t full = sp.str().size();
    REQUIRE(full > 16);

    // 長さだけ測る: nullptr / len=0 でも required は埋まり、何も書かない。
    size_t need = 0;
    CHECK(toJson(m, nullptr, 0, &need) == 0);
    CHECK(need == full);
    char tiny[1] = {'Y'};
    need = 0;
    CHECK(toJson(m, tiny, 0, &need) == 0);
    CHECK(need == full);
    CHECK(tiny[0] == 'Y');

    // 切り詰め: required > 戻り値。
    char small[16];
    need = 0;
    const size_t n = toJson(m, small, sizeof(small), &need);
    CHECK(n == 15);
    CHECK(need == full);
    CHECK(need > n);

    // ちょうど収まる（required + 1 バイト）: required == 戻り値。
    std::vector<char> exact(full + 1, 'X');
    need = 0;
    CHECK(toJson(m, exact.data(), exact.size(), &need) == full);
    CHECK(need == full);
    CHECK(std::string(exact.data()) == sp.str());

    // 1 バイト足りない: 切り詰めとして判別できる。
    std::vector<char> short1(full, 'X');
    need = 0;
    CHECK(toJson(m, short1.data(), short1.size(), &need) == full - 1);
    CHECK(need == full);
}

TEST_CASE("JSON: QZQSM multi-element arrays, EEW multi-byte regions, and 23:59 arrival time") {
    auto serializeMsg = [](const Message& m) -> std::string {
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        std::string out = sp.str();
        JsonCheck jc(out);
        CHECK_MESSAGE(jc.run(), jc.error());
        return out;
    };
    (void)serializeMsg;

#if (AZARAC_ENABLE_EEW)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 1);
        EewData* eew = m.getMt43()->getEew();
        eew->notification_count = 2;
        eew->notification[0] = 101;
        eew->notification[1] = 202;
        eew->addRegion(1);
        eew->addRegion(9);
        eew->addRegion(80);
        const std::string s = serializeMsg(m);
        CHECK(has(s, "\"notifications\":[{\"code\":101,"));
        CHECK(has(s, "},{\"code\":202,"));
        CHECK(has(s, "\"regions\":[{\"code\":1,"));
        CHECK(has(s, "{\"code\":9,"));
        CHECK(has(s, "{\"code\":80,"));
        CHECK(s.find("{\"code\":0,") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_HYPOCENTER)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 2);
        HypocenterData* hypo = m.getMt43()->getHypocenter();
        hypo->notification_count = 2;
        hypo->notification[0] = 101;
        hypo->notification[1] = 202;
        const std::string s = serializeMsg(m);
        CHECK(has(s, "\"notifications\":[{\"code\":101,"));
        CHECK(has(s, "},{\"code\":202,"));
        CHECK(s.find("{\"code\":0,") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_SEISMIC)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 3);
        SeismicData* seis = m.getMt43()->getSeismic();
        seis->count = 2;
        seis->entries[0].intensity_code = 4; seis->entries[0].prefecture_code = 13;
        seis->entries[1].intensity_code = 5; seis->entries[1].prefecture_code = 14;
        const std::string s = serializeMsg(m);
        CHECK(has(s, "\"prefecture\":13,"));
        CHECK(has(s, "\"prefecture\":14,"));
        CHECK(s.find("\"prefecture\":0,") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_NANKAI)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 4);
        NankaiData* nk = m.getMt43()->getNankai();
        nk->is_aggregated = true;
        nk->aggregated_len = 0;
        nk->page = 1;
        nk->total_page = 1;
        nk->text[0] = 'A';
        const std::string s = serializeMsg(m);
        CHECK(hasField(s, "\"truncated\":false"));
        CHECK(hasField(s, "\"text_utf8\":\"\""));
        CHECK(s.find("\"text_hex\"") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_NW_PAC_TSUNAMI)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 6);
        NwPacTsunamiData* nw = m.getMt43()->getNwPac();
        nw->count = 2;
        nw->entries[0].arrival_time_raw = static_cast<uint16_t>((23u << 6) | 59u);
        nw->entries[0].region_code = 10;
        nw->entries[1].arrival_time_raw = static_cast<uint16_t>((12u << 6) | 30u);
        nw->entries[1].region_code = 20;
        const std::string s = serializeMsg(m);
        CHECK(s.find("unrecognized_code") == std::string::npos);
        CHECK(has(s, "\"region\":10,"));
        CHECK(has(s, "\"region\":20,"));
        CHECK(s.find("\"region\":0,") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_VOLCANO)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 8);
        VolcanoData* vol = m.getMt43()->getVolcano();
        vol->lg_count = 2;
        vol->local_govs[0] = 13101;
        vol->local_govs[1] = 14100;
        const std::string s = serializeMsg(m);
        CHECK(has(s, "{\"code\":13101,"));
        CHECK(has(s, "{\"code\":14100,"));
        CHECK(s.find("{\"code\":0,") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_ASH_FALL)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 9);
        AshFallData* ash = m.getMt43()->getAshFall();
        ash->count = 2;
        ash->entries_time[0] = 1; ash->entries_code[0] = 1; ash->entries_lg[0] = 13101;
        ash->entries_time[1] = 2; ash->entries_code[1] = 2; ash->entries_lg[1] = 14100;
        const std::string s = serializeMsg(m);
        CHECK(has(s, "\"local_gov\":13101,"));
        CHECK(has(s, "\"local_gov\":14100,"));
        CHECK(s.find("\"local_gov\":0,") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_WEATHER)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 10);
        WeatherData* wx = m.getMt43()->getWeather();
        wx->count = 2;
        wx->entries[0].sub_category = 1; wx->entries[0].region_code = 130010;
        wx->entries[1].sub_category = 2; wx->entries[1].region_code = 140010;
        const std::string s = serializeMsg(m);
        CHECK(has(s, "\"region\":130010,"));
        CHECK(has(s, "\"region\":140010,"));
        CHECK(s.find("\"region\":0,") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_FLOOD)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 11);
        FloodData* fl = m.getMt43()->getFlood();
        fl->count = 2;
        fl->entries[0].warning_level = 1; fl->entries[0].region_code = 1001;
        fl->entries[1].warning_level = 2; fl->entries[1].region_code = 1002;
        const std::string s = serializeMsg(m);
        CHECK(has(s, "\"region\":1001,"));
        CHECK(has(s, "\"region\":1002,"));
        CHECK(s.find("\"region\":0,") == std::string::npos);
    }
#endif

#if (AZARAC_ENABLE_MARINE)
    {
        Message m{};
        m.valid = true; m.svid = 193;
        initMt43As(m, 14);
        MarineData* mr = m.getMt43()->getMarine();
        mr->count = 2;
        mr->entries[0].warning_code = 1; mr->entries[0].region_code = 101;
        mr->entries[1].warning_code = 2; mr->entries[1].region_code = 102;
        const std::string s = serializeMsg(m);
        CHECK(has(s, "\"region\":101,"));
        CHECK(has(s, "\"region\":102,"));
        CHECK(s.find("\"region\":0,") == std::string::npos);
    }
#endif
}

TEST_CASE("JSON v3: schema revision invariants (is_test, unsupported_category, a1 pair)") {
    auto ser = [](const Message& m) {
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        return sp.str();
    };
    // 1. MT=43 unsupported_category: note is at root after empty data object
    {
        Message m{};
        m.valid = true; m.svid = 184; m.msg_type = 43; m.crc24 = 0x123456;
        initMt43As(m, 7); // undefined category
        m.getMt43()->report_classification = 2;
        const std::string s = ser(m);
        CHECK(has(s, "\"crc24\":\"0x123456\""));
        CHECK(hasField(s, "\"is_test\":false"));
        CHECK(has(s, "\"data\":{},\"note\":\"unsupported_category\""));
    }
    // 2. MT=43 unknown report_classification -> is_test: null (fail-open prevention)
    {
        Message m{};
        m.valid = true; m.svid = 184; m.msg_type = 43;
        initMt43As(m, 7);
        m.getMt43()->report_classification = 4; // reserved/unknown
        const std::string s = ser(m);
        CHECK(hasField(s, "\"is_test\":null"));
        m.getMt43()->report_classification = 7; // test/training
        CHECK(hasField(ser(m), "\"is_test\":true"));
        m.getMt43()->report_classification = 0; // reserved
        CHECK(hasField(ser(m), "\"is_test\":null"));
    }
    // 2b. wf_x24 upper-8-bit truncation and zero-padding
    {
        Message m{};
        m.valid = true; m.svid = 184; m.msg_type = 43; m.crc24 = 0xFFFFFFFFu;
        initMt43As(m, 7);
        CHECK(has(ser(m), "\"crc24\":\"0xFFFFFF\""));
        m.crc24 = 0u;
        CHECK(has(ser(m), "\"crc24\":\"0x000000\""));
    }
#if (AZARAC_ENABLE_DCX_CAMF)
    // 3. MT=44 NullMessage with a1=0 or manual a1=1 -> is_test: null (dcx_type takes precedence)
    {
        Message m{};
        m.valid = true; m.svid = 184; m.msg_type = 44;
        initMt44(m);
        Mt44Data* d = m.getMt44();
        REQUIRE(d != nullptr);
        d->service_kind = Mt44ServiceKind::NullMessage;
        d->camf.a1 = 0;
        const std::string s0 = ser(m);
        CHECK(hasField(s0, "\"is_test\":null"));
        CHECK(hasField(s0, "\"a1\":0"));
        CHECK(hasField(s0, "\"a1_msg_type_label\":\"Test\""));
        d->camf.a1 = 1;
        const std::string s1 = ser(m);
        CHECK(hasField(s1, "\"is_test\":null"));
    }
    // 4. MT=44 non-null a1 mapping: 0->true, 1..3->false, >=4->null
    {
        Message m{};
        m.valid = true; m.svid = 184; m.msg_type = 44;
        initMt44(m);
        Mt44Data* d = m.getMt44();
        REQUIRE(d != nullptr);
        d->service_kind = Mt44ServiceKind::LAlert;
        d->ex_kind = ExtendedKind::LAlertOrLocal;
        d->ex.ex_lalert_local.vn = 1;
        d->camf.a1 = 0;
        CHECK(hasField(ser(m), "\"is_test\":true"));
        for (uint8_t a1 : {uint8_t{1}, uint8_t{2}, uint8_t{3}}) {
            d->camf.a1 = a1;
            CHECK(hasField(ser(m), "\"is_test\":false"));
        }
        d->camf.a1 = 4;
        CHECK(hasField(ser(m), "\"is_test\":null"));
        // ex_vn directly under data for LAlertOrLocal
        CHECK(hasField(ser(m), "\"ex_vn\":1"));
        CHECK(has(ser(m), ",\"ex_vn\":1,\"sd_sdmt\":"));
    }
    // 5. MT=44 OutsideJapan ex_vn directly under data
    {
        Message m{};
        m.valid = true; m.svid = 184; m.msg_type = 44;
        initMt44(m);
        Mt44Data* d = m.getMt44();
        REQUIRE(d != nullptr);
        d->service_kind = Mt44ServiceKind::OutsideJapan;
        d->ex_kind = ExtendedKind::OutsideJapan;
        d->ex.ex_outside.vn = 2;
        CHECK(hasField(ser(m), "\"ex_vn\":2"));
        CHECK(has(ser(m), ",\"ex_vn\":2,\"sd_sdmt\":"));
    }
#endif
}

#if (AZARAC_ENABLE_EEW)
TEST_CASE("JSON Serialization: assumed hypocenter from a live EEW broadcast") {
    // 2024-01-01 07:56 UTC、能登半島沖。De=10 かつ Ma=10 の仮定震源。
    Message m{};
    REQUIRE(decodeNmea("$QZQSM,58,53AC8884FC000324000009F8050A7BDEC00001000000000100000012B66B310*74", m));
    REQUIRE(m.getMt43() != nullptr);
    REQUIRE(m.getMt43()->getEew() != nullptr);
    CHECK(m.getMt43()->getEew()->isAssumedHypocenter());
    StringPrint sp;
    internal::JsonSerializer::serialize(m, sp);
    CHECK(hasField(sp.str(), "\"assumed_hypocenter\":true"));
    CHECK(hasField(sp.str(), "\"depth\":10"));
    CHECK(hasField(sp.str(), "\"magnitude\":10"));
}

TEST_CASE("JSON Serialization: assumed_hypocenter needs both depth 10 and magnitude 10") {
    struct Case { uint16_t depth; uint8_t magnitude; bool assumed; };
    const Case cases[] = {{10, 10, true}, {10, 72, false}, {60, 10, false}, {10, 11, false},
                          {11, 10, false}, {511, 127, false}, {266, 10, false}};
    for (const auto& c : cases) {
        CAPTURE(c.depth); CAPTURE(c.magnitude);
        Message m{};
        initMt43As(m, 1);
        EewData* eew = m.getMt43()->getEew();
        REQUIRE(eew != nullptr);
        eew->depth = c.depth;
        eew->magnitude = c.magnitude;
        CHECK(eew->isAssumedHypocenter() == c.assumed);
        StringPrint sp;
        internal::JsonSerializer::serialize(m, sp);
        CHECK(hasField(sp.str(), c.assumed ? "\"assumed_hypocenter\":true" : "\"assumed_hypocenter\":false"));
    }
}
#endif
