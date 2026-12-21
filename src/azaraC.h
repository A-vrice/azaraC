#pragma once
// azaraC — Arduino 向け QZSS L1S DCX/CAMF + QZQSM デコーダ
#if __cplusplus < 201703L
#error "This tool requires C++17 or later"
#endif

// .cpp から <Arduino.h> より先に include しても、push_macro/pop_macro で min/max/abs が
// 消えないよう先に読み込む。
#if defined(ARDUINO) && ARDUINO >= 1
#  include <Arduino.h>
#endif

// Arduino コアが取り込み中に定義するマクロも外へ漏らさないよう、未定義の状態も退避する。
#if defined(ARDUINO)
#  pragma push_macro("abs")
#  pragma push_macro("min")
#  pragma push_macro("max")
#  undef abs
#  undef min
#  undef max
#endif

// この include より前に定義した AZARAC_* の上書きは azaraC_config.h で効く。
#include "azaraC_config.h"

#include "Message.h"
#include "Parser.h"
#include "decoder/Decoder.h"
#include "json/JsonSerializer.h"

#if defined(ARDUINO) && ARDUINO >= 1
#  include <Print.h>
#endif

namespace azaraC {

// msg を JSON 化して任意の Print&（Serial、WiFiClient 等）へ書き出す。
inline void toJson(const Message& msg, Print& out) {
    internal::JsonSerializer::serialize(msg, out);
}

// msg を境界付きバッファへ JSON 化する（Print を持たない呼び出し側、String や固定バッファ向け）。
// buf != nullptr かつ len > 0 なら必ず NUL 終端。入り切らない残りは捨て、バッファ外へは書かない。
// 戻り値は書き込んだバイト数（NUL を除く）で、buf != nullptr かつ len > 0 なら buf[返り値] が NUL。
// required を渡すと完全な JSON の長さ（NUL を除く）が入り、*required > 返り値 なら切り詰め。
// buf == nullptr / len == 0 でも required は埋まる（長さだけ測る用途）。
inline size_t toJson(const Message& msg, char* buf, size_t len, size_t* required = nullptr) {
    return internal::JsonSerializer::serialize(msg, buf, len, required);
}

// CRC-24Q（IS-QZSS-L1S-009 §4.1.1.3）。data[0] の MSB から bit_len ビットを処理する。
// 受信経路が使うのと同じ実装で、自前の電文生成（テスト送信器、リピータ）や
// 外部で組み立てたフレームの検証に使う。
// 受信した Message の crc24 は Decoder が入れた値なので、通常はこちらを呼ぶ必要はない。
inline uint32_t crc24q(const uint8_t* data, uint16_t bit_len) {
    return internal::Decoder::crc24q(data, bit_len);
}

} // namespace azaraC

#if defined(ARDUINO)
#  pragma pop_macro("max")
#  pragma pop_macro("min")
#  pragma pop_macro("abs")
#endif
