#include <azaraC.h>
#include <WiFi.h>
#include "doctest.h"

namespace wifi_example {
struct SerialStub : StringPrint {
    void begin(int, int = 0, int = 0, int = 0) {}
    explicit operator bool() const { return true; }
    int available() const { return 0; }
    int read() const { return -1; }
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

TEST_CASE("WiFi: short writes reconnect before the next message in the same loop") {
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
        CHECK(wifiClient.connections == 2);
        CHECK(wifiClient.sent.empty());
        REQUIRE(sendJson(msg));
        CHECK(wifiClient.sent == line);
        CHECK(wifiClient.connected());
        CHECK(serverConnected);
    }
}

TEST_CASE("WiFi: failed reconnect waits for the retry interval") {
    wifiClient = WiFiClient{};
    REQUIRE(connectServer());
    wifiClient.reachable = false;
    wifiClient.budget = 4;
    now = RECONNECT_INTERVAL + 1;
    CHECK_FALSE(sendJson(msg));
    CHECK_FALSE(serverConnected);
    CHECK_FALSE(wifiClient.connected());
    CHECK(wifiClient.sent.size() == 4);
    CHECK(wifiClient.connections == 2);
    CHECK_FALSE(sendJson(msg));
    wifiClient.reachable = true;
    loop();
    CHECK(wifiClient.connections == 2);
    now += RECONNECT_INTERVAL + 1;
    loop();
    CHECK(wifiClient.connections == 3);
    CHECK(serverConnected);
}
} // namespace wifi_example
