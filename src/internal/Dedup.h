#pragma once
// 重複排除 — アプリケーションノートv2 の手順③④'（原PDF p.23–25）に従う。
//
// 同一性は MT～VN（フレーム bit 8..219 = 212 bit）の CRC-24Q（付属フローチャートも「MT～Vnの212bitについて比較する」と明記）。
// 鍵に含めないもの:
//   - プリアンブル（bit 0..7）と Reserved（bit 220..225）: 放送で巡回する（A→B→C、Reserved は 16 値）ため、含めると 1 情報が分裂する。
//   - svid: 250 bit のフレームに衛星 ID は無い（NMEA/UBX ヘッダ由来の別レイヤ）ので、含めると中継衛星ごとに同じ情報を再通知する。
//   - MT=44 の SD（SDMT bit 14 + SDM bit 15..23）: QZS 事務局回答の照合範囲「MT および CAMF〜EM」に含まれないため、ゼロにしてから digest を取る（Decoder::messageIdentity）。
// 呼び出し側が MT～VN の digest を `identity` として渡す（Parser::handleFrame 参照）。
//
// 履歴は手順④' のとおり有効時間で失効し、窓は災害種別ごと（原PDF p.26–27、internal/DedupWindow.h）。
// 表に無いカテゴリは AZARAC_DEDUP_WINDOW_MS。
// 満杯時は最終受信が最も古い 1 件を追い出す。
// 窓内の情報は再受信で時刻が更新されるため押し出されず、容量不足は「再通知」として現れる（警報は落ちない）。

#include "../azaraC_config.h"  // AZARAC_DEDUP_SLOTS の単一の定義元
#include "MtCommonTypes.h"      // 共通の整数型（cstdint の AVR 分岐はここ）
#if AZARAC_ENABLE_DEDUP
static_assert(AZARAC_DEDUP_SLOTS > 0, "AZARAC_DEDUP_SLOTS must be > 0");
#endif
#if defined(__AVR__)
#include "avr_std/cstring"
#else
#include <cstring>
#endif

namespace azaraC {
namespace internal {

// 1 情報の identity: msg_type (6 bit) + MT～VN の digest (24 bit) を 1 ワードに詰める（スロット 8 B = identity 4 B + last-seen 4 B）。
// 受信衛星・受信時刻は含まない。
// 合成鍵の payload は bits 0..29。bit 30 が合成判別子、bit 31 は VALID なので、実鍵（bits 24..29 が msg_type、bit 30 は常に 0）とは値が一致しても衝突しない。
constexpr uint32_t kSyntheticPayloadMask = 0x3FFFFFFFu;

struct DedupKey {
    uint8_t  msg_type;
    uint32_t identity;   // MT～VN (bit 8..219) の CRC-24Q
    // 集約後の南海トラフは情報自身のトークンで識別する（Message が手渡す電文 CRC は、ページ集合を完成させただけの電文のヘッダ由来で情報を識別しない）。
    // タグ付きの鍵は電文鍵と一致しない。
    bool     synthetic = false;

    constexpr uint32_t packed() const {
        return synthetic
            ? (SYNTHETIC | (identity & kSyntheticPayloadMask))
            : (((uint32_t)msg_type << 24) | (identity & 0xFFFFFFu));
    }

private:
    static constexpr uint32_t SYNTHETIC = 0x40000000u;  // bit 30（msg_type は bits 24-29）
};

// 情報自身のトークンで識別する情報（南海トラフ地震）の鍵。
// identity = {info_code, information_type, report_classification, report time}（NankaiPageKey 参照）。
constexpr inline DedupKey dedupEventKey(uint32_t token) {
    return DedupKey{0, token & kSyntheticPayloadMask, true};
}

// 事象（NankaiPageKey）の 29 ビットをそのまま鍵にする:
// Is 4 + It 2 + Rc 3 + month 4 + day 5 + hour 5 + minute 6 = 29。
// フィールド幅は電文と同じなので 7 つ揃えば衝突しない。
// It を含めるのは NankaiPageKey と同じ理由（発表と取消を同一事象に潰さない）。
// Rc を含めるのは訓練/試験（7）が実警報（2）を抑止するのを防ぐため。
// bits 29 は未使用、bit 30 は SYNTHETIC、bit 31 は VALID なので、合成鍵の payload 30 bit に収まる。
constexpr inline uint32_t dedupEventToken(uint8_t info_code, uint8_t information_type, uint8_t month,
                                          uint8_t day, uint8_t hour, uint8_t minute,
                                          uint8_t report_classification) {
    return ((uint32_t)(report_classification & 0x7u) << 26)
         | ((uint32_t)(information_type & 0x3u) << 24)
         | ((uint32_t)(info_code & 0x0Fu) << 20)
         | ((uint32_t)(month & 0x0Fu) << 16)
         | ((uint32_t)(day   & 0x1Fu) << 11)
         | ((uint32_t)(hour  & 0x1Fu) << 6)
         | ((uint32_t)(minute & 0x3Fu));
}

// 固定長のセット連想テーブル: 1 セット WAYS エントリで、セットは内容の安価なハッシュで選ぶ。
// 1 判定のコストは高々 WAYS で、AZARAC_DEDUP_SLOTS には比例しない（平坦走査は生きた情報が少数でも全容量を歩く — benchmark が CHURN_NANOS_PER_OP として報告する経路）。
// セット内の追い出し対象は最終受信が最も古いもの。
#if AZARAC_ENABLE_DEDUP
// 下の uint8_t / uint16_t へ黙って切り詰められると、後続の assert を素通りして 0 セットの表ができる。
static_assert(AZARAC_DEDUP_WAYS >= 1 && AZARAC_DEDUP_WAYS <= 255,
              "AZARAC_DEDUP_WAYS must be in 1..255");
static_assert(AZARAC_DEDUP_SLOTS >= AZARAC_DEDUP_WAYS && AZARAC_DEDUP_SLOTS / AZARAC_DEDUP_WAYS <= 32768,
              "AZARAC_DEDUP_SLOTS / AZARAC_DEDUP_WAYS must be in 1..32768");
static constexpr uint8_t  DEDUP_WAYS = AZARAC_DEDUP_WAYS;
static constexpr uint16_t DEDUP_SETS = AZARAC_DEDUP_SLOTS / DEDUP_WAYS;
static_assert(AZARAC_DEDUP_SLOTS % DEDUP_WAYS == 0,
              "AZARAC_DEDUP_SLOTS must be a multiple of AZARAC_DEDUP_WAYS");
static_assert((DEDUP_SETS & (DEDUP_SETS - 1)) == 0,
              "AZARAC_DEDUP_SLOTS / AZARAC_DEDUP_WAYS must be a power of two");

class DedupFilter {
public:
    DedupFilter() { reset(); }

    // window_ms 以内に受信済みなら true。
    // 手順④' のとおり、どちらの場合も last-seen を更新する（情報有効時間は重複した場合にも更新され、最後に同情報を受信してから一定時間有効）。
    bool isDuplicate(const DedupKey& key, uint32_t now_ms, uint32_t window_ms);

    // 通知できなかった情報だけを履歴から外し、再送時の通知を残す。
    void remove(const DedupKey& key);

    void reset();

private:
    // bit 31 が有効エントリの印: msg_type は bits 24-29 しか使わないので実鍵がこれを立てることはなく、全ゼロの表は空として読める。
    static constexpr uint32_t VALID = 0x80000000u;

    struct Entry {
        uint32_t content;        // VALID | packed identity、0 は未使用
        uint32_t last_seen_ms;   // 最新模式を受信した時刻
    };

    // RAM 予算はここで決まる（AZARAC_DEDUP_SLOTS × 8 B）。
    // 鍵を広げる・svid を足す・窓を保存する変更は必ずこの assert に当たるので、黙って増えない。
    static_assert(sizeof(Entry) == 8,
                  "DedupFilter::Entry must stay 8 bytes: identity 4 B + last_seen 4 B. "
                  "A wider key (e.g. storing svid) multiplies the RAM of every slot.");

    Entry _ring[DEDUP_SETS][DEDUP_WAYS];
};
#else
// AZARAC_ENABLE_DEDUP=0: 状態を持たない。Parser の RAM から AZARAC_DEDUP_SLOTS x 8 B が消える。
// 呼び出し側（Parser）を #if で汚さないよう、同じインタフェースだけを残す。
// 重複排除が無いので、同一情報の再放送はそのまま feed() == true として出る。
// 例外は南海トラフで、完成済みページ集合は集約バッファを保持している間は再出力されない。
// ただし完成済みバッファの寿命は重複ページで延びない（NankaiPageBuffer 参照）ため、
// 完成から60秒超で失効し、全ページを再受信すれば改めて通知される。
class DedupFilter {
public:
    DedupFilter() = default;

    bool isDuplicate(const DedupKey& /*key*/, uint32_t /*now_ms*/, uint32_t /*window_ms*/) {
        return false;
    }

    void remove(const DedupKey& /*key*/) {}

    void reset() {}
};
#endif

} // namespace internal
} // namespace azaraC
