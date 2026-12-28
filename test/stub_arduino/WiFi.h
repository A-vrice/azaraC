#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

constexpr int WL_CONNECTED = 1;
struct WiFiStub {
    int currentStatus = WL_CONNECTED;
    unsigned begins = 0;
    unsigned reconnects = 0;

    void begin(const char*, const char*) { ++begins; }
    void reconnect() { ++reconnects; }
    void setAutoReconnect(bool) {}
    int status() const { return currentStatus; }
    const char* localIP() const { return "127.0.0.1"; }
};
inline WiFiStub WiFi;

class WiFiClient {
public:
    bool open = false;
    bool failAfterShortWrite = false;
    int32_t connectDelayMs = 0;
    unsigned connections = 0;
    size_t budget = SIZE_MAX;
    size_t closeAfter = SIZE_MAX; // この総バイト数を受け付けた直後に切断する
    std::string sent;
    void (*onConnect)() = nullptr; // connect() の待機中に時計を進めるためのフック

    bool connected() const { return open; }
    bool connect(const char*, int, int32_t timeoutMs) {
        ++connections;
        if (onConnect) onConnect();
        if (connectDelayMs > timeoutMs) return false;
        open = true;
        sent.clear();
        return true;
    }
    void stop() { open = false; }
    size_t write(uint8_t b) { return write(&b, 1); }
    size_t write(const uint8_t* data, size_t size) {
        if (!open) return 0;
        size_t n = size < budget ? size : budget;
        const size_t remaining = (sent.size() < closeAfter) ? (closeAfter - sent.size()) : 0;
        if (n > remaining) n = remaining;
        sent.append(reinterpret_cast<const char*>(data), n);
        if (sent.size() >= closeAfter) open = false;
        // 一度だけ短い書き込みになってもソケットは接続中のままにする。
        // failAfterShortWrite が true の場合は次回以降の書き込みを 0 バイト失敗にする。
        budget = (n == size) ? (budget - n) : (failAfterShortWrite ? 0 : SIZE_MAX);
        return n;
    }
};
