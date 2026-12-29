// azaraC を WebAssembly から使うための C ABI。呼び出し側は azarac.mjs。
// ヒープも標準入出力も使わないため、WASI を含む import は 0 個になる（test/wasm.test.mjs が検査する）。

#if !defined(AZARAC_EXTERNAL_CLOCK) || !AZARAC_EXTERNAL_CLOCK
#error "build with -DAZARAC_EXTERNAL_CLOCK=1 (see wasm/build.sh)"
#endif

#include "azaraC.h"

#include <cstddef>
#include <cstdint>
#include <new>

#define AZARAC_WASM_EXPORT(name) extern "C" __attribute__((export_name(#name)))

namespace {

constexpr uint32_t kInputCapacity = 4096;
// 南海トラフの集約本文（63 ページ x 18 B）がすべて \u00XX に展開されても収まる大きさ。
constexpr uint32_t kOutputCapacity = 32768;

uint8_t  g_input[kInputCapacity];
char     g_output[kOutputCapacity];
uint64_t g_now_ms = 0;

azaraC::Parser  g_parser;
azaraC::Message g_message;

} // namespace

extern "C" uint64_t azarac_now_ms(void) { return g_now_ms; }

AZARAC_WASM_EXPORT(azarac_input) uint8_t* azarac_input() { return g_input; }
AZARAC_WASM_EXPORT(azarac_input_capacity) uint32_t azarac_input_capacity() { return kInputCapacity; }
AZARAC_WASM_EXPORT(azarac_output) const char* azarac_output() { return g_output; }

AZARAC_WASM_EXPORT(azarac_reset) void azarac_reset() {
    g_parser.reset();
    g_message.clear();
}

AZARAC_WASM_EXPORT(azarac_set_clock) void azarac_set_clock(double now_ms) {
    // NaN / 負値 / 範囲外は f64->u64 変換でトラップし得るため、キャスト前に弾く。
    if (!(now_ms >= 0.0 && now_ms < 4294967296000.0)) return;
    g_now_ms = static_cast<uint64_t>(now_ms);
    g_parser.updateClock();
}

// 入力バッファの [offset, offset + len) を読み、電文が 1 通成立した時点で止まる。戻り値は消費したバイト数。
AZARAC_WASM_EXPORT(azarac_feed) uint32_t azarac_feed(uint32_t offset, uint32_t len, uint32_t report_unix) {
    if (offset > kInputCapacity || len > kInputCapacity - offset) return 0;
    return static_cast<uint32_t>(g_parser.feedUntilMessage(g_input + offset, len, g_message, report_unix));
}

// 直前の azarac_feed() で成立した電文を出力バッファへ書き、バイト数を返す。
// 電文が無ければ 0、バッファに収まらなければ -1。
AZARAC_WASM_EXPORT(azarac_take_json) int32_t azarac_take_json() {
    if (!g_message.valid) return 0;
    size_t required = 0;
    const size_t written = azaraC::toJson(g_message, g_output, sizeof(g_output), &required);
    g_message.clear();
    return required > written ? -1 : static_cast<int32_t>(written);
}

// 仮想関数表と libc++ の異常終了経路が参照するだけで、復号中には呼ばれない関数。
// libc の実装を引き込むと WASI の import と未使用コードが増えるため、呼ばれたら停止する定義に置き換える。
extern "C" {
int putchar(int) { __builtin_trap(); }
int printf(const char*, ...) { __builtin_trap(); }
void __cxa_pure_virtual() { __builtin_trap(); }
}
void* operator new(size_t) { __builtin_trap(); }
void operator delete(void*) noexcept { __builtin_trap(); }
void operator delete(void*, size_t) noexcept { __builtin_trap(); }

_LIBCPP_BEGIN_NAMESPACE_STD
[[noreturn]] void __libcpp_verbose_abort(const char*, ...) _NOEXCEPT { __builtin_trap(); }
_LIBCPP_END_NAMESPACE_STD
