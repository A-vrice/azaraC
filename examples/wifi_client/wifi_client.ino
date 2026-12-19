// Wi-Fi クライアントとして JSON メッセージを TCP サーバーに送信する例。
// 送信内容は「1 行 JSON」の TCP ストリームで、MQTT プロトコルではない。MQTT ブローカーへ
// 転送するには PubSubClient 等で CONNECT/PUBLISH を実装する必要がある（ポート 1883 に
// 生 JSON を送ってもブローカーは切断する）。HTTP エンドポイントへは別途 POST 実装が必要。
// WAN など信頼できない経路へ転送する場合は WiFiClientSecure（TLS）を使うこと。
//
// 必要な設定:
//   - WIFI_SSID: Wi-Fiネットワーク名
//   - WIFI_PASS: Wi-Fiパスワード
//   - SERVER_HOST: 送信先サーバーアドレス
//   - SERVER_PORT: 送信先ポート番号
//
// 配線 (ESP32-C3 DevKitM-1):
//   GNSS TX → GPIO4 (Serial1 RX)
//   GNSS RX → GPIO5 (Serial1 TX)
//   GND     → GND
// C6 も GPIO4/5、classic ESP32 は GPIO16/17。S3/WROVER 等は配線に合わせて変更する。

#if !defined(ESP32)
#error "wifi_client uses the ESP32 Arduino core (WiFi.h / Serial1)."
#endif

#include <azaraC.h>
#include <WiFi.h>

#ifndef WIFI_SSID
  #define WIFI_SSID "YOUR_SSID"
#endif
#ifndef WIFI_PASS
  #define WIFI_PASS "YOUR_PASS"
#endif
#ifndef SERVER_HOST
  #define SERVER_HOST "192.168.1.100"
#endif
#ifndef SERVER_PORT
  #define SERVER_PORT 1883   // 送信先 TCP ポート（1883 は MQTT の慣習だが本例は生 JSON 行を送る）
#endif

azaraC::Parser  parser;
azaraC::Message msg;
WiFiClient wifiClient;

uint32_t lastReconnectAttempt = 0;
uint32_t lastTcpAttempt = 0;
const uint32_t RECONNECT_INTERVAL = 5000;
const int32_t TCP_CONNECT_TIMEOUT_MS = 3000;
// 部分送信直後の一度だけ待ち時間を短くする。9600 bps (8N1) で約 96 バイト分。DNS 待ちは別。
const int32_t TCP_FAST_RETRY_MS = 100;
bool serverConnected = false;
bool reconnectPending = false;

static uint32_t cached_gnss_unix_time = 0;

void connectWiFi() {
    Serial.print(F("[wifi] connecting to "));
    Serial.println(WIFI_SSID);

    WiFi.begin(WIFI_SSID, WIFI_PASS);

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 20) {
        delay(500);
        Serial.print(F("."));
        attempts++;
    }

    if (WiFi.status() == WL_CONNECTED) {
        Serial.println(F(" OK"));
        Serial.print(F("[wifi] IP: "));
        Serial.println(WiFi.localIP());
    } else {
        Serial.println(F(" FAILED"));
    }
}

// TCPサーバー接続（切断時のみ再接続を試みる）
bool connectServer() {
    if (wifiClient.connected()) {
        serverConnected = true;
        return true;
    }

    Serial.print(F("[tcp] connecting to "));
    Serial.print(SERVER_HOST);
    Serial.print(F(":"));
    Serial.println(SERVER_PORT);

    const int32_t timeoutMs = reconnectPending ? TCP_FAST_RETRY_MS : TCP_CONNECT_TIMEOUT_MS;
    if (wifiClient.connect(SERVER_HOST, SERVER_PORT, timeoutMs)) {
        Serial.println(F("[tcp] connected"));
        serverConnected = true;
        return true;
    } else {
        Serial.println(F("[tcp] connection failed"));
        serverConnected = false;
        return false;
    }
}

class WifiPrint : public Print {
public:
    WiFiClient& client;
    bool failed = false;
    explicit WifiPrint(WiFiClient& c) : client(c) {}
    using Print::write;
    size_t write(uint8_t c) override {
        if (failed) return 0;
        size_t n = client.write(c);
        if (n != 1) failed = true;
        return n;
    }
    size_t write(const uint8_t* buf, size_t len) override {
        if (failed) return 0;
        size_t n = client.write(buf, len);
        if (n != len) failed = true;
        return n;
    }
};

bool sendJson(const azaraC::Message& msg) {
    if (!wifiClient.connected()) {
        serverConnected = false;
        return false;
    }

    WifiPrint wifiPrint(wifiClient);
    azaraC::toJson(msg, wifiPrint);
    wifiPrint.println();

    // toJson() は Print::write() の戻り値を検査しないため、シンク側で全バイト書き込みと接続維持を確認する。
    if (wifiPrint.failed || !wifiClient.connected()) {
        wifiClient.stop();
        serverConnected = false;
        reconnectPending = true;
        return false;
    }
    return true;
}

// ステータスLED制御（active low）。既定では ESP32C3 Dev Module（DevKitM-1 など、
// ARDUINO_ESP32C3_DEV）の内蔵 LED (GPIO8) を駆動する。GPIO8 は ESP32-C3 の strapping ピンで、
// 他の C3 ボードでは別の用途に使われていることがあるため、ボード非依存の
// CONFIG_IDF_TARGET_ESP32C3 では駆動しない。配線に合わせて WIFI_CLIENT_STATUS_LED_PIN を
// 整数のピン番号で定義すれば任意のボードで使える（-1 で無効）。
#ifndef WIFI_CLIENT_STATUS_LED_PIN
#  if defined(ARDUINO_ESP32C3_DEV)
#    define WIFI_CLIENT_STATUS_LED_PIN 8
#  else
#    define WIFI_CLIENT_STATUS_LED_PIN -1
#  endif
#endif

void setStatusLED(bool on) {
#if WIFI_CLIENT_STATUS_LED_PIN >= 0
    static bool initialized = false;
    if (!initialized) {
        pinMode(WIFI_CLIENT_STATUS_LED_PIN, OUTPUT);
        initialized = true;
    }
    digitalWrite(WIFI_CLIENT_STATUS_LED_PIN, on ? LOW : HIGH);
#else
    (void)on;
#endif
}

void setup() {
    Serial.begin(115200);
    uint32_t start = millis();
    while (!Serial && (millis() - start < 5000)) { delay(10); } // 5秒タイムアウト

    Serial.println(F("[azaraC] wifi_client ready"));

    connectWiFi();

#if defined(ARDUINO_ESP32C3_DEV) || defined(CONFIG_IDF_TARGET_ESP32C3)
    Serial1.begin(9600, SERIAL_8N1, /*rx=*/4, /*tx=*/5);
#elif defined(CONFIG_IDF_TARGET_ESP32C6) || defined(ARDUINO_ESP32C6_DEV)
    // ESP32-C6 は GPIO16/17 が UART0（Serial 出力）なので別ピンを使う
    Serial1.begin(9600, SERIAL_8N1, /*rx=*/4, /*tx=*/5);
#elif defined(ESP32)
    // classic ESP32 は GPIO16/17 が UART2 の既定。S3 などは配線に合わせて変更する
    Serial1.begin(9600, SERIAL_8N1, /*rx=*/16, /*tx=*/17);
#else
    Serial1.begin(9600, SERIAL_8N1);
#endif
}

void loop() {
    parser.updateClock();  // 無受信期間でも 32 bit 時刻の折り返しを観測する
    if (WiFi.status() != WL_CONNECTED) {
        setStatusLED(false);
        serverConnected = false;  // サーバー接続も切断
        uint32_t now = millis();
        if (now - lastReconnectAttempt > RECONNECT_INTERVAL) {
            lastReconnectAttempt = now;
            connectWiFi();
        }
    } else {
        setStatusLED(true);
        // サーバーは切断時のみ、Wi-Fi 接続済みのときだけ再接続を試みる
        if (!serverConnected) {
            uint32_t now = millis();
            if (reconnectPending || now - lastTcpAttempt > RECONNECT_INTERVAL) {
                lastTcpAttempt = now;
                connectServer();
                reconnectPending = false;
            }
        }
    }

    while (Serial1.available()) {
        uint8_t b = static_cast<uint8_t>(Serial1.read());

        // 第3引数に UNIX 時刻を渡すと DCR/DCX 電文の「年」が解決する
        if (parser.feed(b, msg, cached_gnss_unix_time)) {
            azaraC::toJson(msg, Serial);
            Serial.println();

            if (sendJson(msg)) {
                Serial.println(F("[tcp] sent"));
            } else {
                Serial.println(F("[tcp] send failed"));
                // UART の次の通報を読む前に loop() 冒頭で一度だけ再接続を試みる。
                if (reconnectPending) return;
            }
        }
    }
}
