#pragma once
// u-blox 受信機の UBX-RXM-SFRBX（class=0x02, id=0x13）を解析する。
// QZSS L1S のサブフレームのみ受け付ける（gnssId=5、sigId∈{0,1}）。

#include "../IFramer.h"

namespace azaraC {
namespace internal {

class UbxFramer : public IFramer {
public:
    bool feed(uint8_t byte, Frame& out) override;
    void reset() override;

private:
    enum class St : uint8_t {
        SYNC1, SYNC2, CLASS, ID,
        LEN_L, LEN_H, PAYLOAD, SKIP_PAYLOAD, CK_A, CK_B, RECOVER_PREFIX
    };
    static constexpr uint16_t kMaxSkipPayloadLen = 64;

    St      _st    = St::SYNC1;
    uint8_t _class = 0;
    uint8_t _id    = 0;
    uint16_t _len  = 0;
    uint16_t _pos  = 0;
    uint8_t  _ck_a = 0, _ck_b = 0;
    uint8_t  _limit = 0;  // PAYLOAD/SKIP_PAYLOAD の読み捨て上限 (min(_len, 8+numWords*4))
    bool     _suspect = false;  // numWords と LEN の不一致を検出済み。拒否時は境界バイトを同期候補にしない (残件は architecture.md の Framer 節)
    uint8_t  _buf[44] = {};   // SFRBX payload = ヘッダ 8 B + 4 B × 8/9 word（最大 44 B）

    bool parse(Frame& out);
    void recoverSkipped(uint8_t b);
};

} // namespace internal
} // namespace azaraC
