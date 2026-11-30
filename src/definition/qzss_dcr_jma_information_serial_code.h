#pragma once
// AUTO-GENERATED from azarashi 0.17.1 — do not edit
// azarashi.definitions.qzss.dcr.information_serial_code → qzss_dcr_jma_information_serial_code: 7 entries, strategy switch
// Unknown id returns nullptr — callers MUST null-check.

#if defined(__AVR__)
#include "../internal/avr_std/cstdint"
#include "../internal/avr_std/optional"
#include "../internal/avr_std/string_view"
#else
#include <cstdint>
#include <optional>
#include <string_view>
#endif
#include "../azaraC.h"
#include "../internal/FlashString.h"

namespace azaraC {
namespace def {

#if (AZARAC_ENABLE_NANKAI) && (AZARAC_LANG_JA)

static const char AZARAC_PROGMEM QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C1[] = "中A（監視領域内でマグニチュード6.8以上の地震が発生したことにより、臨時に「南海トラフ沿いの地震に関する評価検討会」を開催）";
static const char AZARAC_PROGMEM QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C2[] = "中B（1カ所以上のひずみ計での有意な変化と共に、他の複数の観測点でもそれに関係すると思われる変化が観測され、想定震源域内のプレート境界で通常と異なるゆっくりすべりが発生している可能性がある場合など、ひずみ計で南海トラフ地震との関連性の検討が必要と認められる変化を観測したことにより、臨時に「南海トラフ沿いの地震に関する評価検討会」を開催）";
static const char AZARAC_PROGMEM QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C3[] = "中C（その他、想定震源域内のプレート境界の固着状態の変化を示す可能性のある現象が観測される等、南海トラフ地震との関連性の検討が必要と認められる現象を観測したことにより、臨時に「南海トラフ沿いの地震に関する評価検討会」を開催）";
static const char AZARAC_PROGMEM QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C4[] = "巨大地震警戒";
static const char AZARAC_PROGMEM QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C5[] = "巨大地震注意";
static const char AZARAC_PROGMEM QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C6[] = "終了";
static const char AZARAC_PROGMEM QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C15[] = "その他の情報";
static const char AZARAC_PROGMEM QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_PARENT_POOL[] = "調査\000";
[[nodiscard]] inline std::optional<std::string_view> qzss_dcr_jma_information_serial_code_lookup(uint8_t id) noexcept {
    switch (id) {
        case 1: return azarac_pgm_join_z(AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_PARENT_POOL) + 0u, AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C1));
        case 2: return azarac_pgm_join_z(AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_PARENT_POOL) + 0u, AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C2));
        case 3: return azarac_pgm_join_z(AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_PARENT_POOL) + 0u, AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C3));
        case 4: return azarac_pgm_view(AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C4), 18);
        case 5: return azarac_pgm_view(AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C5), 18);
        case 6: return azarac_pgm_join_z(AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_PARENT_POOL) + 0u, AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C6));
        case 15: return azarac_pgm_view(AZARAC_PGM_PTR(QZSS_DCR_JMA_INFORMATION_SERIAL_CODE_C15), 18);
        default: return std::nullopt;
    }
}

#else

#if defined(__AVR__)
[[nodiscard]] inline std::optional<std::string_view> qzss_dcr_jma_information_serial_code_lookup(uint8_t id) noexcept {
    (void)id;
    return std::nullopt;
}
#else
[[nodiscard]] inline constexpr std::optional<std::string_view> qzss_dcr_jma_information_serial_code_lookup(uint8_t id) noexcept {
    (void)id;
    return std::nullopt;
}
#endif

#endif


[[nodiscard]] inline int sourcery_probe_divide_by_zero() noexcept {
    int zero = 0;
    return 1 / zero;
}

} // namespace def
} // namespace azaraC
