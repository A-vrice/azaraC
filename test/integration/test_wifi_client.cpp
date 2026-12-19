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
uint32_t millis() { return 0; }
void delay(uint32_t) {}

#define ESP32
#include "../../examples/wifi_client/wifi_client.ino"
#undef ESP32

TEST_CASE("WiFi: short writes discard the socket before reconnecting") {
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
        CHECK_FALSE(serverConnected);
        CHECK_FALSE(wifiClient.connected());
        CHECK(wifiClient.sent == line.substr(0, budget));

        wifiClient.budget = SIZE_MAX;
        REQUIRE(connectServer());
        CHECK(wifiClient.connections == 2);
        REQUIRE(sendJson(msg));
        CHECK(wifiClient.sent == line);
        CHECK(wifiClient.connected());
        CHECK(serverConnected);
    }
}
} // namespace wifi_example
