// MT=43 QZQSM の JSON シリアライザ

#include "azaraC.h"
#include "JsonWriter.h"
#include "definition/_index.h"
#if defined(__AVR__)
#include "../internal/avr_std/optional"
#else
#include <optional>
#endif
#if defined(__AVR__)
#include "../internal/avr_std/string_view"
#else
#include <string_view>
#endif

namespace azaraC {
namespace internal {

#if (AZARAC_ENABLE_TSUNAMI) || (AZARAC_ENABLE_NW_PAC_TSUNAMI)
// 12bit Ta → azarashi と同じ語彙の状態（通常時刻は空の JsonKey）。
// 判定順が本質: 範囲外チェックを先に置くと hour==30 の no_information（30 > 23）が到達不能になる。
// 値も固定文字列なので AZARAC_KEY で Flash に置く（AVR の SRAM を食う .rodata を作らない）。
static azaraC::internal::JsonKey arrivalStatus(uint16_t raw, bool nwpac) {
    uint8_t day = (raw >> 11) & 1u, hour = (raw >> 6) & 0x1Fu, min = raw & 0x3Fu;
    if (hour == 31 && min == 63) return nwpac ? AZARAC_KEY("arrived_or_unknown") : AZARAC_KEY("arrival_estimated");
    if (!nwpac && day == 0 && hour == 30 && min == 62) return AZARAC_KEY("no_information");
    if (raw == 0 || hour > 23 || min > 59) return AZARAC_KEY("unrecognized_code");
    return {nullptr, 0};
}
// 津波の高さコード → 境界（m。10 分の 1 m 単位の整数で、下端は開・上端は閉。azarashi の PROFILES と同じ区分）。
// 境界を持たないコード（センチネル・「その他」）と片側だけ無い区分（「0.2m未満」の下側）は 0 で出し、呼び出し側が null を書く。
// 10 の倍数なので wf_deg の整数演算だけで済み、24bit 仮数の AVR でも host と一致する。
static void writeHeightBounds(Print& out, uint16_t code, bool nwpac) {
    int32_t lower = 0, upper = 0;
    if (nwpac) {
        switch (code) {
            case 1:   lower = 3;   upper = 10;  break;
            case 2:   lower = 10;  upper = 30;  break;
            case 3:   lower = 30;  upper = 50;  break;
            case 4:   lower = 50;  upper = 100; break;
            case 508: lower = 100;              break;
            default: break;
        }
    } else {
        switch (code) {
            case 1: upper = 2;   break;  // h < 0.2
            case 2: lower = 2;   upper = 10;  break;
            case 3: lower = 10;  upper = 30;  break;
            case 4: lower = 30;  upper = 50;  break;
            case 5: lower = 50;  upper = 100; break;
            case 6: lower = 100;              break;
            default: break;
        }
    }
    // どちらの呼び出し元でも後ろに region が続くので、常にカンマを打つ（last=false）。
    if (lower) wf_deg(out, AZARAC_KEY("height_lower_m"), 10, lower, /*last=*/false);
    else       { wk(out, AZARAC_KEY("height_lower_m")); writeRaw(out, AZARAC_KEY("null")); writeChar(out, ','); }
    if (upper) wf_deg(out, AZARAC_KEY("height_upper_m"), 10, upper, /*last=*/false);
    else       { wk(out, AZARAC_KEY("height_upper_m")); writeRaw(out, AZARAC_KEY("null")); writeChar(out, ','); }
}
#endif  // AZARAC_ENABLE_TSUNAMI || AZARAC_ENABLE_NW_PAC_TSUNAMI

// MT=43 サブタイプのシリアライザ（いずれも最後のフィールドを last=true で書いて終わる）

#if (AZARAC_ENABLE_EEW)
bool serializeEEW(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const EewData* eew = d->getEew();
    if (!eew) return false;
    
    wf_u(out, AZARAC_KEY("long_period_lower"), eew->long_period_lower);
    AZARAC_LABEL(out, "long_period_lower_label",
        qzss_dcr_jma_long_period_ground_motion_lower_limit_lookup,
        qzss_dcr_jma_long_period_ground_motion_lower_limit_en_lookup, eew->long_period_lower, false);
    wf_u(out, AZARAC_KEY("long_period_upper"), eew->long_period_upper);
    AZARAC_LABEL(out, "long_period_upper_label",
        qzss_dcr_jma_long_period_ground_motion_upper_limit_lookup,
        qzss_dcr_jma_long_period_ground_motion_upper_limit_en_lookup, eew->long_period_upper, false);
    wk(out, AZARAC_KEY("notifications")); out.print('[');
    const uint8_t notification_cap = static_cast<uint8_t>(sizeof(eew->notification) / sizeof(eew->notification[0]));
    const uint8_t notification_n = eew->notification_count > notification_cap ? notification_cap : eew->notification_count;
    for (uint8_t i = 0; i < notification_n; ++i) {
        if (i) writeChar(out, ',');
        uint16_t code = eew->notification[i];
        out.print('{');
        wf_u(out, AZARAC_KEY("code"), code);
        wf_s(out, AZARAC_KEY("label"), AZARAC_LOOKUP_LANG(qzss_dcr_jma_notification_on_disaster_prevention_lookup, qzss_dcr_jma_notification_on_disaster_prevention_en_lookup, code), /*last=*/true);
        out.print('}');
    }
    writeRaw(out, AZARAC_KEY("],"));
    writeDHM(out, AZARAC_KEY("quake_time"), eew->quake_time);
    wf_u(out, AZARAC_KEY("depth"), eew->depth);
    AZARAC_LABEL(out, "depth_label",
        qzss_dcr_jma_depth_of_hypocenter_lookup,
        qzss_dcr_jma_depth_of_hypocenter_en_lookup, eew->depth, false);
    wf_u(out, AZARAC_KEY("magnitude"), eew->magnitude);
    AZARAC_LABEL(out, "magnitude_label",
        qzss_dcr_jma_eew_magnitude_lookup,
        qzss_dcr_jma_eew_magnitude_en_lookup, eew->magnitude, false);
    wf_b(out, AZARAC_KEY("assumed_hypocenter"), eew->isAssumedHypocenter());
    wf_u(out, AZARAC_KEY("epicenter"), eew->epicenter);
    AZARAC_LABEL(out, "epicenter_label",
        qzss_dcr_jma_epicenter_and_hypocenter_lookup,
        qzss_dcr_jma_epicenter_and_hypocenter_en_lookup, eew->epicenter, false);
    wf_u(out, AZARAC_KEY("intensity_lower"), eew->intensity_lower);
    AZARAC_LABEL(out, "intensity_lower_label",
        qzss_dcr_jma_seismic_intensity_lower_limit_lookup,
        qzss_dcr_jma_seismic_intensity_lower_limit_en_lookup, eew->intensity_lower, false);
    wf_u(out, AZARAC_KEY("intensity_upper"), eew->intensity_upper);
    AZARAC_LABEL(out, "intensity_upper_label",
        qzss_dcr_jma_seismic_intensity_upper_limit_lookup,
        qzss_dcr_jma_seismic_intensity_upper_limit_en_lookup, eew->intensity_upper, false);
    wk(out, AZARAC_KEY("regions")); out.print('[');
    // regionAt(i) は i ごとに先頭バイトから数えるため、regionCount()+regionAt(i) のループより
    // ビットマップ 1 回走査の方が速い（昇順はそのまま）。
    bool first = true;
    for (uint8_t byt = 0; byt < 10; ++byt) {
        const uint8_t v = eew->region_bitmap[byt];
        if (!v) continue;
        for (uint8_t bit = 0; bit < 8; ++bit) {
            if (!(v & (0x80u >> bit))) continue;
            if (!first) writeChar(out, ',');
            first = false;
            const uint16_t code = byt * 8u + bit + 1u;
            out.print('{');
            wf_u(out, AZARAC_KEY("code"), code);
            wf_s(out, AZARAC_KEY("label"),
                AZARAC_LOOKUP_LANG(qzss_dcr_jma_eew_forecast_region_lookup, qzss_dcr_jma_eew_forecast_region_en_lookup, code), /*last=*/true);
            out.print('}');
        }
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_EEW

#if (AZARAC_ENABLE_HYPOCENTER)
bool serializeHypocenter(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const HypocenterData* hypo = d->getHypocenter();
    if (!hypo) return false;
    
    writeDHM(out, AZARAC_KEY("quake_time"), hypo->quake_time);
    wf_u(out, AZARAC_KEY("depth"),     hypo->depth);
    AZARAC_LABEL(out, "depth_label",
        qzss_dcr_jma_depth_of_hypocenter_lookup,
        qzss_dcr_jma_depth_of_hypocenter_en_lookup, hypo->depth, false);
    wf_u(out, AZARAC_KEY("magnitude"), hypo->magnitude);
    AZARAC_LABEL(out, "magnitude_label",
        qzss_dcr_jma_hypocenter_magnitude_lookup,
        qzss_dcr_jma_hypocenter_magnitude_en_lookup, hypo->magnitude, false);
    wf_u(out, AZARAC_KEY("epicenter"), hypo->epicenter);
    AZARAC_LABEL(out, "epicenter_label",
        qzss_dcr_jma_epicenter_and_hypocenter_lookup,
        qzss_dcr_jma_epicenter_and_hypocenter_en_lookup, hypo->epicenter, false);
    wk(out, AZARAC_KEY("notifications")); out.print('[');
    const uint8_t notification_cap = static_cast<uint8_t>(sizeof(hypo->notification) / sizeof(hypo->notification[0]));
    const uint8_t notification_n = hypo->notification_count > notification_cap ? notification_cap : hypo->notification_count;
    for (uint8_t i = 0; i < notification_n; ++i) {
        if (i) writeChar(out, ',');
        uint16_t code = hypo->notification[i];
        out.print('{');
        wf_u(out, AZARAC_KEY("code"), code);
        wf_s(out, AZARAC_KEY("label"), AZARAC_LOOKUP_LANG(qzss_dcr_jma_notification_on_disaster_prevention_lookup, qzss_dcr_jma_notification_on_disaster_prevention_en_lookup, code), /*last=*/true);
        out.print('}');
    }
    writeRaw(out, AZARAC_KEY("],"));
    writeLatLon(out, AZARAC_KEY("coords"), hypo->coords, /*last=*/true);
    return true;
}
#endif // AZARAC_ENABLE_HYPOCENTER

#if (AZARAC_ENABLE_SEISMIC)
bool serializeSeismic(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const SeismicData* seis = d->getSeismic();
    if (!seis) return false;
    
    writeDHM(out, AZARAC_KEY("quake_time"), seis->quake_time);
    wk(out, AZARAC_KEY("entries")); out.print('[');
    const uint8_t entry_cap = static_cast<uint8_t>(sizeof(seis->entries) / sizeof(seis->entries[0]));
    const uint8_t entry_n = seis->count > entry_cap ? entry_cap : seis->count;
    for (uint8_t i = 0; i < entry_n; ++i) {
        if (i) writeChar(out, ',');
        out.print('{');
        wf_u(out, AZARAC_KEY("intensity"), seis->entries[i].intensity_code);
        AZARAC_LABEL(out, "intensity_label",
            qzss_dcr_jma_seismic_intensity_lookup,
            qzss_dcr_jma_seismic_intensity_en_lookup, seis->entries[i].intensity_code, false);
        wf_u(out, AZARAC_KEY("prefecture"), seis->entries[i].prefecture_code);
        AZARAC_LABEL(out, "prefecture_label",
            qzss_dcr_jma_prefecture_lookup,
            qzss_dcr_jma_prefecture_en_lookup, seis->entries[i].prefecture_code, /*last=*/true);
        out.print('}');
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_SEISMIC

#if (AZARAC_ENABLE_NANKAI)
bool serializeNankai(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const NankaiData* nankai = d->getNankai();
    if (!nankai) return false;
    
    wf_u(out, AZARAC_KEY("info_code"), nankai->info_code);
    wf_s(out, AZARAC_KEY("info_code_label"),
        qzss_dcr_jma_information_serial_code_lookup(nankai->info_code));
    
    // 集約済みテキストがあればそれ、なければページ単位の情報 + hex
    if (nankai->is_aggregated) {
        wf_b(out, AZARAC_KEY("truncated"), nankai->truncated);
        wf_u(out, AZARAC_KEY("page"), nankai->page);
        wf_u(out, AZARAC_KEY("total_page"), nankai->total_page);
        wk(out, AZARAC_KEY("text_utf8"));
        if (nankai->aggregated_len > 0 && nankai->aggregated_text_ptr) {
            constexpr uint16_t max_len = static_cast<uint16_t>(NankaiPageBuffer::MAX_PAGES) * NankaiPageBuffer::TEXT_PER_PAGE;
            const uint16_t len = nankai->aggregated_len > max_len ? max_len : nankai->aggregated_len;
            writeStrUtf8(out, std::string_view(nankai->aggregated_text_ptr, len));
        } else {
            // 集約済みスキーマと単ページスキーマを排他に保つため text_hex[] へフォールバックしない
            writeRaw(out, AZARAC_KEY("\"\""));
        }
    } else {
        wf_u(out, AZARAC_KEY("page"), nankai->page);
        wf_u(out, AZARAC_KEY("total_page"), nankai->total_page);
        wk(out, AZARAC_KEY("text_hex")); out.print('[');
        for (uint8_t i = 0; i < 18; ++i) {
            if (i) writeChar(out, ',');
            writeHex(out, nankai->text[i]);
        }
        out.print(']');
    }
    return true;
}
#endif // AZARAC_ENABLE_NANKAI

#if (AZARAC_ENABLE_TSUNAMI)
bool serializeTsunami(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const TsunamiData* tsunami = d->getTsunami();
    if (!tsunami) return false;
    
    wf_u(out, AZARAC_KEY("warning_code"), tsunami->warning_code);
    AZARAC_LABEL(out, "warning_code_label",
        qzss_dcr_jma_tsunami_warning_code_lookup,
        qzss_dcr_jma_tsunami_warning_code_en_lookup, tsunami->warning_code, false);
    wk(out, AZARAC_KEY("notifications")); out.print('[');
    const uint8_t notification_cap = static_cast<uint8_t>(sizeof(tsunami->notification) / sizeof(tsunami->notification[0]));
    const uint8_t notification_n = tsunami->notification_count > notification_cap ? notification_cap : tsunami->notification_count;
    for (uint8_t i = 0; i < notification_n; ++i) {
        if (i) writeChar(out, ',');
        uint16_t code = tsunami->notification[i];
        out.print('{');
        wf_u(out, AZARAC_KEY("code"), code);
        wf_s(out, AZARAC_KEY("label"), AZARAC_LOOKUP_LANG(qzss_dcr_jma_notification_on_disaster_prevention_lookup, qzss_dcr_jma_notification_on_disaster_prevention_en_lookup, code), /*last=*/true);
        out.print('}');
    }
    writeRaw(out, AZARAC_KEY("],"));
    wk(out, AZARAC_KEY("entries")); out.print('[');
    const uint8_t entry_cap = static_cast<uint8_t>(sizeof(tsunami->entries) / sizeof(tsunami->entries[0]));
    const uint8_t entry_n = tsunami->count > entry_cap ? entry_cap : tsunami->count;
    for (uint8_t i = 0; i < entry_n; ++i) {
        if (i) writeChar(out, ',');
        const TsunamiEntry& e = tsunami->entries[i];
        out.print('{');
        uint16_t raw = e.arrival_time_raw;
        const JsonKey st = arrivalStatus(raw, /*nwpac=*/false);
        wf_u(out, AZARAC_KEY("arrival_time_raw"), raw);
        if (st.p) {
            wf_s(out, AZARAC_KEY("arrival_status"), st);
            wk(out, AZARAC_KEY("arrival_time")); writeRaw(out, AZARAC_KEY("null")); writeChar(out, ',');
        } else {
            wk(out, AZARAC_KEY("arrival_status")); writeRaw(out, AZARAC_KEY("null")); writeChar(out, ',');
            writeDHM(out, AZARAC_KEY("arrival_time"), e.arrival_time);
        }
        wf_u(out, AZARAC_KEY("height"),           e.height_code);
        AZARAC_LABEL(out, "height_label",
            qzss_dcr_jma_tsunami_height_lookup,
            qzss_dcr_jma_tsunami_height_en_lookup, e.height_code, false);
        writeHeightBounds(out, e.height_code, /*nwpac=*/false);
        wf_u(out, AZARAC_KEY("region"),           e.region_code);
        wf_s(out, AZARAC_KEY("region_label"),
            AZARAC_LOOKUP_LANG(qzss_dcr_jma_tsunami_forecast_region_lookup, qzss_dcr_jma_tsunami_forecast_region_en_lookup, e.region_code), /*last=*/true);
        out.print('}');
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_TSUNAMI

#if (AZARAC_ENABLE_NW_PAC_TSUNAMI)
bool serializeNwPacTsu(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const NwPacTsunamiData* nw_pac = d->getNwPac();
    if (!nw_pac) return false;
    
    wf_u(out, AZARAC_KEY("potential"), nw_pac->potential);
    wf_s(out, AZARAC_KEY("potential_label"),
        qzss_dcr_jma_tsunamigenic_potential_en_lookup(nw_pac->potential));
    wk(out, AZARAC_KEY("entries")); out.print('[');
    const uint8_t entry_cap = static_cast<uint8_t>(sizeof(nw_pac->entries) / sizeof(nw_pac->entries[0]));
    const uint8_t entry_n = nw_pac->count > entry_cap ? entry_cap : nw_pac->count;
    for (uint8_t i = 0; i < entry_n; ++i) {
        if (i) writeChar(out, ',');
        const NwPacTsunamiEntry& e = nw_pac->entries[i];
        out.print('{');
        uint16_t raw = e.arrival_time_raw;
        const JsonKey st = arrivalStatus(raw, /*nwpac=*/true);
        wf_u(out, AZARAC_KEY("arrival_time_raw"), raw);
        if (st.p) {
            wf_s(out, AZARAC_KEY("arrival_status"), st);
            wk(out, AZARAC_KEY("arrival_time")); writeRaw(out, AZARAC_KEY("null")); writeChar(out, ',');
        } else {
            wk(out, AZARAC_KEY("arrival_status")); writeRaw(out, AZARAC_KEY("null")); writeChar(out, ',');
            writeDHM(out, AZARAC_KEY("arrival_time"), e.arrival_time);
        }
        wf_u(out, AZARAC_KEY("height"),           e.height_code);
        wf_s(out, AZARAC_KEY("height_label"),
            qzss_dcr_jma_northwest_pacific_tsunami_height_en_lookup(e.height_code));
        writeHeightBounds(out, e.height_code, /*nwpac=*/true);
        wf_u(out, AZARAC_KEY("region"),           e.region_code);
        wf_s(out, AZARAC_KEY("region_label"),
            qzss_dcr_jma_coastal_region_en_lookup(e.region_code), /*last=*/true);
        out.print('}');
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_NW_PAC_TSUNAMI

#if (AZARAC_ENABLE_VOLCANO)
bool serializeVolcano(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const VolcanoData* vol = d->getVolcano();
    if (!vol) return false;
    
    wf_u(out, AZARAC_KEY("ambiguity"),     vol->ambiguity);
    // 日本語版を持たない英語専用表なので言語非依存（_label_en は出さない）。
    wf_s(out, AZARAC_KEY("ambiguity_label"),
        qzss_dcr_jma_ambiguity_of_activity_time_en_lookup(vol->ambiguity));
    writeDHM(out, AZARAC_KEY("activity_time"), vol->activity_time);
    wf_u(out, AZARAC_KEY("warning_code"),  vol->warning_code);
    AZARAC_LABEL(out, "warning_code_label",
        qzss_dcr_jma_volcanic_warning_code_lookup,
        qzss_dcr_jma_volcanic_warning_code_en_lookup, vol->warning_code, false);
    wf_u(out, AZARAC_KEY("volcano_name"),  vol->volcano_name);
    AZARAC_LABEL(out, "volcano_name_label",
        qzss_dcr_jma_volcano_name_lookup,
        qzss_dcr_jma_volcano_name_en_lookup, vol->volcano_name, false);
    wk(out, AZARAC_KEY("local_govs")); out.print('[');
    const uint8_t lg_cap = static_cast<uint8_t>(sizeof(vol->local_govs) / sizeof(vol->local_govs[0]));
    const uint8_t lg_n = vol->lg_count > lg_cap ? lg_cap : vol->lg_count;
    for (uint8_t i = 0; i < lg_n; ++i) {
        if (i) writeChar(out, ',');
        out.print('{');
        wf_u(out, AZARAC_KEY("code"), vol->local_govs[i]);
        wf_s(out, AZARAC_KEY("label"),
            AZARAC_LOOKUP_LANG(qzss_dcr_jma_local_government_lookup, qzss_dcr_jma_local_government_en_lookup, vol->local_govs[i]), /*last=*/true);
        out.print('}');
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_VOLCANO

#if (AZARAC_ENABLE_ASH_FALL)
bool serializeAshFall(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const AshFallData* ash = d->getAshFall();
    if (!ash) return false;
    
    writeDHM(out, AZARAC_KEY("activity_time"), ash->activity_time);
    wf_u(out, AZARAC_KEY("warning_type"), ash->warning_type);
    AZARAC_LABEL(out, "warning_type_label",
        qzss_dcr_jma_ash_fall_warning_type_lookup,
        qzss_dcr_jma_ash_fall_warning_type_en_lookup, ash->warning_type, false);
    wf_u(out, AZARAC_KEY("volcano_name"), ash->volcano_name);
    AZARAC_LABEL(out, "volcano_name_label",
        qzss_dcr_jma_volcano_name_lookup,
        qzss_dcr_jma_volcano_name_en_lookup, ash->volcano_name, false);
    wk(out, AZARAC_KEY("entries")); out.print('[');
    const uint8_t entry_cap = static_cast<uint8_t>(sizeof(ash->entries_time) / sizeof(ash->entries_time[0]));
    const uint8_t entry_n = ash->count > entry_cap ? entry_cap : ash->count;
    for (uint8_t i = 0; i < entry_n; ++i) {
        if (i) writeChar(out, ',');
        out.print('{');
        wf_u(out, AZARAC_KEY("arrival_time_code"), ash->entries_time[i]);
        AZARAC_LABEL(out, "arrival_time_label",
            qzss_dcr_jma_expected_ash_fall_time_lookup,
            qzss_dcr_jma_expected_ash_fall_time_en_lookup, ash->entries_time[i], false);
        wf_u(out, AZARAC_KEY("warning_code"), ash->entries_code[i]);
        AZARAC_LABEL(out, "warning_code_label",
            qzss_dcr_jma_ash_fall_warning_code_lookup,
            qzss_dcr_jma_ash_fall_warning_code_en_lookup, ash->entries_code[i], false);
        wf_u(out, AZARAC_KEY("local_gov"), ash->entries_lg[i]);
        AZARAC_LABEL(out, "local_gov_label",
            qzss_dcr_jma_local_government_lookup,
            qzss_dcr_jma_local_government_en_lookup, ash->entries_lg[i], /*last=*/true);
        out.print('}');
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_ASH_FALL

#if (AZARAC_ENABLE_WEATHER)
bool serializeWeather(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const WeatherData* wx = d->getWeather();
    if (!wx) return false;
    
    wf_u(out, AZARAC_KEY("warning_state"), wx->warning_state);
    AZARAC_LABEL(out, "warning_state_label",
        qzss_dcr_jma_weather_warning_state_lookup,
        qzss_dcr_jma_weather_warning_state_en_lookup, wx->warning_state, false);
    wk(out, AZARAC_KEY("entries")); out.print('[');
    const uint8_t entry_cap = static_cast<uint8_t>(sizeof(wx->entries) / sizeof(wx->entries[0]));
    const uint8_t entry_n = wx->count > entry_cap ? entry_cap : wx->count;
    for (uint8_t i = 0; i < entry_n; ++i) {
        if (i) writeChar(out, ',');
        const WeatherEntry& e = wx->entries[i];
        out.print('{');
        wf_u(out, AZARAC_KEY("sub_category"), e.sub_category);
        AZARAC_LABEL(out, "sub_category_label",
            qzss_dcr_jma_weather_related_disaster_sub_category_lookup,
            qzss_dcr_jma_weather_related_disaster_sub_category_en_lookup, e.sub_category, false);
        wf_u(out, AZARAC_KEY("region"), e.region_code);
        wf_s(out, AZARAC_KEY("region_label"),
            AZARAC_LOOKUP_LANG(qzss_dcr_jma_weather_forecast_region_lookup, qzss_dcr_jma_weather_forecast_region_en_lookup, e.region_code), /*last=*/true);
        out.print('}');
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_WEATHER

#if (AZARAC_ENABLE_FLOOD)
bool serializeFlood(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const FloodData* flood = d->getFlood();
    if (!flood) return false;
    
    wk(out, AZARAC_KEY("entries")); out.print('[');
    const uint8_t entry_cap = static_cast<uint8_t>(sizeof(flood->entries) / sizeof(flood->entries[0]));
    const uint8_t entry_n = flood->count > entry_cap ? entry_cap : flood->count;
    for (uint8_t i = 0; i < entry_n; ++i) {
        if (i) writeChar(out, ',');
        const FloodEntry& e = flood->entries[i];
        out.print('{');
        wf_u(out, AZARAC_KEY("warning_level"), e.warning_level);
        AZARAC_LABEL(out, "warning_level_label",
            qzss_dcr_jma_flood_warning_level_lookup,
            qzss_dcr_jma_flood_warning_level_en_lookup, e.warning_level, false);
        wf_u64(out, AZARAC_KEY("region"), e.region_code);
        wf_s(out, AZARAC_KEY("region_label"),
            AZARAC_LOOKUP_LANG(qzss_dcr_jma_flood_forecast_region_lookup, qzss_dcr_jma_flood_forecast_region_en_lookup, e.region_code), /*last=*/true);
        out.print('}');
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_FLOOD

#if (AZARAC_ENABLE_MARINE)
bool serializeMarine(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const MarineData* marine = d->getMarine();
    if (!marine) return false;
    
    wk(out, AZARAC_KEY("entries")); out.print('[');
    const uint8_t entry_cap = static_cast<uint8_t>(sizeof(marine->entries) / sizeof(marine->entries[0]));
    const uint8_t entry_n = marine->count > entry_cap ? entry_cap : marine->count;
    for (uint8_t i = 0; i < entry_n; ++i) {
        if (i) writeChar(out, ',');
        const MarineEntry& e = marine->entries[i];
        out.print('{');
        wf_u(out, AZARAC_KEY("warning_code"), e.warning_code);
        AZARAC_LABEL(out, "warning_code_label",
            qzss_dcr_jma_marine_warning_code_lookup,
            qzss_dcr_jma_marine_warning_code_en_lookup, e.warning_code, false);
        wf_u(out, AZARAC_KEY("region"), e.region_code);
        wf_s(out, AZARAC_KEY("region_label"),
            AZARAC_LOOKUP_LANG(qzss_dcr_jma_marine_forecast_region_lookup, qzss_dcr_jma_marine_forecast_region_en_lookup, e.region_code), /*last=*/true);
        out.print('}');
    }
    out.print(']');
    return true;
}
#endif // AZARAC_ENABLE_MARINE

#if (AZARAC_ENABLE_TYPHOON)
bool serializeTyphoon(const Mt43Data* d, Print& out) {
    using namespace azaraC::def;
    
    const TyphoonData* typh = d->getTyphoon();
    if (!typh) return false;
    
    writeDHM(out, AZARAC_KEY("reference_time"), typh->reference_time);
    wf_u(out, AZARAC_KEY("ref_type"), typh->ref_type);
    AZARAC_LABEL(out, "ref_type_label",
        qzss_dcr_jma_typhoon_reference_time_type_lookup,
        qzss_dcr_jma_typhoon_reference_time_type_en_lookup, typh->ref_type, false);
    wf_u(out, AZARAC_KEY("elapsed"),   typh->elapsed);
    AZARAC_LABEL(out, "elapsed_label",
        qzss_dcr_jma_typhoon_elapsed_time_from_reference_time_lookup,
        qzss_dcr_jma_typhoon_elapsed_time_from_reference_time_en_lookup, typh->elapsed, false);
    wf_u(out, AZARAC_KEY("number"),    typh->number);
    AZARAC_LABEL(out, "number_label",
        qzss_dcr_jma_typhoon_number_lookup,
        qzss_dcr_jma_typhoon_number_en_lookup, typh->number, false);
    wf_u(out, AZARAC_KEY("scale"),     typh->scale);
    AZARAC_LABEL(out, "scale_label",
        qzss_dcr_jma_typhoon_scale_category_lookup,
        qzss_dcr_jma_typhoon_scale_category_en_lookup, typh->scale, false);
    wf_u(out, AZARAC_KEY("intensity"), typh->intensity);
    AZARAC_LABEL(out, "intensity_label",
        qzss_dcr_jma_typhoon_intensity_category_lookup,
        qzss_dcr_jma_typhoon_intensity_category_en_lookup, typh->intensity, false);
    // 台風中心座標（LatLon: 41 bit の DMS 形式）
    writeLatLon(out, AZARAC_KEY("coords"), typh->coords);
    // 中心気圧（11 bit、hPa）
    wf_u(out, AZARAC_KEY("pressure"), typh->pressure);
    AZARAC_LABEL(out, "pressure_label",
        qzss_dcr_jma_typhoon_central_pressure_lookup,
        qzss_dcr_jma_typhoon_central_pressure_en_lookup, typh->pressure, false);
    // 最大風速（7 bit、m/s）
    wf_u(out, AZARAC_KEY("max_wind"), typh->max_wind);
    AZARAC_LABEL(out, "max_wind_label",
        qzss_dcr_jma_typhoon_maximum_wind_speed_lookup,
        qzss_dcr_jma_typhoon_maximum_wind_speed_en_lookup, typh->max_wind, false);
    // 最大瞬間風速（7 bit、m/s）
    wf_u(out, AZARAC_KEY("max_gust"), typh->max_gust);
    AZARAC_LABEL(out, "max_gust_label",
        qzss_dcr_jma_typhoon_maximum_gust_wind_speed_lookup,
        qzss_dcr_jma_typhoon_maximum_gust_wind_speed_en_lookup, typh->max_gust, /*last=*/true);
    return true;
}
#endif // AZARAC_ENABLE_TYPHOON

} // namespace internal
} // namespace azaraC
