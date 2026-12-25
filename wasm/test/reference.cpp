// 差分テストの基準。C ABI を通さず Parser と toJson() を直接呼び、ネイティブでの出力を得る。
// 入力（stdin、リトルエンディアン）: f64 unix_ms, u32 len, len バイト の繰り返し。
// 出力: 入力 1 件ごとに、成立した電文の JSON を 1 行ずつ出し、最後に空行を置く。
#include "azaraC.h"

#include <cstdint>
#include <cstdio>
#include <vector>

static uint64_t g_now_ms = 0;
extern "C" uint64_t azarac_now_ms(void) { return g_now_ms; }

int main() {
    static azaraC::Parser parser;
    static azaraC::Message message;
    static char json[1 << 16];
    double unix_ms = 0;
    uint32_t len = 0;
    std::vector<uint8_t> data;
    while (fread(&unix_ms, sizeof(unix_ms), 1, stdin) == 1) {
        if (fread(&len, sizeof(len), 1, stdin) != 1) return 2;
        data.resize(len);
        if (len && fread(data.data(), 1, len, stdin) != len) return 2;
        g_now_ms = static_cast<uint64_t>(unix_ms);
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
