#include <atomic>
#include <cstdint>
#include <azaraC.h>
#include <WiFi.h>
#include "doctest.h"
#include "../test_helpers.h"

namespace wifi_example {
using __FlashStringHelper = char;
struct SerialStub : StringPrint {
    size_t rxBufferSize = 0;
    void begin(int, int = 0, int = 0, int = 0) {}
    void setRxBufferSize(size_t n) { rxBufferSize = n; }
    explicit operator bool() const { return true; }
    std::string input;
    size_t pos = 0;
    size_t available() const { return input.size() - pos; }
    int read() { return static_cast<unsigned char>(input.at(pos++)); }
    using StringPrint::println;
    void println(int value) { println(std::to_string(value).c_str()); }
    void println(uint32_t value) { println(std::to_string(value).c_str()); }
};
SerialStub Serial, Serial1;
constexpr int SERIAL_8N1 = 0;
uint32_t now = 0;
uint32_t millis() { return now; }
bool delayAdvancesClock = false;
void delay(uint32_t ms) { if (delayAdvancesClock) now += ms; }

#define ESP32
#include "../../examples/wifi_client/wifi_client.ino"
#undef ESP32

namespace {
void resetQueuesAndSerial() {
    Serial.clear();
    Serial1.input.clear();
    Serial1.pos = 0;
    wifiClient = WiFiClient{};
    WiFi = WiFiStub{};
    now = 0;
    delayAdvancesClock = false;
    g_xTaskCreateReturn = pdPASS;
    g_xTaskCreateStaticOk = true;
    g_vTaskDeleteCalls = 0;
    g_lastDeletedTask = nullptr;
    g_netTaskStarted = true;
    g_echoTaskStarted = true;
    g_droppedOldest.store(0);
    g_skippedTooLarge.store(0);
    g_droppedFull.store(0);
    g_echoDropped.store(0);
    g_resentPartial.store(0);
    g_serialMutex = xSemaphoreCreateMutexStatic(&g_serialMutexBuffer);
    g_freeQueue = xQueueCreateStatic(kTxQueueSize, sizeof(uint8_t), g_freeQueueStorage, &g_freeQueueBuffer);
    g_readyQueue = xQueueCreateStatic(kTxQueueSize, sizeof(uint8_t), g_readyQueueStorage, &g_readyQueueBuffer);
    g_echoFreeQueue = xQueueCreateStatic(kEchoQueueSize, sizeof(uint8_t), g_echoFreeQueueStorage, &g_echoFreeQueueBuffer);
    g_echoQueue = xQueueCreateStatic(kEchoQueueSize, sizeof(uint8_t), g_echoQueueStorage, &g_echoQueueBuffer);
    for (uint8_t i = 0; i < kTxQueueSize; ++i) {
        xQueueSend(g_freeQueue, &i, 0);
    }
    for (uint8_t i = 0; i < kEchoQueueSize; ++i) {
        xQueueSend(g_echoFreeQueue, &i, 0);
    }
}
} // namespace

TEST_CASE("WiFi: setup expands UART RX buffer and initializes queues") {
    resetQueuesAndSerial();
    Serial1.rxBufferSize = 0;
    // resetQueuesAndSerial() で先に作ったキューに頼らず、setup() 自体の初期化を検証する
    g_serialMutex = nullptr;
    g_freeQueue = nullptr;
    g_readyQueue = nullptr;
    g_echoFreeQueue = nullptr;
    g_echoQueue = nullptr;
    g_echoTaskStarted = false;
    setup();
    REQUIRE(g_freeQueue != nullptr);
    REQUIRE(g_readyQueue != nullptr);
    REQUIRE(g_echoFreeQueue != nullptr);
    REQUIRE(g_echoQueue != nullptr);
    CHECK(g_echoTaskStarted);
    CHECK(Serial1.rxBufferSize == kUartRxBufferSize);
    CHECK(Serial1.rxBufferSize >= 2048);
    CHECK(g_serialMutex != nullptr);
    CHECK(g_freeQueue != nullptr);
    CHECK(g_readyQueue != nullptr);
    CHECK(g_echoFreeQueue != nullptr);
    CHECK(g_echoQueue != nullptr);
    CHECK(g_freeQueue->count == kTxQueueSize);
    CHECK(g_readyQueue->count == 0);
    CHECK(g_echoFreeQueue->count == kEchoQueueSize);
    CHECK(g_echoQueue->count == 0);
    CHECK(g_netTaskStarted);
    CHECK(g_vTaskDeleteCalls == 0);
    CHECK(g_lastDeletedTask == nullptr);
}

TEST_CASE("WiFi: sendJsonLine distinguishes Ok, RetryableFail, and PartialFail") {
    resetQueuesAndSerial();
    StringPrint reference;
    azaraC::toJson(msg, reference);
    const std::string line = reference.str() + "\n";
    REQUIRE(line.size() > 4);

    TxSlot slot{};
    size_t required = 0;
    size_t written = azaraC::toJson(msg, slot.buf, sizeof(slot.buf), &required);
    REQUIRE(required == written);
    slot.len = written;

    // 1. 一度だけの短い書き込み (budget = 4) は writeAll() が残りバイトを送り切り Ok を返す
    wifiClient = WiFiClient{};
    REQUIRE(connectServer());
    wifiClient.budget = 4;
    CHECK(sendJsonLine(slot) == SendResult::Ok);
    CHECK(wifiClient.sent == line);
    CHECK(wifiClient.connected());

    // 2. 最初から 0 バイト失敗は RetryableFail を返し、再接続後に再送可能
    wifiClient = WiFiClient{};
    REQUIRE(connectServer());
    wifiClient.budget = 0;
    uint8_t pendingIdx = 0;
    bool hasPending = true;
    bool tcpStarted = false;
    uint32_t lastTcpAttempt = 0;
    REQUIRE(xQueueReceive(g_freeQueue, &pendingIdx, 0) == pdTRUE);
    g_txSlots[pendingIdx] = slot;

    const SendResult retryRes = sendJsonLine(g_txSlots[pendingIdx]);
    CHECK(retryRes == SendResult::RetryableFail);
    CHECK(wifiClient.sent.empty());
    handleSendResult(retryRes, pendingIdx, hasPending, tcpStarted, lastTcpAttempt);
    CHECK_FALSE(wifiClient.connected());
    CHECK(hasPending);
    CHECK(tcpStarted);
    CHECK(g_freeQueue->count == kTxQueueSize - 1);
    CHECK(g_resentPartial.load() == 0);
    CHECK(wifiClient.connections == 1);
    REQUIRE(connectServer());
    wifiClient.budget = SIZE_MAX;
    CHECK(wifiClient.connections == 2);
    const SendResult okRes = sendJsonLine(g_txSlots[pendingIdx]);
    CHECK(okRes == SendResult::Ok);
    CHECK(wifiClient.sent == line);
    handleSendResult(okRes, pendingIdx, hasPending, tcpStarted, lastTcpAttempt);
    CHECK_FALSE(hasPending);
    CHECK(g_freeQueue->count == kTxQueueSize);

    // 3. 本文途中・改行直前での失敗は PartialFail を返し、切断して全文を再送する
    for (size_t budget : {size_t{4}, line.size() - 1}) {
        CAPTURE(budget);
        resetQueuesAndSerial();
        wifiClient = WiFiClient{};
        REQUIRE(connectServer());
        uint8_t dropIdx = 0;
        REQUIRE(xQueueReceive(g_freeQueue, &dropIdx, 0) == pdTRUE);
        g_txSlots[dropIdx] = slot;
        bool dropPending = true;
        bool dropTcpStarted = false;
        uint32_t dropLastAttempt = 0;
        now = 5000;
        wifiClient.budget = budget;
        wifiClient.failAfterShortWrite = true;
        const SendResult dropRes = sendJsonLine(g_txSlots[dropIdx]);
        CHECK(dropRes == SendResult::PartialFail);
        CHECK(wifiClient.sent == line.substr(0, budget));
        handleSendResult(dropRes, dropIdx, dropPending, dropTcpStarted, dropLastAttempt);
        CHECK_FALSE(wifiClient.connected());
        CHECK(dropPending);
        CHECK(dropTcpStarted);
        CHECK(dropLastAttempt == 5000);
        now = 0;
        CHECK(g_freeQueue->count == kTxQueueSize - 1);
        CHECK(g_resentPartial.load() == 1);

        // 再接続後は同じ通報を全文送り、スロットを返却する
        REQUIRE(connectServer());
        wifiClient.budget = SIZE_MAX;
        const SendResult again = sendJsonLine(g_txSlots[dropIdx]);
        CHECK(wifiClient.sent == line);
        handleSendResult(again, dropIdx, dropPending, dropTcpStarted, dropLastAttempt);
        CHECK_FALSE(dropPending);
        CHECK(g_freeQueue->count == kTxQueueSize);
    }
}

TEST_CASE("WiFi: connectServer respects timeout and disconnects on failure") {
    resetQueuesAndSerial();
    wifiClient = WiFiClient{};
    wifiClient.connectDelayMs = 250;
    REQUIRE(connectServer());
    CHECK(wifiClient.connected());
    CHECK(wifiClient.connections == 1);

    wifiClient = WiFiClient{};
    wifiClient.connectDelayMs = kTcpConnectTimeoutMs + 1;
    CHECK_FALSE(connectServer());
    CHECK_FALSE(wifiClient.connected());
    CHECK(wifiClient.connections == 1);
}

TEST_CASE("WiFi: disconnect right after a complete line is Ok, not a resend") {
    resetQueuesAndSerial();
    TxSlot& slot = g_txSlots[0];
    slot.len = 4;
    std::memcpy(slot.buf, "abcd", 5);
    REQUIRE(connectServer());
    wifiClient.closeAfter = 5; // 本文 4 B + 改行
    CHECK(sendJsonLine(slot) == SendResult::Ok);
    CHECK(wifiClient.sent == "abcd\n");

    wifiClient = WiFiClient{};
    REQUIRE(connectServer());
    wifiClient.closeAfter = 4; // 改行の前で切断
    CHECK(sendJsonLine(slot) == SendResult::PartialFail);

    wifiClient = WiFiClient{};
    REQUIRE(connectServer());
    wifiClient.closeAfter = 2; // 1 回の write の途中で切断
    CHECK(sendJsonLine(slot) == SendResult::PartialFail);
    CHECK(wifiClient.sent == "ab");
}

TEST_CASE("WiFi: overflow prefers a returned free slot over evicting a queued report") {
    resetQueuesAndSerial();
    uint8_t idx = 0;
    REQUIRE(xQueueReceive(g_freeQueue, &idx, 0) == pdTRUE);
    REQUIRE(xQueueSend(g_readyQueue, &idx, 0) == pdTRUE);
    uint8_t got = 255;
    REQUIRE(acquireOverflowSlot(got));
    CHECK(got != idx);
    CHECK(g_readyQueue->count == 1);
    CHECK(g_droppedOldest.load() == 0);
}

TEST_CASE("WiFi: drainEchoQueue stops at its bound") {
    resetQueuesAndSerial();
    for (int i = 0; i < 3; ++i) enqueueEcho("x", 1);
    CHECK(drainEchoQueue(2) == 2);
    CHECK(g_echoQueue->count == 1);
}

TEST_CASE("WiFi: networkTaskStep sends a queued report and releases the slot") {
    resetQueuesAndSerial();
    uint8_t idx = 0;
    REQUIRE(xQueueReceive(g_freeQueue, &idx, 0) == pdTRUE);
    g_txSlots[idx].len = 2;
    std::memcpy(g_txSlots[idx].buf, "{}", 3);
    REQUIRE(xQueueSend(g_readyQueue, &idx, 0) == pdTRUE);

    NetState st;
    networkTaskStep(st); // TCP 接続
    CHECK(wifiClient.connections == 1);
    CHECK(wifiClient.sent.empty());
    networkTaskStep(st); // 送信
    CHECK(wifiClient.sent == "{}\n");
    CHECK_FALSE(st.hasPending);
    CHECK(g_freeQueue->count == kTxQueueSize);
}

TEST_CASE("WiFi: after a partial write the next network steps resend the whole report") {
    resetQueuesAndSerial();
    now = 0;
    uint8_t idx = 0;
    REQUIRE(xQueueReceive(g_freeQueue, &idx, 0) == pdTRUE);
    g_txSlots[idx].len = 4;
    std::memcpy(g_txSlots[idx].buf, "abcd", 5);
    REQUIRE(xQueueSend(g_readyQueue, &idx, 0) == pdTRUE);

    NetState st;
    networkTaskStep(st); // TCP 接続
    now = 1000;
    wifiClient.budget = 2;
    wifiClient.failAfterShortWrite = true;
    networkTaskStep(st); // 部分書き込みで失敗
    CHECK(wifiClient.sent == "ab");
    CHECK_FALSE(wifiClient.connected());
    CHECK(wifiClient.connections == 1);

    wifiClient.budget = SIZE_MAX;
    now = 1000 + kReconnectIntervalMs - 1;
    networkTaskStep(st); // 再接続間隔未満なので未再接続
    CHECK_FALSE(wifiClient.connected());
    CHECK(wifiClient.connections == 1);

    now = 1000 + kReconnectIntervalMs;
    networkTaskStep(st); // 再接続
    CHECK(wifiClient.connections == 2);
    networkTaskStep(st); // 全文を再送
    CHECK(wifiClient.sent == "abcd\n");
    CHECK(g_freeQueue->count == kTxQueueSize);
    now = 0;
}

TEST_CASE("WiFi: after a zero-byte send failure the next network steps wait before reconnecting") {
    resetQueuesAndSerial();
    uint8_t idx = 0;
    REQUIRE(xQueueReceive(g_freeQueue, &idx, 0) == pdTRUE);
    g_txSlots[idx].len = 4;
    std::memcpy(g_txSlots[idx].buf, "abcd", 5);
    REQUIRE(xQueueSend(g_readyQueue, &idx, 0) == pdTRUE);

    NetState st;
    networkTaskStep(st); // TCP 接続（時刻 0）
    REQUIRE(wifiClient.connected());

    // 接続から再接続間隔を過ぎた後の失敗でも、失敗時刻から数え直す
    const uint32_t failedAt = kReconnectIntervalMs * 2;
    now = failedAt;
    wifiClient.budget = 0;
    networkTaskStep(st);
    CHECK_FALSE(wifiClient.connected());
    CHECK(st.hasPending);
    CHECK(g_resentPartial.load() == 0);

    wifiClient.budget = SIZE_MAX;
    now = failedAt + kReconnectIntervalMs - 1;
    networkTaskStep(st);
    CHECK(wifiClient.connections == 1);

    now = failedAt + kReconnectIntervalMs;
    networkTaskStep(st);
    CHECK(wifiClient.connections == 2);
    networkTaskStep(st);
    CHECK(wifiClient.sent == "abcd\n");
    CHECK(g_freeQueue->count == kTxQueueSize);
}

TEST_CASE("WiFi: TCP reconnect interval starts when the failed attempt returns") {
    resetQueuesAndSerial();
    wifiClient.connectDelayMs = kTcpConnectTimeoutMs + 1;
    wifiClient.onConnect = [] { now += kTcpConnectTimeoutMs; };

    NetState st;
    now = 1000;
    networkTaskStep(st);
    REQUIRE(wifiClient.connections == 1);
    const uint32_t returnedAt = 1000 + kTcpConnectTimeoutMs;
    REQUIRE(now == returnedAt);

    now = returnedAt + kReconnectIntervalMs - 1;
    networkTaskStep(st);
    CHECK(wifiClient.connections == 1);

    now = returnedAt + kReconnectIntervalMs;
    networkTaskStep(st);
    CHECK(wifiClient.connections == 2);
}

TEST_CASE("WiFi: Wi-Fi reconnect interval starts when the failed attempt returns") {
    resetQueuesAndSerial();
    WiFi.currentStatus = WL_CONNECTED + 1;
    delayAdvancesClock = true;

    NetState st;
    now = 1000;
    networkTaskStep(st);
    REQUIRE(WiFi.begins == 1);
    REQUIRE(WiFi.reconnects == 0);
    const uint32_t returnedAt = now;
    REQUIRE(returnedAt - 1000 > kReconnectIntervalMs); // 待機が再接続間隔より長い

    now = returnedAt + kReconnectIntervalMs - 1;
    networkTaskStep(st);
    CHECK(WiFi.reconnects == 0);

    now = returnedAt + kReconnectIntervalMs;
    networkTaskStep(st);
    CHECK(WiFi.begins == 1);
    CHECK(WiFi.reconnects == 1);
    CHECK(wifiClient.connections == 0);
}

TEST_CASE("WiFi: networkTaskStep reports every loss counter once") {
    resetQueuesAndSerial();
    g_droppedOldest.store(11);
    g_skippedTooLarge.store(12);
    g_droppedFull.store(13);
    g_resentPartial.store(14);
    g_echoDropped.store(15);

    NetState st;
    networkTaskStep(st);
    const std::string out = Serial.str();
    CHECK(out.find("[tcp] dropped oldest (TX queue full): 11") != std::string::npos);
    CHECK(out.find("[tcp] skipped (JSON exceeds buffer): 12") != std::string::npos);
    CHECK(out.find("[tcp] dropped (TX queue full): 13") != std::string::npos);
    CHECK(out.find("[tcp] partial write, resending: 14") != std::string::npos);
    CHECK(out.find("[serial] echo dropped (echo queue full): 15") != std::string::npos);

    Serial.clear();
    networkTaskStep(st);
    CHECK(Serial.str().find("dropped") == std::string::npos);
    CHECK(Serial.str().find("skipped") == std::string::npos);
    CHECK(Serial.str().find("resending") == std::string::npos);
}

TEST_CASE("WiFi: oversized JSON returns its slot while the TX queue has room") {
    resetQueuesAndSerial();
    // 枠を 1 つでも漏らすと、枠数を超える回数で尽きて以後の通報を送れなくなる
    for (size_t i = 0; i < kTxQueueSize + 1; ++i) {
        CAPTURE(i);
        handleDecodedMessage(msg, 16);
        CHECK(g_freeQueue->count == kTxQueueSize);
    }
    CHECK(g_readyQueue->count == 0);
    CHECK(g_echoQueue->count == 0);
    CHECK(g_droppedOldest.load() == 0);
    CHECK(g_skippedTooLarge.load() == kTxQueueSize + 1);

    handleDecodedMessage(msg);
    CHECK(g_readyQueue->count == 1);
}

TEST_CASE("WiFi: networkTaskStep drains echo only when the echo task is missing") {
    resetQueuesAndSerial();
    NetState st;
    enqueueEcho("x", 1);
    networkTaskStep(st);
    CHECK(g_echoQueue->count == 1);
    g_echoTaskStarted = false;
    networkTaskStep(st);
    CHECK(g_echoQueue->count == 0);
    CHECK(g_echoFreeQueue->count == kEchoQueueSize);
}

TEST_CASE("WiFi: setup falls back to the network task when the echo task cannot be created") {
    resetQueuesAndSerial();
    g_xTaskCreateStaticOk = false;
    setup();
    CHECK_FALSE(g_echoTaskStarted);
    CHECK(g_netTaskStarted);
    CHECK(Serial.str().find("[serial] echo task creation failed") != std::string::npos);
    CHECK(g_vTaskDeleteCalls == 0);
    CHECK(g_lastDeletedTask == nullptr);
}

TEST_CASE("WiFi: echoTaskStep prints one line and returns the slot") {
    resetQueuesAndSerial();
    enqueueEcho("x", 1);
    enqueueEcho("y", 1);
    echoTaskStep(0);
    CHECK(Serial.str().find('x') != std::string::npos);
    CHECK(g_echoQueue->count == 1);
    CHECK(g_echoFreeQueue->count == kEchoQueueSize - 1);
}

TEST_CASE("WiFi: setup deletes echoTask when networkTask creation fails") {
    resetQueuesAndSerial();
    g_xTaskCreateReturn = pdFAIL;
    setup();
    CHECK_FALSE(g_netTaskStarted);
    CHECK_FALSE(g_echoTaskStarted);
    CHECK(g_vTaskDeleteCalls == 1);
    CHECK(g_lastDeletedTask == &g_echoTaskBuffer);
    CHECK(Serial.str().find("[net] task creation failed") != std::string::npos);
}

TEST_CASE("WiFi: setup skips vTaskDelete when both task creations fail") {
    resetQueuesAndSerial();
    g_xTaskCreateStaticOk = false;
    g_xTaskCreateReturn = pdFAIL;
    setup();
    CHECK_FALSE(g_echoTaskStarted);
    CHECK_FALSE(g_netTaskStarted);
    CHECK(g_vTaskDeleteCalls == 0);
    CHECK(g_lastDeletedTask == nullptr);
    CHECK(Serial.str().find("[serial] echo task creation failed") != std::string::npos);
    CHECK(Serial.str().find("[net] task creation failed") != std::string::npos);
}

#if AZARAC_ENABLE_SEISMIC
TEST_CASE("WiFi: xTaskCreate failure falls back to synchronous echo without touching queues") {
    auto report = [](uint8_t intensity) {
        uint8_t bits[32] = {};
        setBits(bits, 0, 8, 0x53);
        setBits(bits, 8, 6, 43);
        setBits(bits, 14, 3, 2);
        setBits(bits, 17, 4, 3);
        setBits(bits, 69, 3, intensity);
        setBits(bits, 72, 6, 13);
        setBits(bits, 214, 6, 1);
        setBits(bits, 226, 24, crc24qRef(bits, 226));
        return makeNmeaQzqsm(58, bits);
    };

    resetQueuesAndSerial();
    g_xTaskCreateReturn = pdFAIL;
    setup();
    CHECK_FALSE(g_netTaskStarted);
    CHECK_FALSE(g_echoTaskStarted);
    CHECK(g_vTaskDeleteCalls == 1);
    CHECK(g_lastDeletedTask == &g_echoTaskBuffer);
    CHECK(Serial.str().find("[net] task creation failed") != std::string::npos);

    Serial.clear();
    parser.reset();
    Serial1.input = report(4) + "\r\n";
    Serial1.pos = 0;

    loop();

    CHECK(g_freeQueue->count == kTxQueueSize);
    CHECK(g_readyQueue->count == 0);
    CHECK(g_echoFreeQueue->count == kEchoQueueSize);
    CHECK(g_echoQueue->count == 0);
    CHECK(Serial.str().find("\"intensity\":4") != std::string::npos);

    // バッファ超過時は g_skippedTooLarge を加算し、drainTxCounters() で出力される
    Serial.clear();
    handleDecodedMessage(msg, 16);
    CHECK(g_freeQueue->count == kTxQueueSize);
    CHECK(g_readyQueue->count == 0);
    CHECK(g_skippedTooLarge.load() == 0); // drainTxCounters() が 0 に戻すため出力で確認
    CHECK(Serial.str().find("[tcp] skipped (JSON exceeds buffer): ") != std::string::npos);
}

TEST_CASE("WiFi: loop drains >256 B of UART input and queues reports while disconnected") {
    auto report = [](uint8_t intensity) {
        uint8_t bits[32] = {};
        setBits(bits, 0, 8, 0x53);
        setBits(bits, 8, 6, 43);
        setBits(bits, 14, 3, 2);
        setBits(bits, 17, 4, 3);
        setBits(bits, 69, 3, intensity);
        setBits(bits, 72, 6, 13);
        setBits(bits, 214, 6, 1);
        setBits(bits, 226, 24, crc24qRef(bits, 226));
        return makeNmeaQzqsm(58, bits);
    };

    resetQueuesAndSerial();
    parser.reset();
    // 既定の UART RX バッファ (256 B) を大きく超える NMEA ゴミデータ + 通報を流し込む
    const std::string filler(512, 'X');
    const std::string first = report(3);
    const std::string second = report(5);
    Serial1.input = filler + first + "\r\n" + second;
    Serial1.pos = 0;
    wifiClient = WiFiClient{};
    REQUIRE_FALSE(wifiClient.connected());

    loop();

    CHECK(wifiClient.connections == 0);
    CHECK(Serial1.available() == 0);
    REQUIRE(g_readyQueue->count == 2);
    REQUIRE(g_echoQueue->count == 2);

    uint8_t idx0 = 255;
    uint8_t idx1 = 255;
    REQUIRE(xQueueReceive(g_readyQueue, &idx0, 0) == pdTRUE);
    REQUIRE(xQueueReceive(g_readyQueue, &idx1, 0) == pdTRUE);
    CHECK(idx0 != idx1);

    REQUIRE(connectServer());
    CHECK(sendJsonLine(g_txSlots[idx0]) == SendResult::Ok);
    const std::string sent0 = wifiClient.sent;
    wifiClient.sent.clear();
    CHECK(sendJsonLine(g_txSlots[idx1]) == SendResult::Ok);
    const std::string sent1 = wifiClient.sent;
    CHECK(sent0.find("\"intensity\":3") != std::string::npos);
    CHECK(sent1.find("\"intensity\":5") != std::string::npos);
}

TEST_CASE("WiFi: when TX queue is full, loop drops oldest report and keeps latest 4") {
    auto report = [](uint8_t intensity) {
        uint8_t bits[32] = {};
        setBits(bits, 0, 8, 0x53);
        setBits(bits, 8, 6, 43);
        setBits(bits, 14, 3, 2);
        setBits(bits, 17, 4, 3);
        setBits(bits, 69, 3, intensity);
        setBits(bits, 72, 6, 13);
        setBits(bits, 214, 6, 1);
        setBits(bits, 226, 24, crc24qRef(bits, 226));
        return makeNmeaQzqsm(58, bits);
    };

    resetQueuesAndSerial();
    parser.reset();
    // 5 件連続で投入（intensity 1, 2, 3, 4, 5）。最古の 1 が捨てられ、2, 3, 4, 5 が残る。
    // エコーキューは 4 スロットなので 5 件目のエコーは g_echoDropped でカウントされる。
    std::string stream;
    for (uint8_t intensity = 1; intensity <= 5; ++intensity) {
        stream += report(intensity) + "\r\n";
    }
    Serial1.input = stream;
    Serial1.pos = 0;
    wifiClient = WiFiClient{};

    loop();

    CHECK(Serial1.available() == 0);
    CHECK(g_freeQueue->count == 0);
    REQUIRE(g_readyQueue->count == kTxQueueSize);
    CHECK(g_droppedOldest.load() == 1);
    CHECK(g_echoQueue->count == kEchoQueueSize);
    CHECK(g_echoDropped.load() == 1);
    drainTxCounters();
    CHECK(Serial.str().find("[tcp] dropped oldest (TX queue full)") != std::string::npos);
    CHECK(Serial.str().find("[serial] echo dropped (echo queue full): ") != std::string::npos);

    for (uint8_t expected = 2; expected <= 5; ++expected) {
        uint8_t idx = 255;
        REQUIRE(xQueueReceive(g_readyQueue, &idx, 0) == pdTRUE);
        const std::string json(g_txSlots[idx].buf, g_txSlots[idx].len);
        const std::string needle = "\"intensity\":" + std::to_string(expected);
        CHECK(json.find(needle) != std::string::npos);
    }
}

TEST_CASE("WiFi: when TX queue is full, oversized JSON does not evict existing queued reports") {
    auto report = [](uint8_t intensity) {
        uint8_t bits[32] = {};
        setBits(bits, 0, 8, 0x53);
        setBits(bits, 8, 6, 43);
        setBits(bits, 14, 3, 2);
        setBits(bits, 17, 4, 3);
        setBits(bits, 69, 3, intensity);
        setBits(bits, 72, 6, 13);
        setBits(bits, 214, 6, 1);
        setBits(bits, 226, 24, crc24qRef(bits, 226));
        return makeNmeaQzqsm(58, bits);
    };

    resetQueuesAndSerial();
    parser.reset();
    std::string stream;
    for (uint8_t intensity = 1; intensity <= 4; ++intensity) {
        stream += report(intensity) + "\r\n";
    }
    Serial1.input = stream;
    Serial1.pos = 0;
    loop();

    REQUIRE(g_freeQueue->count == 0);
    REQUIRE(g_readyQueue->count == kTxQueueSize);
    REQUIRE(g_echoQueue->count == kEchoQueueSize);

    // 満杯状態で maxJsonLen=16 を渡すと、既存キューは破棄されず skipped のみ増える
    handleDecodedMessage(msg, 16);

    CHECK(g_droppedOldest.load() == 0);
    CHECK(g_skippedTooLarge.load() == 1);
    CHECK(g_echoDropped.load() == 0);
    REQUIRE(g_readyQueue->count == kTxQueueSize);

    for (uint8_t expected = 1; expected <= 4; ++expected) {
        uint8_t idx = 255;
        REQUIRE(xQueueReceive(g_readyQueue, &idx, 0) == pdTRUE);
        const std::string json(g_txSlots[idx].buf, g_txSlots[idx].len);
        const std::string needle = "\"intensity\":" + std::to_string(expected);
        CHECK(json.find(needle) != std::string::npos);
    }
}

TEST_CASE("WiFi: independent echo queue delivers all queued messages without double echo") {
    auto report = [](uint8_t intensity) {
        uint8_t bits[32] = {};
        setBits(bits, 0, 8, 0x53);
        setBits(bits, 8, 6, 43);
        setBits(bits, 14, 3, 2);
        setBits(bits, 17, 4, 3);
        setBits(bits, 69, 3, intensity);
        setBits(bits, 72, 6, 13);
        setBits(bits, 214, 6, 1);
        setBits(bits, 226, 24, crc24qRef(bits, 226));
        return makeNmeaQzqsm(58, bits);
    };

    resetQueuesAndSerial();
    parser.reset();
    std::string stream;
    for (uint8_t intensity = 1; intensity <= 3; ++intensity) {
        stream += report(intensity) + "\r\n";
    }
    Serial1.input = stream;
    Serial1.pos = 0;
    loop();

    REQUIRE(g_echoQueue->count == 3);
    REQUIRE(g_readyQueue->count == 3);

    // 実運用の drainEchoQueue() を 2 回呼んでも二重エコーしない
    CHECK(drainEchoQueue() == 3);
    CHECK(drainEchoQueue() == 0);

    CHECK(g_echoQueue->count == 0);
    CHECK(g_echoFreeQueue->count == kEchoQueueSize);
    CHECK(g_echoDropped.load() == 0);

    const std::string out = Serial.str();
    for (uint8_t intensity = 1; intensity <= 3; ++intensity) {
        const std::string needle = "\"intensity\":" + std::to_string(intensity);
        const size_t first = out.find(needle);
        CHECK(first != std::string::npos);
        CHECK(out.find(needle, first + 1) == std::string::npos);
    }
}
#endif

TEST_CASE("WiFi: SerialStub println prints uint32_t values >= 2^31 without sign conversion") {
    resetQueuesAndSerial();
    Serial.println(uint32_t{2147483648u});
    Serial.println(UINT32_MAX);
    CHECK(Serial.str() == "2147483648\n4294967295\n");

    resetQueuesAndSerial();
    g_droppedOldest.store(uint32_t{2147483648u});
    drainTxCounters();
    CHECK(Serial.str().find("[tcp] dropped oldest (TX queue full): 2147483648\n") != std::string::npos);
}

} // namespace wifi_example
