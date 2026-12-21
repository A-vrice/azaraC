// libFuzzerハーネス: バイトストリーム・フレーマ・一括入力・JSON出力のカバレッジ誘導fuzz。
// ビルド・実行: make -C test fuzz-libfuzzer（clang++必須。Linux/CIターゲット）。
// 入力レイアウト: data[0] % 6が経路、data[1:]がバイト列。
//   0: Parser AUTOストリーム（1バイトfeed）
//   1: NmeaFramer直接
//   2: UbxFramer直接
//   3: Parser + toJson(Print) + JsonCheck
//   4: Parser一括feed + バッファ版toJson境界チェック + JsonCheck
//   5: Parser::feedUntilMessageループ + バッファ版toJson + JsonCheck
// 決定性: dedup/Nankaiの窓（分〜24h）は1入力の実行時間（µs〜ms）では決して期限切れにならないため、
// getMillis()の壁時計依存は判定に影響しない（クラッシュ入力の再現が可能）。

#include <cstdint>
#include <cstddef>
#include <cstring>

#define ARDUINO 0
#include "azaraC.h"
#include "framer/NmeaFramer.h"
#include "framer/UbxFramer.h"
#include "internal/PrintShim.h"
#include "json/JsonCheck.h"

using namespace azaraC;
using namespace azaraC::internal;

namespace {

void checkBufferToJson(const Message& msg) {
    // Print版とバッファ版の長さが一致し、境界サイズでも領域外書き込み・NUL終端漏れが起きないことを検証する。
    StringPrint expected;
    toJson(msg, expected);
    const size_t full = expected.str().size();

    size_t req0 = 0;
    if (toJson(msg, nullptr, 0, &req0) != 0 || req0 != full) {
        __builtin_trap();
    }

    static constexpr size_t kBufCap = 4096;
    const size_t caps[] = {0, 1, 2, 16, 64, kBufCap};
    for (size_t cap : caps) {
        char guarded[kBufCap + 2];
        std::memset(guarded, 'X', sizeof(guarded));
        size_t required = 0;
        const size_t written = toJson(msg, guarded + 1, cap, &required);
        if (required != full) __builtin_trap();
        if (guarded[0] != 'X' || guarded[cap + 1] != 'X') __builtin_trap();
        const size_t expected_written = (cap == 0) ? 0 : (full < cap ? full : cap - 1);
        if (written != expected_written) __builtin_trap();
        if (cap > 0) {
            if (guarded[1 + written] != '\0') __builtin_trap();
            if (std::memcmp(guarded + 1, expected.str().data(), written) != 0) __builtin_trap();
        }
        if (cap == kBufCap && full < kBufCap) {
            const std::string json_str(guarded + 1, written);
            JsonCheck check(json_str);
            if (!check.run()) __builtin_trap();
        }
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size == 0) return 0;
    const uint8_t* p = data + 1;
    const size_t n = size - 1;
    constexpr uint32_t kFuzzReportUnix = 1704067200u;
    switch (data[0] % 6u) {
    case 0: {
        Parser parser;
        Message msg{};
        for (size_t i = 0; i < n; ++i) parser.feed(p[i], msg);
        break;
    }
    case 1: {
        NmeaFramer framer;
        Frame frame{};
        for (size_t i = 0; i < n; ++i) if (framer.feed(p[i], frame)) framer.reset();
        break;
    }
    case 2: {
        UbxFramer framer;
        Frame frame{};
        for (size_t i = 0; i < n; ++i) if (framer.feed(p[i], frame)) framer.reset();
        break;
    }
    case 3: {
        Parser parser;
        Message msg{};
        StringPrint out;
        for (size_t i = 0; i < n; ++i) {
            if (!parser.feed(p[i], msg)) continue;
            out.clear();
            toJson(msg, out);
            JsonCheck check(out.str());
            if (!check.run()) __builtin_trap();
        }
        break;
    }
    case 4: {
        Parser parser;
        Message msg{};
        if (parser.feed(p, n, msg, kFuzzReportUnix)) {
            if (!msg.valid) __builtin_trap();
            checkBufferToJson(msg);
        }
        break;
    }
    default: {
        Parser parser;
        Message msg{};
        const uint8_t* cur = p;
        size_t rem = n;
        while (rem > 0) {
            const size_t consumed = parser.feedUntilMessage(cur, rem, msg, kFuzzReportUnix);
            if (consumed == 0 || consumed > rem) __builtin_trap();
            if (msg.valid) {
                checkBufferToJson(msg);
            }
            cur += consumed;
            rem -= consumed;
        }
        break;
    }
    }
    return 0;
}
