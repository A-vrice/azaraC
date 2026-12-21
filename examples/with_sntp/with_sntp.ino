// Wi-Fi + SNTP で UNIX 時刻を取得し DCR/DCX の「年」を解決する例。すべてのメッセージを JSON で出力し、EEW と MT=44 DCX は詳細ログも出す。
// GNSS TX/RX → C3/C6 の GPIO4/5、classic ESP32 の GPIO16/17。GND 共通。S3/WROVER 等は配線に合わせて変更する。

// (AZARAC_DEDUP_SLOTS: 上書き不要 — 既定値は QZSS アーカイブ 30 日分から決めている。src/azaraC_config.h を参照。)
#if !defined(ESP32)
#error "with_sntp uses the ESP32 Arduino core (WiFi.h / configTime / Serial1)."
#endif

#include <azaraC.h>
#include <WiFi.h>
#include <time.h>

// Wi-Fi 設定を自分の環境に合わせて書き換えてください
#ifndef WIFI_SSID
  #warning "Please set WIFI_SSID in with_sntp.ino"
  #define WIFI_SSID "YOUR_SSID" // <-- Change this
#endif
#ifndef WIFI_PASS
  #warning "Please set WIFI_PASS in with_sntp.ino"
  #define WIFI_PASS "YOUR_PASS" // <-- Change this
#endif


azaraC::Parser  parser;
azaraC::Message msg;

void setup() {
    Serial.begin(115200);
    uint32_t start = millis();
    while (!Serial && (millis() - start < 5000)) { delay(10); } // 5秒タイムアウト

    WiFi.begin(WIFI_SSID, WIFI_PASS);
    Serial.print(F("[wifi] connecting"));
    // 最大 15 秒で打ち切る。AP が無くても受信は開始する（時刻未解決でも生データは出力される）。
    for (int i = 0; i < 30 && WiFi.status() != WL_CONNECTED; ++i) { delay(500); Serial.print('.'); }
    Serial.println(WiFi.status() == WL_CONNECTED ? F(" OK") : F(" FAILED (continue without Wi-Fi)"));

    // SNTP (pool.ntp.org, JST+9)。最大 30 秒で打ち切り、未同期なら 2000 年以前の時刻を report_unix として受信開始。
    // 同期が完了すれば loop 内の time() が有効値を返し、以降の電文で年が解決する。
    configTime(9 * 3600, 0, "pool.ntp.org", "time.cloudflare.com");
    Serial.print(F("[sntp] syncing"));
    struct tm ti{};
    time_t now;
    bool synced = false;
    for (int i = 0; i < 30; ++i) {
        time(&now);
        localtime_r(&now, &ti);
        if (ti.tm_year > (2016 - 1900)) { synced = true; break; }
        Serial.print('.');
        delay(1000);
    }
    Serial.println(synced ? F(" OK") : F(" TIMEOUT (continue, year unresolved)"));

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
    Serial.println(F("[azaraC] ready"));
}

void loop() {
    parser.updateClock();  // 無受信期間でも 32 bit 時刻の折り返しを観測する
    // Wi-Fi 切断時は 5 秒間隔で再接続を試みる（SNTP 同期のため）。受信ループはブロックしない。
    if (WiFi.status() != WL_CONNECTED) {
        static uint32_t lastAttempt = 0;
        uint32_t nowMs = millis();
        if (nowMs - lastAttempt > 5000) { lastAttempt = nowMs; WiFi.begin(WIFI_SSID, WIFI_PASS); }
    }
    while (Serial1.available()) {
        // SNTP 同期の現在時刻を UNIX 秒で渡す。
        // 未同期で 2000 年以前の値でも、azaraC が年解決をスキップするので電文の生データ（月・日・時・分）は正しく取れる。
        // time_t は 64-bit 環境で long long のため、負値（エラー）をガードしてから uint32_t にキャストする。
        time_t now_t = time(nullptr);
        uint32_t now = (now_t > 0) ? static_cast<uint32_t>(now_t) : 0;

        if (parser.feed(static_cast<uint8_t>(Serial1.read()), msg, now)) {
            if (msg.msg_type == 43) {
                const azaraC::Mt43Data* mt43 = msg.getMt43();
#if (AZARAC_ENABLE_EEW)
                if (mt43 && mt43->disaster_category == 1) {
                    const azaraC::EewData* eew = mt43->getEew();
                    if (eew) {
                        Serial.print(F("[EEW] epicenter="));
                        Serial.print(eew->epicenter);
                        Serial.print(F(" mag="));
                        Serial.print(eew->magnitude / 10);
                        Serial.print('.');
                        Serial.print(eew->magnitude % 10);
                        Serial.print(F(" depth="));
                        Serial.print(eew->depth);
                        Serial.println(F("km"));
                    }
                }
#endif // AZARAC_ENABLE_EEW
            } else if (msg.msg_type == 44) {
                const azaraC::Mt44Data* mt44 = msg.getMt44();
                if (mt44) {
                    Serial.print(F("[DCX] "));
                    switch (mt44->service_kind) {
                        case azaraC::Mt44ServiceKind::LAlert:          Serial.print(F("L-Alert")); break;
                        case azaraC::Mt44ServiceKind::JAlert:          Serial.print(F("J-Alert")); break;
                        case azaraC::Mt44ServiceKind::LocalGovernment: Serial.print(F("Local Gov")); break;
                        case azaraC::Mt44ServiceKind::OutsideJapan:    Serial.print(F("Outside Japan")); break;
                        case azaraC::Mt44ServiceKind::NullMessage:     Serial.print(F("Null Message")); break;
                        default:                                       Serial.print(F("Unknown")); break;
                    }
                    if (mt44->mt44_decoded.main_ellipse_present) {
                        Serial.print(F(" | Lat: "));
                        Serial.print(mt44->mt44_decoded.main_ellipse.lat_microdeg / 1000000.0, 3);
                        Serial.print(F(" Lon: "));
                        Serial.print(mt44->mt44_decoded.main_ellipse.lon_microdeg / 1000000.0, 3);
                    }
                    Serial.println();
                }
            }

            azaraC::toJson(msg, Serial);
            Serial.println();
        }
    }
}
