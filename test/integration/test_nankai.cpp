// 南海トラフ単体テスト E2E は test_nankai_e2e.cpp

#include <string>
#include <chrono>
#include "doctest.h"
#include "../src/internal/NankaiPageBuffer.h"
#include "../src/internal/Dedup.h"
#include "../src/internal/DedupWindow.h"
#include "../src/Parser.h"
#include "../test_helpers.h"

using namespace azaraC::internal;

// 現在時刻（ms、非 Arduino）。NANKAI 無効時は呼び出しが消えるため maybe_unused。
[[maybe_unused]] static uint32_t currentMillis() {
    auto now = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count();
    return static_cast<uint32_t>(ms);
}

#if (AZARAC_ENABLE_NANKAI)
TEST_CASE("NankaiPageKey equality") {
    // identity = info_code + information_type + report_classification + report_time DHM（月/日/時/分）。
    NankaiPageKey key1 = {1, 4, 10, 30, 15, 0, 2};
    NankaiPageKey key2 = {1, 4, 10, 30, 15, 0, 2};
    NankaiPageKey key3 = {2, 4, 10, 30, 15, 0, 2};  // different info_code
    NankaiPageKey key4 = {1, 4, 10, 30, 16, 0, 2};  // different minute
    NankaiPageKey key5 = {1, 5, 10, 30, 15, 0, 2};  // different month
    NankaiPageKey key6 = {1, 4, 10, 30, 15, 2, 2};  // different information_type (取消)
    NankaiPageKey key7 = {1, 4, 10, 30, 15, 0, 7};  // different report_classification (訓練)

    SUBCASE("Same keys are equal") {
        CHECK(key1 == key2);
    }

    SUBCASE("Different info_code") {
        CHECK(!(key1 == key3));
    }

    SUBCASE("Different report_time") {
        CHECK(!(key1 == key4));
        CHECK(!(key1 == key5));
    }

    SUBCASE("Different information_type") {
        // 発表(0) と取消(2) は同一 info_code + 同一報告時刻でも別の情報。
        CHECK(!(key1 == key6));
    }

    SUBCASE("Different report_classification") {
        // 訓練/試験(7) と実警報(2) は同一 info_code + 同一報告時刻でも別の情報。
        CHECK(!(key1 == key7));
    }
}

TEST_CASE("NankaiPageBuffer basic operations") {
    NankaiPageBuffer buffer;
    uint32_t now = currentMillis();
    
    SUBCASE("Initial state") {
        CHECK(buffer.isEmpty());
        CHECK(!buffer.isComplete());
        CHECK(buffer.total_pages == 0);
        CHECK(buffer.received_bitmap == 0);
        CHECK(buffer.received_count == 0);
        CHECK_FALSE(buffer.truncated);
    }
    
    SUBCASE("Add first page sets total_pages") {
        uint8_t text[18] = {'H', 'e', 'l', 'l', 'o', 0};
        bool result = buffer.addPage(1, 3, text, now);
        
        CHECK(result);
        CHECK(buffer.total_pages == 3);
        CHECK(buffer.received_count == 1);
        CHECK(buffer.received_bitmap == (1ULL << 0));  // bit 0 = page 1
        CHECK(!buffer.isComplete());
    }
    
    SUBCASE("Add all pages completes buffer") {
        uint8_t text1[18] = {'P', 'a', 'g', 'e', '1', 0};
        uint8_t text2[18] = {'P', 'a', 'g', 'e', '2', 0};
        uint8_t text3[18] = {'P', 'a', 'g', 'e', '3', 0};
        
        buffer.addPage(1, 3, text1, now);
        buffer.addPage(2, 3, text2, now);
        bool result = buffer.addPage(3, 3, text3, now);
        
        CHECK(result);
        CHECK(buffer.isComplete());
        CHECK(buffer.received_count == 3);
        CHECK(buffer.received_bitmap == 0x7ULL);
    }
    
    SUBCASE("Duplicate page is rejected") {
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        
        buffer.addPage(1, 2, text, now);
        bool result = buffer.addPage(1, 2, text, now);
        
        CHECK(!result);
        CHECK(buffer.received_count == 1);
        CHECK(buffer.received_bitmap == (1ULL << 0));
    }
    
    SUBCASE("Invalid page number is rejected") {
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        
        bool result0 = buffer.addPage(0, 2, text, now);
        bool result3 = buffer.addPage(3, 2, text, now);
        
        CHECK(!result0);
        CHECK(!result3);
    }
    
    SUBCASE("Mismatched total_pages is rejected") {
        uint8_t text[18] = {'T', 'e', 's', 't', 0};

        buffer.addPage(1, 3, text, now);
        bool result = buffer.addPage(2, 2, text, now);

        CHECK(!result);
    }
}

TEST_CASE("NankaiPageBuffer truncation") {
    // total_pages > MAX_PAGES なら total_pages を MAX_PAGES（ライブラリ既定、上書き可）に丸め、truncated フラグを立てる。
    // SPEC_MAX_PAGES=63 なので MAX_PAGES=63 のビルドを超え得るのは total_pages>63 のみ。page_num は SPEC_MAX_PAGES 以下でなければならない。
    NankaiPageBuffer buffer;
    uint32_t now = currentMillis();
    
    SUBCASE("total_pages > MAX_PAGES sets truncated flag") {
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        
        // total_pages=99 は MAX_PAGES で頭打ち
        bool result = buffer.addPage(1, 99, text, now);
        
        CHECK(result);
        CHECK(buffer.truncated);
        CHECK(buffer.total_pages == NankaiPageBuffer::MAX_PAGES);  // capped
        CHECK(buffer.original_total_pages == 99);  // original preserved
    }
    
    SUBCASE("Truncated buffer completes when MAX_PAGES pages received") {
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        
        buffer.addPage(1, 99, text, now);
        CHECK_FALSE(buffer.isComplete());
        
        for (uint8_t p = 2; p <= NankaiPageBuffer::MAX_PAGES; ++p) {
            buffer.addPage(p, 99, text, now);
        }
        
        CHECK(buffer.isComplete());
        CHECK(buffer.truncated);
        CHECK(buffer.received_count == NankaiPageBuffer::MAX_PAGES);
    }
    
    SUBCASE("Page beyond truncated limit is rejected") {
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        
        buffer.addPage(1, 99, text, now);
        // MAX_PAGES 超のページ番号は先に範囲チェックで拒否される（effective_total=MAX_PAGES でも拒否）。
        bool result = buffer.addPage(static_cast<uint8_t>(NankaiPageBuffer::MAX_PAGES + 1), 99, text, now);
        
        CHECK_FALSE(result);
    }
    
    SUBCASE("Invalid first page does not set truncated or total_pages") {
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        CHECK_FALSE(buffer.addPage(2, 1, text, now));
        CHECK_FALSE(buffer.truncated);
        CHECK(buffer.total_pages == 0);
        CHECK(buffer.isEmpty());
    }

    SUBCASE("Normal (non-truncated) buffer has truncated=false") {
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        buffer.addPage(1, 1, text, now);
        CHECK_FALSE(buffer.truncated);
        CHECK(buffer.total_pages == 1);
    }
}

TEST_CASE("NankaiPageBuffer text aggregation") {
    NankaiPageBuffer buffer;
    uint32_t now = currentMillis();

    SUBCASE("Pages received out of order are stored correctly") {
        uint8_t text1[18] = {'P', '1', 0};
        uint8_t text2[18] = {'P', '2', 0};
        uint8_t text3[18] = {'P', '3', 0};
        CHECK(buffer.addPage(3, 3, text3, now));
        CHECK(buffer.addPage(1, 3, text1, now));
        CHECK(buffer.addPage(2, 3, text2, now));
        CHECK(buffer.isComplete());
        CHECK(buffer.getTextLength() == 6);
        CHECK(memcmp(buffer.aggregated_text + 0 * 18, "P1", 2) == 0);
        CHECK(memcmp(buffer.aggregated_text + 1 * 18, "P2", 2) == 0);
        CHECK(memcmp(buffer.aggregated_text + 2 * 18, "P3", 2) == 0);
    }

    SUBCASE("Null byte terminates page length") {
        uint8_t text[18] = {'A', 'B', 0, 'C', 'D', 0};
        buffer.addPage(1, 1, text, now);
        CHECK(buffer.getTextLength() == 2);
        CHECK(buffer.aggregated_text[0] == 'A');
        CHECK(buffer.aggregated_text[1] == 'B');
    }

    SUBCASE("getTextLength after compactText uses the contiguous text") {
        uint8_t text1[18] = {'P', '1', 0};
        uint8_t text2[18] = {'P', '2', 0};
        uint8_t text3[18] = {'P', '3', 0};
        buffer.addPage(1, 3, text1, now);
        buffer.addPage(2, 3, text2, now);
        buffer.addPage(3, 3, text3, now);
        CHECK(buffer.getTextLength() == 6);

        CHECK(buffer.compactText() == 6);
        CHECK(buffer.compacted);
        CHECK(buffer.getTextLength() == 6);  // ページ割り付けではなく連続文字列として読む
        CHECK(memcmp(buffer.aggregated_text, "P1P2P3", 6) == 0);
    }

    SUBCASE("getTextLength after compactText with a missing page") {
        uint8_t text1[18] = {'P', '1', 0};
        uint8_t text3[18] = {'P', '3', 0};
        CHECK(buffer.addPage(1, 3, text1, now));
        CHECK(buffer.addPage(3, 3, text3, now));
        CHECK_FALSE(buffer.isComplete());

        CHECK(buffer.compactText() == 4);
        CHECK(buffer.getTextLength() == 4);
        CHECK(memcmp(buffer.aggregated_text, "P1P3", 4) == 0);
    }

    SUBCASE("clearAll restores the page-offset length path") {
        uint8_t text[18] = {'P', '1', 0};
        buffer.addPage(1, 1, text, now);
        CHECK(buffer.compactText() == 2);
        CHECK(buffer.compacted);

        buffer.clearAll();
        CHECK_FALSE(buffer.compacted);
        CHECK(buffer.getTextLength() == 0);

        uint8_t page2[18] = {'A', 'B', 0};
        CHECK(buffer.addPage(2, 3, page2, now));
        CHECK_FALSE(buffer.compacted);
        CHECK(buffer.getTextLength() == 2);  // 空のページ 1 を飛ばしてページ 2 を読む
    }

    // 2 ページ "ABCDE" + "FGH"（計 8 文字）を投入する。3 つの契約テストで共有する Arrange。
    const auto fillTwoPages = [&]() {
        uint8_t text1[18] = {'A', 'B', 'C', 'D', 'E', 0};
        uint8_t text2[18] = {'F', 'G', 'H', 0};
        buffer.addPage(1, 2, text1, now);
        buffer.addPage(2, 2, text2, now);
    };

    // 旧実装は集約済みテキストに対して 11 を返した（圧縮後のページ配置を読み続けていた）。
    SUBCASE("joined length is the same before and after compaction") {
        fillTwoPages();
        REQUIRE(buffer.isComplete());
        CHECK(buffer.getTextLength() == 8);
        CHECK(buffer.compactText() == 8);
        CHECK(buffer.getTextLength() == 8);
    }

    SUBCASE("joined text is the pages concatenated in page order") {
        fillTwoPages();
        REQUIRE(buffer.isComplete());
        buffer.compactText();
        CHECK(memcmp(buffer.aggregated_text, "ABCDEFGH", 8) == 0);
        CHECK(buffer.aggregated_text[8] == '\0');
    }

    SUBCASE("compacting twice changes nothing") {
        fillTwoPages();
        REQUIRE(buffer.isComplete());
        const uint16_t first = buffer.compactText();
        const uint16_t second = buffer.compactText();
        CHECK(first == 8);
        CHECK(second == first);
        CHECK(buffer.getTextLength() == first);
    }

    // compactText() で詰めた後はページ配置が無いため、新規ページをページオフセットへ書くと
    // 連続本文と混ざって両方が壊れる。未完成での compactText() は契約外だが、状態を破壊せず拒否する。
    SUBCASE("new page after compaction is rejected without corrupting the text") {
        uint8_t text1[18] = {'P', '1', 0};
        uint8_t text3[18] = {'P', '3', 0};
        REQUIRE(buffer.addPage(1, 3, text1, now));
        REQUIRE(buffer.addPage(3, 3, text3, now));
        REQUIRE(buffer.compactText() == 4);  // 未完成でも受信済みページは詰められる（既存契約）

        uint8_t text2[18] = {'P', '2', 0};
        CHECK(buffer.addPageEx(2, 3, text2, now) == NankaiPageAddResult::Rejected);
        CHECK(buffer.received_count == 2);               // 受信数は増えない
        CHECK(buffer.getTextLength() == 4);              // 連続本文は壊れない
        CHECK(memcmp(buffer.aggregated_text, "P1P3", 4) == 0);
        CHECK(buffer.aggregated_text[4] == '\0');
    }

    // 完成後の compactText() が正規経路。再送された受信済みページは書き込みを伴わないので
    // Duplicate として通し、集約の寿命だけ延ばす（dedup の再出力抑止に必要）。
    SUBCASE("duplicate page after compaction still refreshes the lifetime") {
        fillTwoPages();
        REQUIRE(buffer.isComplete());
        REQUIRE(buffer.compactText() == 8);

        uint8_t text1[18] = {'A', 'B', 'C', 'D', 'E', 0};
        const uint32_t later = now + 5000;
        CHECK(buffer.addPageEx(1, 2, text1, later) == NankaiPageAddResult::Duplicate);
        CHECK(buffer.last_update_ms == later);
        CHECK(buffer.getTextLength() == 8);
        CHECK(memcmp(buffer.aggregated_text, "ABCDEFGH", 8) == 0);
    }
}



TEST_CASE("NankaiPageBufferManager") {
    NankaiPageBufferManager manager;
    
    SUBCASE("Add page to new buffer") {
        NankaiPageKey key = {1};
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        
        NankaiPageBuffer* result = manager.addPage(key, 1, 1, text, currentMillis());
        
        REQUIRE(result != nullptr);
        CHECK(manager.getBuffer(key) == result);
        CHECK(result->total_pages == 1);
        CHECK(result->received_count == 1);
        CHECK(result->received_bitmap == (1ULL << 0));
    }
    
    SUBCASE("Add page to existing buffer") {
        NankaiPageKey key = {1};
        uint8_t text1[18] = {'P', '1', 0};
        uint8_t text2[18] = {'P', '2', 0};
        
        NankaiPageBuffer* result1 = manager.addPage(key, 1, 2, text1, currentMillis());
        CHECK(result1 == nullptr);
        
        NankaiPageBuffer* result2 = manager.addPage(key, 2, 2, text2, currentMillis());
        CHECK(result2 != nullptr);
    }

    SUBCASE("Invalid page for a new key does not evict an in-progress event") {
        NankaiPageKey keyA = {1};
        NankaiPageKey keyB = {2};
        uint8_t text1[18] = {'A', '1', 0};
        uint8_t text2[18] = {'A', '2', 0};
        const uint32_t now = currentMillis();

        CHECK(manager.addPage(keyA, 1, 2, text1, now) == nullptr);
        REQUIRE(manager.getBuffer(keyA) != nullptr);

        // 2 スロット構成では空きを埋めてから不正ページを試す。検証より先に確保すると
        // 最古の keyA が追い出されるため、keyA が残ることが回帰の判定になる。
#if AZARAC_NANKAI_BUFFERS >= 2
        NankaiPageKey keyC = {3};
        uint8_t text3[18] = {'C', '1', 0};
        CHECK(manager.addPage(keyC, 1, 2, text3, now) == nullptr);
        REQUIRE(manager.getBuffer(keyC) != nullptr);
#endif
        // page > total の不正ページは、別鍵の新規バッファを割り当ててはいけない。
        CHECK(manager.addPage(keyB, 2, 1, text1, now) == nullptr);
        CHECK(manager.getBuffer(keyA) != nullptr);
#if AZARAC_NANKAI_BUFFERS >= 2
        CHECK(manager.getBuffer(keyC) != nullptr);
#endif
        CHECK(manager.getBuffer(keyB) == nullptr);
        CHECK(manager.getBuffer(keyA)->received_count == 1);

        // 事象Aの残りページは引き続き完成できる。
        CHECK(manager.addPage(keyA, 2, 2, text2, now) != nullptr);
    }
    
#if AZARAC_NANKAI_BUFFERS >= 2
    SUBCASE("Multiple events") {
        NankaiPageKey key1 = {1};
        NankaiPageKey key2 = {2};
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        
        manager.addPage(key1, 1, 1, text, currentMillis());
        manager.addPage(key2, 1, 1, text, currentMillis());
        
        CHECK(manager.getBuffer(key1) != nullptr);
        CHECK(manager.getBuffer(key2) != nullptr);
    }
#endif // AZARAC_NANKAI_BUFFERS >= 2
    
    SUBCASE("Clear all buffers") {
        NankaiPageKey key = {1};
        uint8_t text[18] = {'T', 'e', 's', 't', 0};
        
        manager.addPage(key, 1, 1, text, currentMillis());
        manager.clearAll();
        
        CHECK(manager.getBuffer(key) == nullptr);
    }
}

TEST_CASE("NankaiPageBufferManager aggregate status") {
    NankaiPageBufferManager manager;
    NankaiPageKey key = {1};
    uint8_t text[18] = {'T', 'e', 's', 't', 0};
    NankaiPageBuffer* completed = nullptr;

    CHECK(manager.addPageEx(key, 1, 2, text, 1000, &completed) ==
          NankaiAggregateResult::NotComplete);
    CHECK(completed == nullptr);

    // 未完成バッファの重複ページは Complete ではない。
    CHECK(manager.addPageEx(key, 1, 2, text, 1001, &completed) ==
          NankaiAggregateResult::NotComplete);
    CHECK(completed == nullptr);

    CHECK(manager.addPageEx(key, 2, 2, text, 1002, &completed) ==
          NankaiAggregateResult::Complete);
    REQUIRE(completed != nullptr);

    // 完成済みバッファの受信済みページ再送。
    completed = nullptr;
    CHECK(manager.addPageEx(key, 1, 2, text, 1003, &completed) ==
          NankaiAggregateResult::DuplicateComplete);
    CHECK(completed == nullptr);
}

TEST_CASE("NankaiPageBufferManager buffer limit") {
    NankaiPageBufferManager manager;
    
    SUBCASE("Max buffers is configurable") {
        uint32_t now = currentMillis();
        for (uint8_t i = 0; i < NankaiPageBufferManager::MAX_BUFFERS; i++) {
            NankaiPageKey key = {static_cast<uint8_t>(i + 1)};
            uint8_t text[18] = {'T', 'e', 's', 't', 0};
            manager.addPage(key, 1, 1, text, now);
        }
        
        // もう 1 つ追加すると最も古いバッファが追い出される。
        NankaiPageKey key_new = {static_cast<uint8_t>(NankaiPageBufferManager::MAX_BUFFERS + 1)};
        uint8_t text[18] = {'N', 'e', 'w', 0};
        manager.addPage(key_new, 1, 1, text, now);
        
        NankaiPageKey key0 = {1};
        CHECK(manager.getBuffer(key0) == nullptr);
        
        CHECK(manager.getBuffer(key_new) != nullptr);
    }
}

#if AZARAC_NANKAI_BUFFERS >= 2
TEST_CASE("NankaiPageBufferManager eviction respects report_classification (F-1)") {
    NankaiPageBufferManager manager;
    uint8_t text[18] = {'T', 'e', 's', 't', 0};
    const NankaiPageKey realAlert = {1, 9, 14, 19, 1, 0, 2};   // 実警報 Rc=2
    const NankaiPageKey realAlert2 = {2, 9, 14, 19, 3, 0, 2};  // 別の実警報 Rc=2
    const NankaiPageKey training = {3, 9, 14, 19, 5, 0, 7};    // 訓練 Rc=7
    const NankaiPageKey training2 = {4, 9, 14, 19, 9, 0, 7};   // 別の訓練 Rc=7

    // 各 SUBCASE は「2 スロットが埋まった状態で 3 本目が来る」前提。バッファ数が 2 より多い構成
    // （pgm-stub は 4）でも同じ状況にするため、余分なスロットを実警報（Rc=2）で先に埋める。
    // 追い出し候補にならないよう、各 SUBCASE で最古のページより後の時刻で入れる。
    auto fillExtraSlots = [&](uint64_t at_ms) {
        for (uint8_t i = 0; i + 2 < AZARAC_NANKAI_BUFFERS; ++i) {
            const NankaiPageKey filler = {static_cast<uint8_t>(6 + (i % 8)), 9, 14, 20,
                                          static_cast<uint8_t>(i / 8), 0, 2};
            manager.addPageEx(filler, 1, 10, text, at_ms + i, nullptr);
        }
    };

    SUBCASE("Training event evicts training, not the older real alert") {
        manager.addPageEx(realAlert, 1, 10, text, 0, nullptr);
        fillExtraSlots(1000);
        manager.addPageEx(training, 1, 10, text, 10000, nullptr);
        manager.addPageEx(training2, 1, 10, text, 20000, nullptr);

        CHECK(manager.getBuffer(realAlert) != nullptr);
        CHECK(manager.getBuffer(training) == nullptr);
        CHECK(manager.getBuffer(training2) != nullptr);

        // 実警報の集約はリセットされず、続きから集まる。
        manager.addPageEx(realAlert, 2, 10, text, 24000, nullptr);
        REQUIRE(manager.getBuffer(realAlert) != nullptr);
        CHECK(manager.getBuffer(realAlert)->received_count == 2);
    }

    SUBCASE("Training page is dropped rather than evicting a real alert") {
        manager.addPageEx(realAlert, 1, 10, text, 0, nullptr);
        fillExtraSlots(1000);
        manager.addPageEx(realAlert2, 1, 10, text, 10000, nullptr);

        CHECK(manager.addPageEx(training, 1, 10, text, 20000, nullptr) ==
              NankaiAggregateResult::Rejected);
        CHECK(manager.getBuffer(realAlert) != nullptr);
        CHECK(manager.getBuffer(realAlert2) != nullptr);
        CHECK(manager.getBuffer(training) == nullptr);
    }

    SUBCASE("Real alert evicts the oldest training buffer") {
        manager.addPageEx(training, 1, 10, text, 0, nullptr);
        fillExtraSlots(1000);
        manager.addPageEx(training2, 1, 10, text, 10000, nullptr);
        manager.addPageEx(realAlert, 1, 10, text, 20000, nullptr);

        CHECK(manager.getBuffer(training) == nullptr);
        CHECK(manager.getBuffer(training2) != nullptr);
        CHECK(manager.getBuffer(realAlert) != nullptr);
    }

    SUBCASE("Eviction among real alerts stays oldest-first") {
        const NankaiPageKey realAlert3 = {5, 9, 14, 19, 12, 0, 2};
        manager.addPageEx(realAlert, 1, 10, text, 0, nullptr);
        fillExtraSlots(1000);
        manager.addPageEx(realAlert2, 1, 10, text, 10000, nullptr);
        manager.addPageEx(realAlert3, 1, 10, text, 20000, nullptr);

        CHECK(manager.getBuffer(realAlert) == nullptr);
        CHECK(manager.getBuffer(realAlert2) != nullptr);
        CHECK(manager.getBuffer(realAlert3) != nullptr);
    }

    SUBCASE("Completed real alert is evicted before an in-progress one") {
        const NankaiPageKey inProgress = {5, 9, 14, 19, 12, 0, 2};
        const NankaiPageKey incoming = {6, 9, 14, 19, 13, 0, 2};
        manager.addPageEx(realAlert, 1, 2, text, 0, nullptr);
        manager.addPageEx(realAlert, 2, 2, text, 1, nullptr);
        manager.addPageEx(inProgress, 1, 2, text, 1000, nullptr);

        // 2 より多い構成でも満杯にする。追い出しは完成済みから選ばれるので、これらが犠牲になってよい。
        for (uint8_t i = 0; i + 2 < AZARAC_NANKAI_BUFFERS; ++i) {
            const NankaiPageKey filler = {static_cast<uint8_t>(7 + i), 9, 14, 20, 0, 0, 2};
            manager.addPageEx(filler, 1, 1, text, 2000 + i, nullptr);
        }

        manager.addPageEx(realAlert, 1, 2, text, 3000, nullptr);  // 完成済みの再送で時刻だけ新しくなる
        manager.addPageEx(incoming, 1, 1, text, 4000, nullptr);

        CHECK(manager.getBuffer(inProgress) != nullptr);
        CHECK(manager.getBuffer(incoming) != nullptr);
    }
}
#endif // AZARAC_NANKAI_BUFFERS >= 2

TEST_CASE("NankaiPageBufferManager empty slots never match") {
    NankaiPageBufferManager manager;
    NankaiPageKey zero;  // all-zero identity

    // 空スロットは全ゼロの鍵を持つ。getBuffer を返してはならない。
    CHECK(manager.getBuffer(zero) == nullptr);

    uint8_t text[18] = {'T', 'e', 's', 't', 0};
    manager.addPage(zero, 1, 2, text, 1000);
    CHECK(manager.getBuffer(zero) != nullptr);
    // 同じゼロ鍵の事象は新しい空スロットではなく元のバッファへ続く。
    CHECK(manager.addPage(zero, 2, 2, text, 1000) != nullptr);
}

TEST_CASE("NankaiPageBufferManager separates training and real alerts") {
    NankaiPageBufferManager manager;
    const NankaiPageKey real(1, 4, 10, 30, 15, 0, 2);
    const NankaiPageKey training(1, 4, 10, 30, 15, 0, 7);
    CHECK_FALSE(real == training);
    uint8_t real_text[18] = {'R', 0};
    uint8_t training_text[18] = {'T', 0};
    CHECK(manager.addPage(real, 1, 2, real_text, 1000) == nullptr);
    // 訓練の 2 ページ目は実警報の 1 ページ目と混ざって完成してはならない。
    CHECK(manager.addPage(training, 2, 2, training_text, 1000) == nullptr);
}

TEST_CASE("NankaiPageBufferManager rejects invalid pages before evicting") {
    NankaiPageBufferManager manager;
    uint8_t text[18] = {'P', 0};
    for (uint8_t i = 0; i < NankaiPageBufferManager::MAX_BUFFERS; ++i) {
        manager.addPage(NankaiPageKey(1, 4, 10, 30, static_cast<uint8_t>(i)), 1, 2, text, 1000);
    }
    const NankaiPageKey fresh(2, 4, 10, 30, 59);
    CHECK(manager.addPage(fresh, 0, 2, text, 1001) == nullptr);
    CHECK(manager.addPage(fresh, 3, 2, text, 1001) == nullptr);
    CHECK(manager.getBuffer(fresh) == nullptr);
    for (uint8_t i = 0; i < NankaiPageBufferManager::MAX_BUFFERS; ++i) {
        CHECK(manager.getBuffer(NankaiPageKey(1, 4, 10, 30, static_cast<uint8_t>(i))) != nullptr);
    }
}

TEST_CASE("NankaiPageBuffer expiry") {
    SUBCASE("isExpired boundary") {
        NankaiPageBuffer buffer;
        uint8_t text[18] = {'P', 0};
        buffer.addPage(1, 2, text, 1000);
        CHECK_FALSE(buffer.isExpired(1000 + NankaiPageBuffer::TIMEOUT_MS));
        CHECK(buffer.isExpired(1000 + NankaiPageBuffer::TIMEOUT_MS + 1));
    }

    SUBCASE("duplicate page refreshes the timeout") {
        NankaiPageBuffer buffer;
        uint8_t text[18] = {'P', 0};
        buffer.addPage(1, 2, text, 1000);
        const uint64_t resend = 1000 + NankaiPageBuffer::TIMEOUT_MS - 1;
        CHECK_FALSE(buffer.addPage(1, 2, text, resend));
        CHECK(buffer.received_count == 1);
        CHECK_FALSE(buffer.isExpired(1000 + NankaiPageBuffer::TIMEOUT_MS + 1));
        CHECK(buffer.isExpired(resend + NankaiPageBuffer::TIMEOUT_MS + 1));
    }

    SUBCASE("duplicate page extends a completed buffer without adding text") {
        NankaiPageBuffer buffer;
        uint8_t text[18] = {'P', 0};
        buffer.addPage(1, 1, text, 1000);
        REQUIRE(buffer.isComplete());
        const uint64_t resend = 1000 + NankaiPageBuffer::TIMEOUT_MS - 1;
        CHECK_FALSE(buffer.addPage(1, 1, text, resend));
        CHECK(buffer.received_count == 1);
        CHECK_FALSE(buffer.isExpired(1000 + NankaiPageBuffer::TIMEOUT_MS + 1));
        CHECK(buffer.isExpired(resend + NankaiPageBuffer::TIMEOUT_MS + 1));
    }

    SUBCASE("expireBuffers drops a stale buffer") {
        NankaiPageBufferManager manager;
        NankaiPageKey key = {1, 4, 10, 30, 15};
        uint8_t text[18] = {'P', 0};
        manager.addPage(key, 1, 2, text, 1000);
        CHECK(manager.getBuffer(key) != nullptr);

        // タイムアウトを過ぎて触れば、古いバッファは失効する。
        manager.addPage({2, 4, 10, 30, 15}, 1, 1, text,
                        1000 + NankaiPageBuffer::TIMEOUT_MS + 1);
        CHECK(manager.getBuffer(key) == nullptr);
    }
}

TEST_CASE("NankaiPageBufferManager eviction protection also delays expiry") {
    NankaiPageBufferManager manager;
    const NankaiPageKey key = {1, 4, 10, 30, 15};
    uint8_t text[18] = {'P', 0};
    NankaiPageBuffer* completed = manager.addPage(key, 1, 1, text, 1000);
    REQUIRE(completed != nullptr);

    manager.protectEvictionForText(completed->aggregated_text);
    manager.addPage({2, 4, 10, 30, 15}, 1, 1, text,
                    1000 + NankaiPageBuffer::TIMEOUT_MS + 1);
    CHECK(manager.getBuffer(key) != nullptr);

    manager.clearEvictionProtection();
    manager.addPage({3, 4, 10, 30, 15}, 1, 1, text,
                    1000 + NankaiPageBuffer::TIMEOUT_MS + 2);
    CHECK(manager.getBuffer(key) == nullptr);
}

#if AZARAC_ENABLE_DEDUP
TEST_CASE("Nankai cancel: resends keep dedup anchored to the last receipt") {
    // Parser::postDecode と同様、完成済みバッファへの再送は本文を再出力せず dedup 履歴を更新する。
    NankaiPageBufferManager manager;
    DedupFilter dedup;
    const NankaiPageKey key = {1, 4, 10, 3, 30, 2, 2};   // 取消・実警報
    const DedupKey dkey = dedupEventKey(dedupEventToken(1, 2, 4, 10, 3, 30, 2));
    const uint32_t window_ms = dedupWindowMs(AZARAC_DEDUP_WINDOW_MS, 4, 2, nullptr);
    REQUIRE(window_ms == 2UL * 3600UL * 1000UL);
    uint8_t text[18] = {'P', 0};

    // 通知されるなら true を返す（Parser が true を返す経路）。
    auto receive = [&](uint64_t t_ms) {
        const auto result = manager.addPageEx(key, 1, 1, text, t_ms, nullptr);
        if (result != NankaiAggregateResult::Complete &&
            result != NankaiAggregateResult::DuplicateComplete) return false;
        const bool duplicate = dedup.isDuplicate(dkey, static_cast<uint32_t>(t_ms), window_ms);
        return result == NankaiAggregateResult::Complete && !duplicate;
    };

    CHECK(receive(0));                                    // 初回は通知する
    for (uint64_t t = 30000; t <= 600000; t += 30000) {   // 10 分間、30 秒ごとの再送はすべて抑止
        CHECK_FALSE(receive(t));
    }
    // 初回から 2 時間 5 分後でも、最終受信（10 分後）からは 2 時間以内なので抑止される。
    CHECK_FALSE(receive(2ULL * 3600 * 1000 + 5ULL * 60 * 1000));
}
#endif

#if AZARAC_NANKAI_BUFFERS >= 2
TEST_CASE("NankaiPageBufferManager expiry is not LRU eviction") {
    NankaiPageBufferManager manager;
    NankaiPageKey k1 = {1, 4, 10, 30, 15};
    NankaiPageKey k2 = {2, 4, 10, 30, 15};
    uint8_t text[18] = {'P', 0};
    manager.addPage(k1, 1, 2, text, 1000);
    manager.addPage(k2, 1, 2, text, 1000);
    // 2 つのバッファが同じ古さなら、タイムアウト超過で両方失効する。LRU 1 件の追い出しでは 1 件しか落ちない。
    manager.addPage({3, 4, 10, 30, 15}, 1, 1, text,
                    1000 + NankaiPageBuffer::TIMEOUT_MS + 1);
    CHECK(manager.getBuffer(k1) == nullptr);
    CHECK(manager.getBuffer(k2) == nullptr);
}

TEST_CASE("NankaiPageBufferManager: zero key follows its buffer across slot reuse") {
    NankaiPageBufferManager manager;
    uint8_t text[18] = {'T', 'e', 's', 't', 0};
    NankaiPageKey nonzero = {7, 6, 15, 12, 30};
    NankaiPageKey zero;

    CHECK(manager.addPage(nonzero, 1, 2, text, 0) == nullptr);        // slot 0 (stale later)
    CHECK(manager.addPage(zero, 1, 2, text, 30000) == nullptr);       // slot 1

    // t=70000 で slot 0 が失効する。ゼロ鍵のページは空になった slot 0 ではなく自分のバッファ（slot 1）へ続く。
    NankaiPageBuffer* done = manager.addPage(zero, 2, 2, text, 70000);
    CHECK(done != nullptr);
}
#endif // AZARAC_NANKAI_BUFFERS >= 2

TEST_CASE("NankaiPageBufferManager: 進行中バッファと総ページ数が違うページは Rejected") {
    // pageInRange() は通る（page=1, total=3）が、進行中バッファの original_total_pages（2）と
    // 一致しないため NankaiPageBuffer::addPageEx() が拒否する経路。
    // manager がこれを Rejected として伝え、進行中の集約（本文・受信数）を壊さないことを固定する。
    NankaiPageBufferManager manager;
    const NankaiPageKey key = {3, 6, 15, 12, 30, 0, 2};
    uint8_t text1[18] = {'A', 0};
    uint8_t text2[18] = {'B', 0};
    const uint32_t now = currentMillis();

    NankaiPageBuffer* completed = nullptr;
    CHECK(manager.addPageEx(key, 1, 2, text1, now, &completed) == NankaiAggregateResult::NotComplete);
    CHECK(completed == nullptr);

    CHECK(manager.addPageEx(key, 1, 3, text2, now + 1, &completed) == NankaiAggregateResult::Rejected);
    CHECK(completed == nullptr);
    REQUIRE(manager.getBuffer(key) != nullptr);
    CHECK(manager.getBuffer(key)->received_count == 1);
    CHECK_FALSE(manager.getBuffer(key)->truncated);

    // 元の総ページ数なら引き続き完成できる。
    CHECK(manager.addPageEx(key, 2, 2, text2, now + 2, &completed) == NankaiAggregateResult::Complete);
    REQUIRE(completed != nullptr);
    CHECK(completed->isComplete());
}

#endif // AZARAC_ENABLE_NANKAI
