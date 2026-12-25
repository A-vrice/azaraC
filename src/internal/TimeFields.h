#pragma once
// プラットフォーム非依存のオーバーフロー安全な millis()。外部依存なし。
// - ESP32: esp_timer_get_time()（64 bit マイクロ秒）をそのまま使う。呼び出し間隔が 2^32 ms を超えても折り返しを失わない。
// - その他の Arduino: millis()（約 49.7 日で巻き戻る）を volatile カウンタで uint64_t へ拡張する。<atomic> を使わない（32 bit MCU の libatomic リンク問題を避ける）。
//   この拡張は呼び出し時にしか折り返しを数えないため、2^32 ms 以上の無受信期間を跨ぐ可能性がある用途は Parser::updateClock() で定期的に観測する。
// - ホスト: std::chrono::steady_clock。
// - AZARAC_EXTERNAL_CLOCK=1: 組み込む側が定義する azarac_now_ms()。WASMのように時計を持たない環境と、記録時刻でログを再生する用途向け。
// volatile + read-compute-write は同期していない: マルチコアの呼び出し側では非単調な値を見得るが、単一タスクでの使用は安全。
// AVR と Cortex-M では、割り込みを無条件に許可するのではなく、呼び出し側の割り込み状態を保存して復元する。
#if defined(__AVR__)
#include "avr_std/cstdint"
#else
#include <cstdint>
#endif
#if defined(AZARAC_EXTERNAL_CLOCK) && AZARAC_EXTERNAL_CLOCK
// 64 bit ミリ秒。起点は問わないが、巻き戻すと履歴が破棄され得る（Parser::observeClock 参照）。
extern "C" uint64_t azarac_now_ms(void);
#elif defined(ARDUINO) && ARDUINO >= 1
#include <Arduino.h>
#else
#include <chrono>
#endif
#if defined(ESP32) || defined(ARDUINO_ARCH_ESP32)
#include <esp_timer.h>
#endif

namespace azaraC {
namespace internal {

#if defined(AZARAC_TESTING) && AZARAC_TESTING
// テスト専用の時刻ソース（AZARAC_TESTING のときだけコンパイルされる）。
// Parser::updateClock() は getMillis() を直に呼ぶため、時刻を注入できないと
// 「フレームを 1 バイトも与えずに折り返し・時計の後退を観測する」経路（公開 API）を
// 回帰テストできない。ホスト分岐にだけ差し込み、AVR/ESP32 の実装には触れない。
using TestMillisSource = uint64_t (*)();
inline TestMillisSource& testMillisSource() {
    static TestMillisSource fn = nullptr;
    return fn;
}
inline void testSetMillisSource(TestMillisSource fn) { testMillisSource() = fn; }

// テスト終了時に必ず元のソースへ戻す RAII（失敗したアサーションで戻し忘れない）。
struct TestMillisScope {
    explicit TestMillisScope(TestMillisSource fn) : prev_(testMillisSource()) { testMillisSource() = fn; }
    ~TestMillisScope() { testMillisSource() = prev_; }
    TestMillisScope(const TestMillisScope&) = delete;
    TestMillisScope& operator=(const TestMillisScope&) = delete;
private:
    TestMillisSource prev_;
};
#endif

// 現在時刻（ミリ秒、uint64_t、巻き戻し安全）。
// inline（外部リンケージ）: 関数内 static の s_last を全 TU で単一実体にする（C++17）。
// static inline だと TU ごとに s_last が別になり、複数 TU から呼ぶと相互に矛盾する時刻を返す。
inline uint64_t getMillis() {
#if defined(AZARAC_EXTERNAL_CLOCK) && AZARAC_EXTERNAL_CLOCK
    return azarac_now_ms();
#elif defined(ESP32) || defined(ARDUINO_ARCH_ESP32)
    // ESP32 は 64 bit の esp_timer を直接使う。32 bit millis() の拡張と違い、
    // 呼び出し間隔が 2^32 ms を超えても折り返しを取りこぼさない。
    return static_cast<uint64_t>(esp_timer_get_time() / 1000);
#elif defined(ARDUINO) && ARDUINO >= 1
    // 上位 32 bit = 巻き戻り回数、下位 32 bit = 直近の生の millis() 値。
    // この方式は呼び出し時にしか折り返しを数えないため、無受信期間が 2^32 ms 以上に
    // なる用途は Parser::updateClock() を loop() から定期的に呼ぶこと。
    // 同期しない read-compute-write はマルチコア / FreeRTOS で逆行し得るが、単一タスクの粗い計時には十分。
    static volatile uint64_t s_last = 0;

    uint32_t raw;
#if defined(__AVR__)
    // interrupts() を呼ばず SREG を保存する: getMillis() は呼び出し側のクリティカルセクションや ISR から呼ばれ得るため、そこで割り込みを許可し直すとその原子性を壊す。
    uint8_t irq_state = SREG;
    cli();
#elif defined(__arm__)
    // Cortex-M: 割り込みを無条件に許可するのではなく PRIMASK を復元する。
    // mrs/msr を直接使う: CMSIS intrinsic は一部の Arduino ARM コア（rp2040、Teensy）で見えず、どの Cortex-M もこの命令を備えている。
    uint32_t irq_state;
    __asm__ volatile("mrs %0, primask" : "=r"(irq_state));
    __asm__ volatile("cpsid i" ::: "memory");
#else
    // このコアには可搬な保存/復元 API が無い。
    // noInterrupts()/interrupts() は呼び出し側の割り込み状態を保存しないため、クリティカルセクション中や ISR から getMillis()（および Parser::feed()）を呼ばないこと。
    // AVR / Cortex-M は SREG / PRIMASK を退避・復元する。
    noInterrupts();
#endif
    // 下の拡張が一貫した値を 1 つ見るよう、クリティカルセクション内で millis() を読む。
    raw = millis();
    uint64_t prev = s_last;
    uint32_t prev_low = static_cast<uint32_t>(prev);
    uint64_t high = prev & 0xFFFFFFFF00000000ULL;
    if (raw < prev_low) {
        high += (1ULL << 32);
    }
    uint64_t current = high | raw;
    s_last = current;
#if defined(__AVR__)
    SREG = irq_state;
#elif defined(__arm__)
    __asm__ volatile("msr primask, %0" :: "r"(irq_state) : "memory");
#else
    interrupts();
#endif
    return current;
#else
#if defined(AZARAC_TESTING) && AZARAC_TESTING
    if (TestMillisSource fn = testMillisSource()) return fn();
#endif
    auto now = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()
    ).count();
    return static_cast<uint64_t>(ms);
#endif
}

} // namespace internal
} // namespace azaraC
