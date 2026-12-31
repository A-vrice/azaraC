// 差分テストの基準。C ABI を通さず Parser と toJson() を直接呼び、ネイティブでの出力を得る。
// 入力（stdin、リトルエンディアン）: f64 unix_ms, u32 len, len バイト の繰り返し。
// 出力: 入力 1 件ごとに、成立した電文の JSON を 1 行ずつ出し、最後に空行を置く。
#include "azaraC.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static uint64_t g_now_ms = 0;
extern "C" uint64_t azarac_now_ms(void) { return g_now_ms; }

int main() {
    static azaraC::Parser parser;
    static azaraC::Message message;
    static char json[1 << 16];
    auto read_u32_le = [](uint32_t& out) -> bool {
        uint8_t b[4];
        if (fread(b, 1, 4, stdin) != 4) return false;
        out = uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
        return true;
    };
    auto read_f64_le = [](double& out) -> bool {
        uint8_t b[8];
        if (fread(b, 1, 8, stdin) != 8) return false;
        uint64_t bits = 0;
        for (int i = 0; i < 8; ++i) bits |= uint64_t(b[i]) << (8 * i);
        std::memcpy(&out, &bits, sizeof(out));
        return true;
    };
    double unix_ms = 0;
    uint32_t len = 0;
    std::vector<uint8_t> data;
    while (read_f64_le(unix_ms)) {
        if (!(unix_ms >= 0.0 && unix_ms < 4294967296000.0)) return 4;
        if (!read_u32_le(len)) return 2;
        data.resize(len);
        if (len && fread(data.data(), 1, len, stdin) != len) return 2;
        g_now_ms = static_cast<uint64_t>(unix_ms);
        parser.updateClock();
        for (uint8_t byte : data) {
            if (!parser.feed(byte, message, static_cast<uint32_t>(unix_ms / 1000))) continue;
            size_t required = 0;
            const size_t written = azaraC::toJson(message, json, sizeof(json), &required);
            if (required > written) return 3;
            puts(json);
        }
        putchar('\n');
    }
    return 0;
}
