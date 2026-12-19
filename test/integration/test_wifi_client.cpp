#include <azaraC.h>
#include <WiFi.h>
#include "doctest.h"
#include "../test_helpers.h"

namespace wifi_example {
struct SerialStub : StringPrint {
    void begin(int, int = 0, int = 0, int = 0) {}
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

TEST_CASE("WiFi: short writes schedule a reconnect before the next message") {
    StringPrint reference;
    azaraC::toJson(msg, reference);
    const std::string line = reference.str() + "\n";
    REQUIRE(line.size() > 4);
    for (size_t budget : {size_t{0}, size_t{4}, line.size() - 1}) {
        CAPTURE(budget);
        wifiClient = WiFiClient{};
        REQUIRE(connectServer());
        wifiClient.budget = budget;
        CHECK_FALSE(sendJson(msg));
        CHECK_FALSE(wifiClient.connected());
        CHECK(wifiClient.connections == 1);
        CHECK(wifiClient.sent == line.substr(0, budget));
        loop();
        CHECK(wifiClient.connections == 2);
        CHECK(wifiClient.sent.empty());
        REQUIRE(sendJson(msg));
        CHECK(wifiClient.sent == line);
        CHECK(wifiClient.connected());
        CHECK(serverConnected);
    }
}

TEST_CASE("WiFi: a slow server accepts initial and scheduled connections after a fast retry times out") {
    wifiClient = WiFiClient{};
    wifiClient.connectDelayMs = 250;
    REQUIRE(connectServer());
    wifiClient.budget = 4;
    now = RECONNECT_INTERVAL + 1;
    CHECK_FALSE(sendJson(msg));
    CHECK_FALSE(serverConnected);
    CHECK_FALSE(wifiClient.connected());
    CHECK(wifiClient.sent.size() == 4);
    CHECK(wifiClient.connections == 1);
    loop();
    CHECK(wifiClient.connections == 2);
    CHECK_FALSE(sendJson(msg));
    loop();
    CHECK(wifiClient.connections == 2);
    now += RECONNECT_INTERVAL + 1;
    loop();
    CHECK(wifiClient.connections == 3);
    CHECK(serverConnected);
}

#if AZARAC_ENABLE_SEISMIC
TEST_CASE("WiFi: leave the next UART report queued until the reconnect attempt") {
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
    parser.reset();
    const auto second = report(5);
    Serial1.input = report(3) + second;
    Serial1.pos = 0;
    wifiClient = WiFiClient{};
    REQUIRE(connectServer());
    wifiClient.budget = 4;
    loop();
    CHECK(wifiClient.connections == 1);
    CHECK(Serial1.available() >= second.size());
    loop();
    CHECK(wifiClient.connections == 2);
    CHECK(Serial1.available() == 0);
    REQUIRE(msg.getMt43() != nullptr);
    REQUIRE(msg.getMt43()->getSeismic() != nullptr);
    CHECK(msg.getMt43()->getSeismic()->entries[0].intensity_code == 5);
    StringPrint reference;
    azaraC::toJson(msg, reference);
    CHECK(wifiClient.sent == reference.str() + "\n");
}
#endif
} // namespace wifi_example
