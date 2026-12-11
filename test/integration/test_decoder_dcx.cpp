// DCX デコーダテスト EEW, DCX (MT=44), decodePrefectureBitmask, B1 Refinement の統合テスト

#include "../test_helpers.h"
#include "../src/internal/DcxHelper.h"
#include "../src/azaraC.h"
#include "../src/internal/PrintShim.h"
#include "doctest.h"
#include <algorithm>

using namespace azaraC;

// EEW デコードテスト

#if (AZARAC_ENABLE_EEW)
TEST_CASE("decodeEEW: 基本的なEEWメッセージのデコード") {
    uint8_t bits[32] = {};
    Message msg{};

    setBits(bits, 0, 8, 0x53);       // preamble
    setBits(bits, 8, 6, 43);        // msg_type
    setBits(bits, 14, 3, 1);        // report_classification
    setBits(bits, 17, 4, 1);        // disaster_category = 1 (EEW)
    setBits(bits, 41, 2, 0);        // information_type
    setBits(bits, 214, 6, 1);      // version = 1

    setBits(bits, 47, 3, 3);        // long_period_lower = 3
    setBits(bits, 50, 3, 5);        // long_period_upper = 5

    setBits(bits, 53, 9, 100);      // notification 1
    setBits(bits, 62, 9, 200);      // notification 2
    setBits(bits, 71, 9, 300);      // notification 3

    setBits(bits, 80, 5, 15);       // day = 15
    setBits(bits, 85, 5, 10);       // hour = 10
    setBits(bits, 90, 6, 30);       // minute = 30

    setBits(bits, 96, 9, 50);       // depth = 50km
    setBits(bits, 105, 7, 65);      // magnitude = 6.5
    setBits(bits, 112, 10, 25);     // epicenter code = 25
    setBits(bits, 122, 4, 3);       // intensity lower = 3
    setBits(bits, 126, 4, 7);       // intensity upper = 7

    setBits(bits, 130, 1, 1);       // region 1
    setBits(bits, 134, 1, 1);       // region 5
    setBits(bits, 139, 1, 1);       // region 10

    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);

    uint32_t now_unix = 1704067200u;
    msg.initPayload<Mt43Data>();
    Mt43Data* mt43 = msg.getMt43();
    TestDecoder::testDecodeEEW(bits, msg, now_unix);

    REQUIRE(mt43 != nullptr);

    const EewData* eew = mt43->getEew();
    REQUIRE(eew != nullptr);
    CHECK(eew->long_period_lower == 3);
    CHECK(eew->long_period_upper == 5);
    CHECK(eew->notification_count == 3);
    CHECK(eew->notification[0] == 100);
    CHECK(eew->notification[1] == 200);
    CHECK(eew->notification[2] == 300);
    CHECK(eew->quake_time.day == 15);
    CHECK(eew->quake_time.hour == 10);
    CHECK(eew->quake_time.minute == 30);
    CHECK(eew->depth == 50);
    CHECK(eew->magnitude == 65);
    CHECK(eew->epicenter == 25);
    CHECK(eew->intensity_lower == 3);
    CHECK(eew->intensity_upper == 7);
    CHECK(eew->regionCount() == 3);
    CHECK(eew->regionAt(0) == 1);
    CHECK(eew->regionAt(1) == 5);
    CHECK(eew->regionAt(2) == 10);
}
#endif // AZARAC_ENABLE_EEW

#if (AZARAC_ENABLE_DCX_CAMF)
// DCX (MT=44) デコードテスト

static Message decodeDcxHelper(uint8_t* bits, uint32_t now_unix = 1704067200u) {
    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);

    TestDecoder decoder;
    Message msg{};
    Frame frame{};
    std::copy_n(bits, sizeof(frame.bits), frame.bits);
    frame.svid = 193;
    decoder.decode(frame, msg, now_unix);
    return msg;
}

TEST_CASE("decodeDcx: L-Alert メッセージのデコード") {
    uint8_t bits[32] = {};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0x1FF);

    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 111);
    setBits(bits, 35, 5, 1);
    setBits(bits, 40, 7, 10);
    setBits(bits, 47, 2, 3);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 7200);
    setBits(bits, 64, 2, 2);
    setBits(bits, 66, 1, 0);
    setBits(bits, 67, 3, 1);
    setBits(bits, 70, 10, 1);
    setBits(bits, 80, 16, 45761);
    setBits(bits, 96, 17, 116395);
    setBits(bits, 113, 5, 13);
    setBits(bits, 118, 5, 11);
    setBits(bits, 123, 6, 48);
    setBits(bits, 129, 2, 0);
    setBits(bits, 131, 15, 0);

    setBits(bits, 146, 16, 1100);
    setBits(bits, 214, 6, 1);

    Message msg = decodeDcxHelper(bits);

    CHECK(msg.valid == true);
    CHECK(msg.payload_type == MsgPayloadType::Mt44);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::LAlert);
    CHECK(mt44->sd.sdmt == 0);
    CHECK(mt44->sd.sdm == 0x1FF);
    CHECK(mt44->camf.a1 == 1);
    CHECK(mt44->camf.a2 == 111);
    CHECK(mt44->camf.a3 == 1);
    CHECK(mt44->ex.ex_lalert_local.ex1 == 1100);
    CHECK(mt44->ex.ex_lalert_local.vn == 1);

    // 主楕円（A12-A16）が DcxHelper 経由で復号されるか（結線の確認）
    const Mt44Decoded& dec = mt44->mt44_decoded;
    CHECK(dec.main_ellipse_present);
    CHECK(dec.main_ellipse.lat_microdeg == 35688258);   // decodeLatitude16(45761)
    CHECK(dec.main_ellipse.lon_microdeg == 139690855);  // decodeLongitude17(116395)
    CHECK(dec.main_ellipse.semi_major_m == 10933);      // radius code 13
    CHECK(dec.main_ellipse.semi_minor_m == 5979);       // radius code 11
    CHECK(dec.main_ellipse.azimuth_microdeg == 45000000); // decodeAzimuth6(48)
}

TEST_CASE("decodeDcx: J-Alert メッセージのデコード") {
    uint8_t bits[32] = {};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0x1FF);

    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 111);
    setBits(bits, 35, 5, 2);
    setBits(bits, 40, 7, 5);
    setBits(bits, 47, 2, 3);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 0);
    setBits(bits, 64, 2, 0);
    setBits(bits, 66, 1, 0);
    setBits(bits, 67, 3, 0);
    setBits(bits, 70, 10, 0);
    setBits(bits, 80, 16, 0);
    setBits(bits, 96, 17, 0);
    setBits(bits, 113, 5, 0);
    setBits(bits, 118, 5, 0);
    setBits(bits, 123, 6, 0);
    setBits(bits, 129, 2, 0);
    setBits(bits, 131, 15, 0);

    setBits(bits, 146, 1, 0);
    setBits(bits, 147, 32, 0);
    setBits(bits, 179, 32, 3);
    setBits(bits, 211, 3, 0);
    setBits(bits, 214, 6, 1);

    Message msg = decodeDcxHelper(bits);

    CHECK(msg.valid == true);
    CHECK(msg.payload_type == MsgPayloadType::Mt44);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::JAlert);
    CHECK(mt44->camf.a2 == 111);
    CHECK(mt44->camf.a3 == 2);
    CHECK(mt44->ex.ex_jalert.ex8 == 0);
    CHECK(mt44->ex.ex_jalert.ex9 == 3);
    CHECK(mt44->ex.ex_jalert.vn == 1);
}

// J-Alert で EX9 の 4 コードがすべて 0 のときは追跡する市町村がない。
// 復号結果が初期化値を必ず上書きすること（残骸が cities[] に出ないこと）を固定する。
TEST_CASE("decodeDcx: J-Alert で市町村コードが全て 0 なら cities は空") {
    uint8_t bits[32] = {};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0x1FF);

    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 111);
    setBits(bits, 35, 5, 2);
    setBits(bits, 40, 7, 5);
    setBits(bits, 47, 2, 3);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 0);
    setBits(bits, 64, 2, 0);
    setBits(bits, 66, 1, 0);
    setBits(bits, 67, 3, 0);
    setBits(bits, 70, 10, 0);
    setBits(bits, 80, 16, 0);
    setBits(bits, 96, 17, 0);
    setBits(bits, 113, 5, 0);
    setBits(bits, 118, 5, 0);
    setBits(bits, 123, 6, 0);
    setBits(bits, 129, 2, 0);
    setBits(bits, 131, 15, 0);

    setBits(bits, 146, 1, 1);   // EX8=1: 市町村コードモード
    setBits(bits, 147, 32, 0);  // コード 1,2
    setBits(bits, 179, 32, 0);  // コード 3,4（全て 0 = 対象なし）
    setBits(bits, 211, 3, 0);
    setBits(bits, 214, 6, 1);

    Message msg = decodeDcxHelper(bits);
    REQUIRE(msg.getMt44() != nullptr);
    const Mt44Data* mt44 = msg.getMt44();
    CHECK(mt44->mt44_decoded.jalert_prefecture_mode == false);
    CHECK(mt44->mt44_decoded.city_code_count == 0);

    StringPrint sp;
    internal::JsonSerializer::serialize(msg, sp);
    CHECK(sp.str().find("\"cities\":[]") != std::string::npos);
}

TEST_CASE("decodeDcx: Local Government メッセージのデコード") {
    uint8_t bits[32] = {};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0x1FF);

    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 111);
    setBits(bits, 35, 5, 4);
    setBits(bits, 40, 7, 10);
    setBits(bits, 47, 2, 3);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 7200);
    setBits(bits, 64, 2, 2);
    setBits(bits, 66, 1, 0);
    setBits(bits, 67, 3, 1);
    setBits(bits, 70, 10, 1);
    setBits(bits, 80, 16, 45761);
    setBits(bits, 96, 17, 116395);
    setBits(bits, 113, 5, 13);
    setBits(bits, 118, 5, 11);
    setBits(bits, 123, 6, 48);
    setBits(bits, 129, 2, 0);
    setBits(bits, 131, 15, 0);

    setBits(bits, 146, 16, 1100);
    setBits(bits, 162, 1, 1);
    setBits(bits, 163, 17, 91522);
    setBits(bits, 180, 17, 68950);
    setBits(bits, 197, 5, 13);
    setBits(bits, 202, 5, 11);
    setBits(bits, 207, 7, 96);
    setBits(bits, 214, 6, 1);

    Message msg = decodeDcxHelper(bits);

    CHECK(msg.valid == true);
    CHECK(msg.payload_type == MsgPayloadType::Mt44);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::LocalGovernment);
    CHECK(mt44->camf.a3 == 4);
    CHECK(mt44->ex.ex_lalert_local.ex1 == 1100);
    CHECK(mt44->ex.ex_lalert_local.ex2 == 1);
    CHECK(mt44->ex.ex_lalert_local.ex3 == 91522);
    CHECK(mt44->ex.ex_lalert_local.ex4 == 68950);
    CHECK(mt44->ex.ex_lalert_local.ex5 == 13);
    CHECK(mt44->ex.ex_lalert_local.ex6 == 11);
    CHECK(mt44->ex.ex_lalert_local.ex7 == 96);
    CHECK(mt44->ex.ex_lalert_local.vn == 1);

    // 追加地域（EX2-EX7）が DcxHelper 経由で復号されるか（結線の確認）
    const Mt44Decoded& dec = mt44->mt44_decoded;
    CHECK(dec.additional_area.present);
    CHECK(dec.additional_area.head_to_area);
    CHECK(dec.additional_area.ellipse.lat_microdeg == 35687299);   // decodeLatitude17(91522)
    CHECK(dec.additional_area.ellipse.lon_microdeg == 139689138);  // decodeLongitude17_45_225(68950)
    CHECK(dec.additional_area.ellipse.semi_major_m == 10933);      // radius code 13
    CHECK(dec.additional_area.ellipse.semi_minor_m == 5979);       // radius code 11
    CHECK(dec.additional_area.ellipse.azimuth_microdeg == 45000000); // decodeAzimuth7(96)
}

TEST_CASE("decodeDcx: Outside Japan メッセージのデコード") {
    uint8_t bits[32] = {};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0x1FF);

    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 32);
    setBits(bits, 35, 5, 1);
    setBits(bits, 40, 7, 10);
    setBits(bits, 47, 2, 3);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 0);
    setBits(bits, 64, 2, 0);
    setBits(bits, 66, 1, 0);
    setBits(bits, 67, 3, 0);
    setBits(bits, 70, 10, 0);
    setBits(bits, 80, 16, 0);
    setBits(bits, 96, 17, 0);
    setBits(bits, 113, 5, 0);
    setBits(bits, 118, 5, 0);
    setBits(bits, 123, 6, 0);
    setBits(bits, 129, 2, 0);
    setBits(bits, 131, 15, 0);

    for (int i = 0; i < 8; ++i) {
        setBits(bits, 146 + i * 8, 8, 0xAB);
    }
    setBits(bits, 210, 4, 0xF);
    setBits(bits, 214, 6, 5);

    Message msg = decodeDcxHelper(bits);

    CHECK(msg.valid == true);
    CHECK(msg.payload_type == MsgPayloadType::Mt44);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::OutsideJapan);
    CHECK(mt44->camf.a2 == 32);
    CHECK(mt44->ex.ex_outside.vn == 5);
}

TEST_CASE("decodeDcx: NULL Message のデコード") {
    uint8_t bits[32] = {};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0);

    setBits(bits, 26, 9, 111);

    Message msg = decodeDcxHelper(bits);

    CHECK(msg.valid == true);
    CHECK(msg.payload_type == MsgPayloadType::Mt44);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::NullMessage);
    CHECK(mt44->is_null_message == true);
}
#endif

// decodePrefectureBitmask 単体テスト

TEST_CASE("decodePrefectureBitmask: 仕様書例（北海道・青森・岩手）") {
    uint64_t ex9 = (uint64_t)7 << 17;
    uint8_t positions[47] = {};
    uint8_t count = azaraC::internal::decodePrefectureBitmask(ex9, positions);

    CHECK(count == 3);
    CHECK(positions[0] == 1);
    CHECK(positions[1] == 2);
    CHECK(positions[2] == 3);
}

TEST_CASE("decodePrefectureBitmask: 沖縄のみ（MSB）") {
    uint64_t ex9 = (uint64_t)1 << 63;
    uint8_t positions[47] = {};
    uint8_t count = azaraC::internal::decodePrefectureBitmask(ex9, positions);

    CHECK(count == 1);
    CHECK(positions[0] == 47);
}

TEST_CASE("decodePrefectureBitmask: 全都道府県（全ビット=1）") {
    uint64_t ex9 = ((1ULL << 47) - 1) << 17;
    uint8_t positions[47] = {};
    uint8_t count = azaraC::internal::decodePrefectureBitmask(ex9, positions);

    CHECK(count == 47);
    CHECK(positions[0] == 1);
    CHECK(positions[46] == 47);
}

TEST_CASE("decodePrefectureBitmask: 空（ゼロ）") {
    uint64_t ex9 = 0;
    uint8_t positions[47] = {};
    uint8_t count = azaraC::internal::decodePrefectureBitmask(ex9, positions);

    CHECK(count == 0);
}

// B1 (A17=00) Improved Resolution of Main Ellipse のテスト

TEST_CASE("decodeB1Refinement: 基本的な分割") {
    uint16_t a18 = (5 << 12) | (3 << 9) | (2 << 6) | (1 << 3);
    B1Refinement b1 = azaraC::internal::decodeB1Refinement(a18);

    CHECK(b1.c1 == 5);
    CHECK(b1.c2 == 3);
    CHECK(b1.c3 == 2);
    CHECK(b1.c4 == 1);
}

TEST_CASE("decodeB1Refinement: 全ゼロ") {
    B1Refinement b1 = azaraC::internal::decodeB1Refinement(0);

    CHECK(b1.c1 == 0);
    CHECK(b1.c2 == 0);
    CHECK(b1.c3 == 0);
    CHECK(b1.c4 == 0);
}

TEST_CASE("decodeB1Refinement: 最大値（全7）") {
    uint16_t a18 = (7 << 12) | (7 << 9) | (7 << 6) | (7 << 3);
    B1Refinement b1 = azaraC::internal::decodeB1Refinement(a18);

    CHECK(b1.c1 == 7);
    CHECK(b1.c2 == 7);
    CHECK(b1.c3 == 7);
    CHECK(b1.c4 == 7);
}

TEST_CASE("b1RefinedLatitudeOffset: 計算値検証") {
    // 単位はマイクロ度（×1,000,000）
    CHECK(azaraC::internal::b1RefinedLatitudeOffset(0) == 0);
    CHECK(azaraC::internal::b1RefinedLatitudeOffset(1) == 343);
    CHECK(azaraC::internal::b1RefinedLatitudeOffset(7) == 2403);
}

TEST_CASE("b1RefinedLongitudeOffset: 計算値検証") {
    CHECK(azaraC::internal::b1RefinedLongitudeOffset(0) == 0);
    CHECK(azaraC::internal::b1RefinedLongitudeOffset(1) == 343);
    CHECK(azaraC::internal::b1RefinedLongitudeOffset(7) == 2403);
}

TEST_CASE("b1RefinedRadiusM: 計算値検証 (EWSS CAMF v1.2 §3.7.1.3/4)") {
    // Returns meters. 実装は四捨五入: base - (delta*code + 4) / 8 delta: a14_code=0 → decodeRadiusCode(0) = 216、a14_code=1 → 292 - 216 = 76、a14_code=3 → 535 - 395 = 140
    CHECK(azaraC::internal::b1RefinedRadiusM(0, 216, 0) == 216);
    CHECK(azaraC::internal::b1RefinedRadiusM(4, 216, 0) == 108);
    CHECK(azaraC::internal::b1RefinedRadiusM(7, 216, 0) == 27);

    CHECK(azaraC::internal::b1RefinedRadiusM(0, 292, 1) == 292);
    CHECK(azaraC::internal::b1RefinedRadiusM(4, 292, 1) == 254);
    CHECK(azaraC::internal::b1RefinedRadiusM(7, 292, 1) == 225);

    CHECK(azaraC::internal::b1RefinedRadiusM(4, 535, 3) == 465);
}

#if (AZARAC_ENABLE_DCX_CAMF)
TEST_CASE("DCX B1: L-AlertメッセージでのB1解析") {
    uint8_t bits[32] = {};
    Message msg{};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0);
    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 111);
    setBits(bits, 35, 5, 1);
    setBits(bits, 40, 7, 74);
    setBits(bits, 47, 2, 2);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 100);
    setBits(bits, 64, 2, 1);
    setBits(bits, 66, 1, 1);
    setBits(bits, 67, 3, 0);
    setBits(bits, 70, 10, 0);

    setBits(bits, 80, 16, 32768);
    setBits(bits, 96, 17, 65536);
    setBits(bits, 113, 5, 10);
    setBits(bits, 118, 5, 8);
    setBits(bits, 123, 6, 32);

    setBits(bits, 129, 2, 0);
    setBits(bits, 131, 15, (5 << 12) | (3 << 9) | (2 << 6) | (1 << 3));

    setBits(bits, 146, 16, 1100);
    setBits(bits, 214, 6, 1);

    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);

    Decoder decoder;
    Frame frame;
    frame.svid = 56;
    std::copy_n(bits, sizeof(frame.bits), frame.bits);

    uint32_t report_unix = 1704067200u;
    bool result = decoder.decode(frame, msg, report_unix);

    CHECK(result == true);
    CHECK(msg.valid == true);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::LAlert);
    CHECK(mt44->camf.b1_present == true);
    // C1=5, C2=3, C3=2, C4=1 → 復号済みの精細化値
    CHECK(mt44->mt44_decoded.main_ellipse.b1_lat_offset_microdeg == 1717);
    CHECK(mt44->mt44_decoded.main_ellipse.b1_lon_offset_microdeg == 1030);
    CHECK(mt44->mt44_decoded.main_ellipse.b1_refined_semi_major_m == 4133);
    CHECK(mt44->mt44_decoded.main_ellipse.b1_refined_semi_minor_m == 2339);
}

// B2 (A17=01) - Position of the Centre of the Hazard 統合テスト

TEST_CASE("DCX B2: ハザード中心オフセットが主楕円座標に反映される") {
    uint8_t bits[32] = {};
    Message msg{};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0);
    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 111);
    setBits(bits, 35, 5, 1);
    setBits(bits, 40, 7, 74);
    setBits(bits, 47, 2, 2);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 100);
    setBits(bits, 64, 2, 1);
    setBits(bits, 66, 1, 1);
    setBits(bits, 67, 3, 0);
    setBits(bits, 70, 10, 0);

    setBits(bits, 80, 16, 32768);
    setBits(bits, 96, 17, 65536);
    setBits(bits, 113, 5, 10);
    setBits(bits, 118, 5, 8);
    setBits(bits, 123, 6, 32);

    setBits(bits, 129, 2, 1);
    // MSB ファースト: C5=a18[14:8]、C6=a18[7:1]
    uint16_t a18_b2 = ((63u & 0x7Fu) << 8) | ((63u & 0x7Fu) << 1);
    setBits(bits, 131, 15, a18_b2);

    setBits(bits, 146, 16, 1100);
    setBits(bits, 214, 6, 1);

    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);

    Decoder decoder;
    Frame frame;
    frame.svid = 56;
    std::copy_n(bits, sizeof(frame.bits), frame.bits);

    bool result = decoder.decode(frame, msg, 1704067200u);

    REQUIRE(result == true);
    CHECK(msg.valid == true);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::LAlert);
    CHECK(mt44->camf.b2_present == true);
    CHECK(mt44->camf.b2_c5 == 63);
    CHECK(mt44->camf.b2_c6 == 63);
    // c5/c6=63 は delta = -10,000,000 + 20,000,000*63/128 = -156,250 µdeg。
    // 主楕円は lat/lon とも 1,373 µdeg なので、危険中心は -154,877 µdeg。
    CHECK(mt44->mt44_decoded.main_ellipse.lat_microdeg == 1373);
    CHECK(mt44->mt44_decoded.main_ellipse.lon_microdeg == 1373);
    CHECK(mt44->mt44_decoded.b2_hazard_lat_microdeg == -154877);
    CHECK(mt44->mt44_decoded.b2_hazard_lon_microdeg == -154877);
    CHECK(mt44->mt44_decoded.b2_hazard_lat_microdeg -
          mt44->mt44_decoded.main_ellipse.lat_microdeg == -156250);
    CHECK(mt44->mt44_decoded.b2_hazard_lon_microdeg -
          mt44->mt44_decoded.main_ellipse.lon_microdeg == -156250);
}

// B3 (A17=10) - Secondary Ellipse Definition 統合テスト

TEST_CASE("DCX B3: 副楕円パラメータが camf に反映される") {
    uint8_t bits[32] = {};
    Message msg{};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0);
    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 111);
    setBits(bits, 35, 5, 1);
    setBits(bits, 40, 7, 74);
    setBits(bits, 47, 2, 2);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 100);
    setBits(bits, 64, 2, 1);
    setBits(bits, 66, 1, 1);
    setBits(bits, 67, 3, 0);
    setBits(bits, 70, 10, 0);

    setBits(bits, 80, 16, 45761);
    setBits(bits, 96, 17, 116395);
    setBits(bits, 113, 5, 13);
    setBits(bits, 118, 5, 8);
    setBits(bits, 123, 6, 32);

    // MSB ファースト: C7=a18[14:13]、C8=a18[12:10]、C9=a18[9:5]、C10=a18[4:0]
    uint16_t a18_b3 = ((3u & 0x03u) << 13) | ((7u & 0x07u) << 10) | ((31u & 0x1Fu) << 5) | (0u & 0x1Fu);
    setBits(bits, 129, 2, 2);
    setBits(bits, 131, 15, a18_b3);

    setBits(bits, 146, 16, 1100);
    setBits(bits, 214, 6, 1);

    uint32_t crc = crc24qRef(bits, 226);
    setBits(bits, 226, 24, crc);

    Decoder decoder;
    Frame frame;
    frame.svid = 56;
    std::copy_n(bits, sizeof(frame.bits), frame.bits);

    bool result = decoder.decode(frame, msg, 1704067200u);

    REQUIRE(result == true);
    CHECK(msg.valid == true);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->service_kind == Mt44ServiceKind::LAlert);
    CHECK(mt44->camf.b3_present == true);
    CHECK(mt44->camf.b3_c7  == 3);
    CHECK(mt44->camf.b3_c8  == 7);
    CHECK(mt44->camf.b3_c9  == 31);
    CHECK(mt44->camf.b3_c10 == 0);
}

// A17=00（B1）では B2/B3 が「無い」まま残る。
// b2_present は復号前に明示的に false にしないと、前回の値や未初期化値が残る。
TEST_CASE("DCX: A17=00 (B1) では b2/b3 が false のまま") {
    uint8_t bits[32] = {};
    Message msg{};

    setBits(bits, 0, 8, 0x53);
    setBits(bits, 8, 6, 44);
    setBits(bits, 14, 1, 0);
    setBits(bits, 15, 9, 0);
    setBits(bits, 24, 2, 1);
    setBits(bits, 26, 9, 111);
    setBits(bits, 35, 5, 1);
    setBits(bits, 40, 7, 74);
    setBits(bits, 47, 2, 2);
    setBits(bits, 49, 1, 0);
    setBits(bits, 50, 14, 100);
    setBits(bits, 80, 16, 32768);    // A12 非 0 → 主楕円あり
    setBits(bits, 96, 17, 65536);
    setBits(bits, 113, 5, 10);
    setBits(bits, 118, 5, 8);
    setBits(bits, 123, 6, 32);
    setBits(bits, 129, 2, 0);        // A17=00 → B1（B2/B3 は無い）
    setBits(bits, 131, 15, 0x7FFF);  // A18 は B1 のコード
    setBits(bits, 146, 16, 1100);
    setBits(bits, 214, 6, 1);
    setBits(bits, 226, 24, crc24qRef(bits, 226));

    Decoder decoder;
    Frame frame;
    frame.svid = 56;
    std::copy_n(bits, sizeof(frame.bits), frame.bits);

    REQUIRE(decoder.decode(frame, msg, 1704067200u));
    CHECK(msg.valid == true);

    const Mt44Data* mt44 = msg.getMt44();
    REQUIRE(mt44 != nullptr);
    CHECK(mt44->mt44_decoded.main_ellipse_present == true);
    CHECK(mt44->camf.b2_present == false);
    CHECK(mt44->camf.b3_present == false);
    CHECK(mt44->camf.b2_c5 == 0);
    CHECK(mt44->camf.b2_c6 == 0);
}
#endif
