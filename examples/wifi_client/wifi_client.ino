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
//
// Wi-Fi 接続や TCP 接続・Serial 出力の待機で UART 受信が溢れないよう、loop() は Serial1 の
// 読み取り・デコード・送信待ちキューへの投入に専念し、Serial への JSON エコーと
// ネットワーク接続・送信は別タスクで行う。タスク生成に失敗した場合はエコー・送信・
// カウンタログ出力（drainTxCounters）のいずれも実行されず、起動ログには [azaraC] wifi_client ready と [net] task creation failed が出る。
// キュー満杯時は待ちキュー先頭の未送信通報を先に破棄し、新しい通報が kJsonBufSize に収まる場合のみ置き換わる
// （超過時は先頭を破棄したうえで新通報もスキップされ、g_skippedTooLarge が加算される。詳細は直後参照）。
// 切断中は送信待ちキュー（kTxQueueSize = 4 件）に保持し、再接続後に順次送信する。
// pending が存在する間は、送信中・再送待ちの 1 件（pending）が破棄対象外で再試行上限も
// ないため、実効容量は pending 1 件 + 待ち 3 件となり、満杯時に捨てられるのは 2 番目に
// 古い通報からである（タスク生成失敗時や未取得時は 4 件すべて待ちキューに入り、最古が捨てられる）。
// 特定の通報で必ず切断するサーバーでは pending が滞留し、後続も送れない。
// TCP 送信失敗を検出できた場合は該当メッセージを保持し、再接続後に全文を再送する。
// 部分的に送信済みだった場合は受信側で未完行の破損や重複行になり得るため、受信側は
// 改行まで断片をバッファし、接続終了時にだけ未完行を破棄し、重複を許容すること。半開き接続で書き込みがバッファに
// 入ったまま未達になった場合は検出できず、再送もされない。
// Serial エコーは pending になった先頭 1 件だけを 1 回行う。切断中は後続通報のエコーが
// 滞留し、pending になる前に破棄された通報（満杯破棄）やキューに入らなかった通報
// （バッファ超過・スロット未取得）はエコーされず件数のみ数える（networkTask 動作時に
// drainTxCounters() が [tcp] dropped oldest / skipped / dropped の各ログで出力する）。
// 受信側で遅延到着が問題になる場合はタイムスタンプ等で判定すること。

#if !defined(ESP32)
#error "wifi_client uses the ESP32 Arduino core (WiFi.h / Serial1 / FreeRTOS)."
#endif

#include <atomic>
#include <azaraC.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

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

// UART 受信バッファ（既定の 256 B ではタスク切替や瞬間的な遅延で溢れやすいため拡張する）
static constexpr size_t   kUartRxBufferSize    = 2048;
static constexpr size_t   kTxQueueSize         = 4;
// 63 ページ集約（最大 1,134 B 本文）の全バイトが \u00XX（6 B）にエスケープされても
// 6,804 B となり、JSON キー・メタデータ（数百〜千 B 程度）を加えても収まるよう 8192 B を確保する。
// ESP32 では静的確保 4 * 8192 = 32 KB で十分余裕があり、loop() でのヒープ確保・断片化も避けられる。
static constexpr size_t   kJsonBufSize         = 8192;
static constexpr uint32_t kNetTaskStackSize    = 6144; // バイト単位（ESP32 FreeRTOS）
static constexpr uint32_t kReconnectIntervalMs = 5000;
static constexpr int32_t  kTcpConnectTimeoutMs = 3000;

azaraC::Parser  parser;
azaraC::Message msg;
WiFiClient      wifiClient;

static uint32_t cached_gnss_unix_time = 0;

// Serial 出力を JSON 行単位で排他する（networkTask のログが JSON 行に混ざるのを防ぐ）
static StaticSemaphore_t g_serialMutexBuffer;
static SemaphoreHandle_t g_serialMutex = nullptr;

// 静的確保した JSON 行バッファをインデックスキューで受け渡す（借用ポインタやヒープ確保を避ける）
struct TxSlot {
    char   buf[kJsonBufSize];
    size_t len = 0;
};

static TxSlot          g_txSlots[kTxQueueSize];
static StaticQueue_t   g_freeQueueBuffer;
static StaticQueue_t   g_readyQueueBuffer;
static uint8_t         g_freeQueueStorage[kTxQueueSize];
static uint8_t         g_readyQueueStorage[kTxQueueSize];
static QueueHandle_t   g_freeQueue  = nullptr;
static QueueHandle_t   g_readyQueue = nullptr;

// loop() が g_serialMutex でブロックされないよう、エラー件数はアトミックカウンタに積み、
// networkTask 側でまとめて Serial に出力する。
static std::atomic<uint32_t> g_droppedOldest{0};
static std::atomic<uint32_t> g_skippedTooLarge{0};
static std::atomic<uint32_t> g_droppedFull{0};

static void lockSerial() {
    if (g_serialMutex) xSemaphoreTake(g_serialMutex, portMAX_DELAY);
}

static void unlockSerial() {
    if (g_serialMutex) xSemaphoreGive(g_serialMutex);
}

static void logLine(const __FlashStringHelper* s) {
    lockSerial();
    Serial.println(s);
    unlockSerial();
}

static void logCounterIfNonZero(const __FlashStringHelper* prefix, std::atomic<uint32_t>& counter) {
    const uint32_t n = counter.exchange(0, std::memory_order_relaxed);
    if (n == 0) return;
    lockSerial();
    Serial.print(prefix);
    Serial.println(n);
    unlockSerial();
}

static void drainTxCounters() {
    logCounterIfNonZero(F("[tcp] dropped oldest (TX queue full): "), g_droppedOldest);
    logCounterIfNonZero(F("[tcp] skipped (JSON exceeds buffer): "), g_skippedTooLarge);
    logCounterIfNonZero(F("[tcp] dropped (TX queue full): "), g_droppedFull);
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

// Wi-Fi 接続（networkTask 内でのみ呼ぶため、待機中も loop() の UART 受信は止まらない）
static void connectWiFi(bool firstAttempt) {
    lockSerial();
    Serial.print(F("[wifi] connecting to "));
    Serial.println(WIFI_SSID);
    unlockSerial();

    if (firstAttempt) {
        WiFi.setAutoReconnect(true);
        WiFi.begin(WIFI_SSID, WIFI_PASS);
    } else {
        WiFi.reconnect();
    }

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 20) {
        delay(500);
        attempts++;
    }

    lockSerial();
    if (WiFi.status() == WL_CONNECTED) {
        Serial.print(F("[wifi] connected, IP: "));
        Serial.println(WiFi.localIP());
    } else {
        Serial.println(F("[wifi] connection failed"));
    }
    unlockSerial();
}

// TCP サーバー接続（切断時のみ、networkTask 内でのみ呼ぶ）
static bool connectServer() {
    if (wifiClient.connected()) {
        return true;
    }

    lockSerial();
    Serial.print(F("[tcp] connecting to "));
    Serial.print(SERVER_HOST);
    Serial.print(F(":"));
    Serial.println(SERVER_PORT);
    unlockSerial();

    if (wifiClient.connect(SERVER_HOST, SERVER_PORT, kTcpConnectTimeoutMs)) {
        logLine(F("[tcp] connected"));
        return true;
    }

    wifiClient.stop();
    logLine(F("[tcp] connection failed"));
    return false;
}

static bool writeAll(const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        if (!wifiClient.connected()) return false;
        size_t n = wifiClient.write(data + sent, len - sent);
        if (n == 0) return false;
        sent += n;
    }
    return wifiClient.connected();
}

static bool sendJsonLine(const TxSlot& slot) {
    if (!wifiClient.connected()) return false;
    static const uint8_t kNewline = '\n';
    if (!writeAll(reinterpret_cast<const uint8_t*>(slot.buf), slot.len)) return false;
    return writeAll(&kNewline, 1);
}

static void printJsonLine(const TxSlot& slot) {
    lockSerial();
    Serial.write(reinterpret_cast<const uint8_t*>(slot.buf), slot.len);
    Serial.println();
    unlockSerial();
}

// Wi-Fi 接続・TCP 再接続・Serial エコー・送信を担当するタスク。
// シングルコア（ESP32-C3 / C6）でも動作するようコア固定しない。
static void networkTask(void* /*pvParameters*/) {
    uint32_t lastWifiAttempt = 0;
    uint32_t lastTcpAttempt  = 0;
    bool     wifiStarted     = false;
    bool     tcpStarted      = false;
    bool     hasPending      = false;
    bool     pendingEchoed   = false;
    uint8_t  pendingSlotIdx  = 0;

    for (;;) {
        drainTxCounters();

        const bool wifiConnected = (WiFi.status() == WL_CONNECTED);
        const bool tcpConnected  = wifiConnected && wifiClient.connected();

        // 接続状態に関わらず、キューに入った JSON を Serial へ 1 回だけエコーする
        if (!hasPending) {
            const TickType_t waitTicks = tcpConnected ? pdMS_TO_TICKS(50) : 0;
            if (xQueueReceive(g_readyQueue, &pendingSlotIdx, waitTicks) == pdTRUE) {
                hasPending = true;
                pendingEchoed = false;
            }
        }
        if (hasPending && !pendingEchoed) {
            printJsonLine(g_txSlots[pendingSlotIdx]);
            pendingEchoed = true;
        }

        if (!wifiConnected) {
            setStatusLED(false);
            uint32_t now = millis();
            if (!wifiStarted || (now - lastWifiAttempt >= kReconnectIntervalMs)) {
                const bool firstAttempt = !wifiStarted;
                wifiStarted = true;
                connectWiFi(firstAttempt);
                // connectWiFi() は最大約10秒ブロックするため、完了時刻を基準に再接続間隔を空ける
                lastWifiAttempt = millis();
            }
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        setStatusLED(true);

        if (!wifiClient.connected()) {
            uint32_t now = millis();
            if (!tcpStarted || (now - lastTcpAttempt >= kReconnectIntervalMs)) {
                tcpStarted = true;
                connectServer();
                lastTcpAttempt = millis();
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        if (hasPending) {
            if (sendJsonLine(g_txSlots[pendingSlotIdx])) {
                logLine(F("[tcp] sent"));
                xQueueSend(g_freeQueue, &pendingSlotIdx, portMAX_DELAY);
                hasPending = false;
                pendingEchoed = false;
            } else {
                // 短い書き込み等でソケットが壊れている場合に備え、切断してバックオフ後に同じ通報を再送する
                wifiClient.stop();
                tcpStarted = true;
                lastTcpAttempt = millis();
                logLine(F("[tcp] send failed (will retry)"));
            }
        }
    }
}

void setup() {
    Serial.begin(115200);
    uint32_t start = millis();
    while (!Serial && (millis() - start < 5000)) { delay(10); } // 5秒タイムアウト

    g_serialMutex = xSemaphoreCreateMutexStatic(&g_serialMutexBuffer);
    g_freeQueue   = xQueueCreateStatic(kTxQueueSize, sizeof(uint8_t), g_freeQueueStorage, &g_freeQueueBuffer);
    g_readyQueue  = xQueueCreateStatic(kTxQueueSize, sizeof(uint8_t), g_readyQueueStorage, &g_readyQueueBuffer);
    for (uint8_t i = 0; i < kTxQueueSize; ++i) {
        xQueueSend(g_freeQueue, &i, 0);
    }

    logLine(F("[azaraC] wifi_client ready"));

    // begin() より前に受信バッファサイズを拡張する
    Serial1.setRxBufferSize(kUartRxBufferSize);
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

    // loop() より先にネットワーク接続を開始しないことで、起動直後から UART を読み続けられる
    BaseType_t rc = xTaskCreate(networkTask, "azaraC_net", kNetTaskStackSize, nullptr, 1, nullptr);
    if (rc != pdPASS) {
        setStatusLED(false);
        logLine(F("[net] task creation failed"));
    }
}

void loop() {
    parser.updateClock();  // 無受信期間でも 32 bit 時刻の折り返しを観測する

    bool readAny = false;
    while (Serial1.available()) {
        readAny = true;
        uint8_t b = static_cast<uint8_t>(Serial1.read());

        // 第3引数に UNIX 時刻を渡すと DCR/DCX 電文の「年」が解決する
        if (parser.feed(b, msg, cached_gnss_unix_time)) {
            uint8_t slotIdx = 0;
            bool gotSlot = (xQueueReceive(g_freeQueue, &slotIdx, 0) == pdTRUE);
            if (!gotSlot) {
                // 満杯時は最古の未送信通報を捨てて最新を残す（送信中スロットはどちらのキューにもないため競合しない）
                if (xQueueReceive(g_readyQueue, &slotIdx, 0) == pdTRUE) {
                    gotSlot = true;
                    g_droppedOldest.fetch_add(1, std::memory_order_relaxed);
                } else {
                    gotSlot = (xQueueReceive(g_freeQueue, &slotIdx, 0) == pdTRUE);
                }
            }
            if (gotSlot) {
                size_t required = 0;
                size_t written = azaraC::toJson(msg, g_txSlots[slotIdx].buf, sizeof(g_txSlots[slotIdx].buf), &required);
                if (required == written) {
                    g_txSlots[slotIdx].len = written;
                    xQueueSend(g_readyQueue, &slotIdx, 0);
                } else {
                    xQueueSend(g_freeQueue, &slotIdx, 0);
                    g_skippedTooLarge.fetch_add(1, std::memory_order_relaxed);
                }
            } else {
                g_droppedFull.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

    if (!readAny) {
        delay(1);
    }
}
