#include <atomic>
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
    void println(int) {}
};
SerialStub Serial, Serial1;
constexpr int SERIAL_8N1 = 0;
uint32_t now = 0;
uint32_t millis() { return now; }
void delay(uint32_t) {}

#define ESP32
#include "../../examples/wifi_client/wifi_client.ino"
#undef ESP32

namespace {
void resetQueuesAndSerial() {
    Serial.clear();
    Serial1.input.clear();
    Serial1.pos = 0;
    g_droppedOldest.store(0);
    g_skippedTooLarge.store(0);
    g_droppedFull.store(0);
    g_serialMutex = xSemaphoreCreateMutexStatic(&g_serialMutexBuffer);
    g_freeQueue = xQueueCreateStatic(kTxQueueSize, sizeof(uint8_t), g_freeQueueStorage, &g_freeQueueBuffer);
    g_readyQueue = xQueueCreateStatic(kTxQueueSize, sizeof(uint8_t), g_readyQueueStorage, &g_readyQueueBuffer);
    for (uint8_t i = 0; i < kTxQueueSize; ++i) {
        xQueueSend(g_freeQueue, &i, 0);
    }
}
} // namespace

TEST_CASE("WiFi: setup expands UART RX buffer and initializes queues") {
    Serial1.rxBufferSize = 0;
    setup();
    CHECK(Serial1.rxBufferSize == kUartRxBufferSize);
    CHECK(Serial1.rxBufferSize >= 2048);
    CHECK(g_serialMutex != nullptr);
    CHECK(g_freeQueue != nullptr);
    CHECK(g_readyQueue != nullptr);
    CHECK(g_freeQueue->count == kTxQueueSize);
    CHECK(g_readyQueue->count == 0);
}

TEST_CASE("WiFi: sendJsonLine retries transient short writes and stop recovers from zero-byte failure") {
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

    // 一度だけの短い書き込み (budget = 4) は writeAll() が残りバイトを送り切る
    wifiClient = WiFiClient{};
    REQUIRE(connectServer());
    wifiClient.budget = 4;
    REQUIRE(sendJsonLine(slot));
    CHECK(wifiClient.sent == line);
    CHECK(wifiClient.connected());

    // 本文送信直後の改行書き込みが 0 バイト失敗、または最初から 0 バイト失敗した場合は切断・再接続で復旧
    for (size_t budget : {size_t{0}, line.size() - 1}) {
        CAPTURE(budget);
        wifiClient = WiFiClient{};
        REQUIRE(connectServer());
        wifiClient.budget = budget;
        CHECK_FALSE(sendJsonLine(slot));
        CHECK(wifiClient.sent == line.substr(0, budget));
        wifiClient.stop();
        CHECK_FALSE(wifiClient.connected());
        CHECK(wifiClient.connections == 1);
        REQUIRE(connectServer());
        CHECK(wifiClient.connections == 2);
        CHECK(wifiClient.sent.empty());
        REQUIRE(sendJsonLine(slot));
        CHECK(wifiClient.sent == line);
        CHECK(wifiClient.connected());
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

#if AZARAC_ENABLE_SEISMIC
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

    uint8_t idx0 = 255;
    uint8_t idx1 = 255;
    REQUIRE(xQueueReceive(g_readyQueue, &idx0, 0) == pdTRUE);
    REQUIRE(xQueueReceive(g_readyQueue, &idx1, 0) == pdTRUE);
    CHECK(idx0 != idx1);

    REQUIRE(connectServer());
    CHECK(sendJsonLine(g_txSlots[idx0]));
    const std::string sent0 = wifiClient.sent;
    wifiClient.sent.clear();
    CHECK(sendJsonLine(g_txSlots[idx1]));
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
    drainTxCounters();
    CHECK(Serial.str().find("[tcp] dropped oldest (TX queue full)") != std::string::npos);

    for (uint8_t expected = 2; expected <= 5; ++expected) {
        uint8_t idx = 255;
        REQUIRE(xQueueReceive(g_readyQueue, &idx, 0) == pdTRUE);
        const std::string json(g_txSlots[idx].buf, g_txSlots[idx].len);
        const std::string needle = "\"intensity\":" + std::to_string(expected);
        CHECK(json.find(needle) != std::string::npos);
    }
}
#endif
} // namespace wifi_example
